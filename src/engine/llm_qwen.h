#pragma once
// AI 2 + AI 3: one Qwen model (Laya cleanup and task organizer) through llama.cpp on CUDA, with
// LoRA adapter slots ("laya", "tasks") switched per request. Context and KV cache (8-bit) are
// allocated once at load; each request clears the cache, so memory never grows.

#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include <llama.h>

struct llama_model;
struct llama_context;
struct llama_adapter_lora;
struct llama_batch_ext;

namespace th::engine {

struct LlmRequest {
    std::string system;
    std::string user;
    std::string grammar;   // GBNF; empty = free text
    std::string adapter;   // LoRA slot name, empty = base model
    int max_tokens = 400;
};

struct LlmResult {
    bool ok = false;
    std::string text;
    std::string error;
    int prompt_tokens = 0, gen_tokens = 0;
    double prompt_ms = 0, gen_ms = 0;
};

class Llm {
public:
    Llm() = default;
    ~Llm();
    Llm(const Llm&) = delete;
    Llm& operator=(const Llm&) = delete;

    // thinking_model: Qwen3/3.5 hybrid models get an empty <think></think> block so they answer
    // directly (as in the Phase 0 tests).
    bool load(const std::filesystem::path& model, int n_ctx, bool thinking_model, std::string& error);
    // Missing adapter files are not an error: the slot stays empty until Laya training makes one.
    bool add_adapter(const std::string& name, const std::filesystem::path& file, std::string& error);
    bool has_adapter(const std::string& name) const { return adapters_.count(name) != 0; }
    // Hot swap (Phase 7): load `file` into slot `name`, replacing what was there; empty file =
    // empty the slot. The model and the other slots stay loaded. GPU thread only.
    bool set_adapter(const std::string& name, const std::filesystem::path& file, std::string& error);
    bool thinking() const { return thinking_; }

    // The exact text the model sees for a request (ChatML, plus the empty think block for Qwen3/3.5).
    // The trainer builds its examples with this, so training and use always match.
    static std::string format_prompt(const std::string& system, const std::string& user, bool thinking);

    // between_tokens is called after every generated token; the GPU scheduler uses it to run
    // waiting speech-recognition jobs first, so transcription never waits for a long LLM answer.
    LlmResult chat(const LlmRequest& req, const std::function<void()>& between_tokens = {});
    void warm_up();

private:
    bool decode(const int* tokens, int n, int pos0, bool logits_last);

    llama_model* model_ = nullptr;
    llama_context* ctx_ = nullptr;
    llama_batch_ext* batch_ = nullptr;
    std::map<std::string, llama_adapter_lora*> adapters_;
    std::vector<llama_token_data> candidates_;  // reused full-vocabulary buffer for grammar checks
    std::string active_adapter_;
    bool thinking_ = false;
    int n_ctx_ = 0, n_batch_ = 512;
};

}  // namespace th::engine
