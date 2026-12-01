#include "engine/llm_qwen.h"

#include <llama.h>

#include <chrono>
#include <memory>
#include <thread>
#include <vector>

namespace th::engine {

namespace {
using Clock = std::chrono::steady_clock;
double ms_since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }
}  // namespace

Llm::~Llm() {
    if (batch_) llama_batch_ext_free(batch_);
    if (ctx_) llama_free(ctx_);
    for (auto& [name, a] : adapters_) llama_adapter_lora_free(a);
    if (model_) llama_model_free(model_);
}

bool Llm::load(const std::filesystem::path& model, int n_ctx, bool thinking_model, std::string& error) {
    thinking_ = thinking_model;
    llama_model_params mp = llama_model_default_params();
    mp.n_gpu_layers = -1;  // everything on the GPU
    mp.main_gpu = 0;
    model_ = llama_model_load_from_file(model.string().c_str(), mp);
    if (!model_) {
        error = "couldn't load " + model.string();
        return false;
    }
    llama_context_params cp = llama_context_default_params();
    cp.n_ctx = static_cast<uint32_t>(n_ctx);
    cp.n_batch = static_cast<uint32_t>(n_batch_);
    cp.n_ubatch = static_cast<uint32_t>(n_batch_);
    cp.n_seq_max = 1;
    cp.flash_attn_type = LLAMA_FLASH_ATTN_TYPE_ENABLED;
    cp.type_k = GGML_TYPE_Q8_0;
    cp.type_v = GGML_TYPE_Q8_0;
    cp.offload_kqv = true;
    const int threads = static_cast<int>(std::max(1u, std::thread::hardware_concurrency() / 2));
    cp.n_threads = threads;
    cp.n_threads_batch = threads;
    cp.no_perf = true;
    ctx_ = llama_init_from_model(model_, cp);
    if (!ctx_) {
        error = "couldn't create the LLM context";
        return false;
    }
    n_ctx_ = n_ctx;
    batch_ = llama_batch_ext_init(ctx_);
    return true;
}

bool Llm::add_adapter(const std::string& name, const std::filesystem::path& file, std::string& error) {
    std::error_code ec;
    if (!std::filesystem::exists(file, ec)) return true;  // slot stays empty until trained
    llama_adapter_lora* a = llama_adapter_lora_init(model_, file.string().c_str());
    if (!a) {
        error = "couldn't load adapter " + file.string();
        return false;
    }
    adapters_[name] = a;
    return true;
}

bool Llm::set_adapter(const std::string& name, const std::filesystem::path& file, std::string& error) {
    if (ctx_) llama_set_adapters_lora(ctx_, nullptr, 0, nullptr);
    active_adapter_.clear();  // the next request applies its slot again
    if (auto it = adapters_.find(name); it != adapters_.end()) {
        llama_adapter_lora_free(it->second);
        adapters_.erase(it);
    }
    if (file.empty()) return true;
    std::error_code ec;
    if (!std::filesystem::exists(file, ec)) {
        error = "adapter file missing: " + file.string();
        return false;
    }
    return add_adapter(name, file, error);
}

std::string Llm::format_prompt(const std::string& system, const std::string& user, bool thinking) {
    std::string prompt = "<|im_start|>system\n" + system + "<|im_end|>\n<|im_start|>user\n" + user +
                         "<|im_end|>\n<|im_start|>assistant\n";
    if (thinking) prompt += "<think>\n\n</think>\n\n";
    return prompt;
}

bool Llm::decode(const int* tokens, int n, int pos0, bool logits_last) {
    for (int off = 0; off < n; off += n_batch_) {
        const int m = std::min(n_batch_, n - off);
        llama_batch_ext_clear(batch_);
        for (int i = 0; i < m; ++i) {
            const int idx = llama_batch_ext_add_token(batch_, 0, tokens[off + i]);
            const llama_pos pos = pos0 + off + i;
            llama_batch_ext_set_pos(batch_, idx, &pos);
        }
        if (logits_last && off + m == n) llama_batch_ext_set_output_logits(batch_, m - 1, true);
        if (llama_process(ctx_, LLAMA_PROCESS_TYPE_DECODE, batch_) != 0) return false;
    }
    return true;
}

LlmResult Llm::chat(const LlmRequest& req, const std::function<void()>& between_tokens) {
    LlmResult r;
    if (!ctx_) {
        r.error = "not loaded";
        return r;
    }
    const llama_vocab* vocab = llama_model_get_vocab(model_);

    // LoRA slot for this request (no-op if unchanged).
    if (req.adapter != active_adapter_) {
        auto it = adapters_.find(req.adapter);
        if (it != adapters_.end()) {
            llama_adapter_lora* a = it->second;
            float scale = 1.0f;
            llama_set_adapters_lora(ctx_, &a, 1, &scale);
        } else {
            llama_set_adapters_lora(ctx_, nullptr, 0, nullptr);
        }
        active_adapter_ = it != adapters_.end() ? req.adapter : std::string();
    }

    // Qwen chat format (ChatML).
    const std::string prompt = format_prompt(req.system, req.user, thinking_);

    std::vector<llama_token> toks(prompt.size() + 16);
    int n = llama_tokenize(vocab, prompt.c_str(), static_cast<int32_t>(prompt.size()), toks.data(),
                           static_cast<int32_t>(toks.size()), false, true);
    if (n < 0) {
        toks.resize(static_cast<std::size_t>(-n));
        n = llama_tokenize(vocab, prompt.c_str(), static_cast<int32_t>(prompt.size()), toks.data(),
                           static_cast<int32_t>(toks.size()), false, true);
    }
    if (n <= 0 || n + req.max_tokens > n_ctx_) {
        r.error = "prompt too long";
        return r;
    }
    toks.resize(static_cast<std::size_t>(n));

    llama_memory_clear(llama_get_memory(ctx_), false);
    const auto t_prompt = Clock::now();
    if (!decode(toks.data(), n, 0, true)) {
        r.error = "prompt decode failed";
        return r;
    }
    r.prompt_tokens = n;
    r.prompt_ms = ms_since(t_prompt);

    // Greedy decoding with an optional grammar. Checking the grammar against all ~250k vocabulary
    // entries every token is slow (CPU), so, like llama-server, take the best token first and only
    // run the full grammar filter when that token is not allowed.
    std::unique_ptr<llama_sampler, decltype(&llama_sampler_free)> grammar(nullptr, &llama_sampler_free);
    if (!req.grammar.empty()) {
        grammar.reset(llama_sampler_init_grammar(vocab, req.grammar.c_str(), "root"));
        if (!grammar) {
            r.error = "bad grammar";
            return r;
        }
    }
    const int n_vocab = llama_vocab_n_tokens(vocab);
    auto argmax = [](const llama_token_data* d, std::size_t count) {
        std::size_t best = 0;
        for (std::size_t k = 1; k < count; ++k)
            if (d[k].logit > d[best].logit) best = k;
        return d[best].id;
    };

    const auto t_gen = Clock::now();
    int pos = n;
    char piece[256];
    for (int i = 0; i < req.max_tokens; ++i) {
        const float* logits = llama_get_logits_ith(ctx_, -1);
        llama_token t = 0;
        for (llama_token k = 1; k < n_vocab; ++k)
            if (logits[k] > logits[t]) t = k;
        if (grammar) {
            llama_token_data one{t, logits[t], 0.0f};
            llama_token_data_array single{&one, 1, -1, false};
            llama_sampler_apply(grammar.get(), &single);
            if (!(one.logit > -1e30f)) {  // rejected: filter the whole vocabulary
                candidates_.resize(static_cast<std::size_t>(n_vocab));
                for (llama_token k = 0; k < n_vocab; ++k) candidates_[static_cast<std::size_t>(k)] = {k, logits[k], 0.0f};
                llama_token_data_array all{candidates_.data(), candidates_.size(), -1, false};
                llama_sampler_apply(grammar.get(), &all);
                t = argmax(all.data, all.size);
            }
            llama_sampler_accept(grammar.get(), t);
        }
        if (llama_vocab_is_eog(vocab, t)) break;
        const int len = llama_token_to_piece(vocab, t, piece, sizeof(piece), 0, false);
        if (len > 0) r.text.append(piece, static_cast<std::size_t>(len));
        ++r.gen_tokens;
        if (between_tokens) between_tokens();
        if (!decode(&t, 1, pos++, true)) {
            r.error = "decode failed";
            return r;
        }
    }
    r.gen_ms = ms_since(t_gen);
    r.ok = true;
    return r;
}

void Llm::warm_up() {
    LlmRequest q;
    q.system = "Reply with one word.";
    q.user = "Ready?";
    q.max_tokens = 2;
    chat(q);
}

}  // namespace th::engine
