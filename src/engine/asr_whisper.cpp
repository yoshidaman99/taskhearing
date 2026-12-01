#include "engine/asr_whisper.h"

#include <whisper.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <fstream>
#include <thread>

namespace th::engine {

Whisper::~Whisper() {
    if (state_) whisper_free_state(state_);
    if (ctx_) whisper_free(ctx_);
}

bool Whisper::load(const std::filesystem::path& model, std::string& error) {
    whisper_context_params cp = whisper_context_default_params();
    cp.use_gpu = true;
    cp.flash_attn = true;
    cp.gpu_device = 0;
    ctx_ = whisper_init_from_file_with_params_no_state(model.string().c_str(), cp);
    if (!ctx_) {
        error = "couldn't load " + model.string();
        return false;
    }
    state_ = whisper_init_state(ctx_);
    if (!state_) {
        error = "couldn't allocate Whisper state";
        return false;
    }
    return true;
}

namespace {

std::vector<std::string> words_of(const std::string& s) {
    std::vector<std::string> w;
    std::string cur;
    for (char c : s) {
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '\'') {
            cur += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        } else if (!cur.empty()) {
            w.push_back(cur);
            cur.clear();
        }
    }
    if (!cur.empty()) w.push_back(cur);
    return w;
}

// Length of a 1-4 word pattern repeated 3+ times back to back ("aim bet aim bet aim bet"), or 0.
std::size_t loop_pattern(const std::vector<std::string>& w, std::size_t& start) {
    for (std::size_t len = 1; len <= 4; ++len)
        for (std::size_t i = 0; i + 3 * len <= w.size(); ++i) {
            std::size_t reps = 1;
            while (i + (reps + 1) * len <= w.size() &&
                   std::equal(w.begin() + static_cast<std::ptrdiff_t>(i), w.begin() + static_cast<std::ptrdiff_t>(i + len),
                              w.begin() + static_cast<std::ptrdiff_t>(i + reps * len)))
                ++reps;
            if (reps >= (len == 1 ? 4u : 3u)) {  // people do say "no, no, no"
                start = i;
                return len;
            }
        }
    return 0;
}

}  // namespace

bool looks_looped(const std::string& text) {
    std::size_t start = 0;
    return loop_pattern(words_of(text), start) != 0;
}

std::string collapse_loop(const std::string& text) {
    const auto w = words_of(text);
    std::size_t start = 0;
    const std::size_t len = loop_pattern(w, start);
    if (len == 0) return text;
    std::size_t end = start + len;  // keep one copy, drop the following repeats
    while (end + len <= w.size() && std::equal(w.begin() + static_cast<std::ptrdiff_t>(start),
                                               w.begin() + static_cast<std::ptrdiff_t>(start + len),
                                               w.begin() + static_cast<std::ptrdiff_t>(end)))
        end += len;
    std::string out;
    for (std::size_t i = 0; i < w.size(); ++i)
        if (i < start + len || i >= end) out += (out.empty() ? "" : " ") + w[i];
    return out;
}

AsrResult Whisper::transcribe(const float* samples, std::size_t n) {
    AsrResult r = transcribe_once(samples, n, trimmed_);
    if (looks_looped(r.text)) {
        // Stuck in a loop: give Whisper the full 30 s context once, then collapse what's left.
        const double first_ms = r.ms;
        r = transcribe_once(samples, n, false);
        r.ms += first_ms;
        if (looks_looped(r.text)) r.text = collapse_loop(r.text);
    }
    return r;
}

AsrResult Whisper::transcribe_once(const float* samples, std::size_t n, bool trimmed) {
    AsrResult r;
    if (!ctx_ || n == 0) return r;
    const auto t0 = std::chrono::steady_clock::now();
    whisper_full_params p = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
    p.language = "en";
    p.translate = false;
    p.n_threads = static_cast<int>(std::min(4u, std::max(1u, std::thread::hardware_concurrency() / 2)));
    p.no_context = true;        // every segment stands alone; context comes from the prompt
    p.no_timestamps = false;
    p.single_segment = false;
    p.print_progress = false;
    p.print_realtime = false;
    p.print_special = false;
    p.print_timestamps = false;
    p.suppress_blank = true;
    p.suppress_nst = true;      // no [Music], (coughs) etc.; Laya also strips them later
    p.temperature = 0.0f;
    // No temperature-fallback retries: on short, quiet clips they re-decode up to 5 times with 5
    // candidates each (6-10 s on this GPU). Instead cap the text to what the clip can hold
    // (~6 tokens per second of speech), which also stops runaway invented sentences.
    p.temperature_inc = 0.0f;
    p.max_tokens = static_cast<int>(static_cast<double>(n) / 16000.0 * 6.0) + 12;
    p.initial_prompt = prompt_.empty() ? nullptr : prompt_.c_str();
    if (trimmed) {
        // 50 encoder frames per second of audio, plus 1 s of margin, rounded up to 64, but never
        // under ~10 s: with very short windows Whisper starts inventing sentences and retrying.
        const int frames = static_cast<int>(static_cast<double>(n) / 16000.0 * 50.0) + 50;
        p.audio_ctx = std::min(1500, std::max(512, (frames + 63) / 64 * 64));
    }
    if (whisper_full_with_state(ctx_, state_, p, samples, static_cast<int>(n)) != 0) return r;

    const int segs = whisper_full_n_segments_from_state(state_);
    for (int i = 0; i < segs; ++i) {
        AsrPiece piece;
        piece.t0 = static_cast<double>(whisper_full_get_segment_t0_from_state(state_, i)) / 100.0;
        piece.t1 = static_cast<double>(whisper_full_get_segment_t1_from_state(state_, i)) / 100.0;
        piece.text = whisper_full_get_segment_text_from_state(state_, i);
        piece.no_speech = whisper_full_get_segment_no_speech_prob_from_state(state_, i);
        r.pieces.push_back(piece);
        r.text += piece.text;
    }
    const auto b = r.text.find_first_not_of(" \t\n");
    const auto e = r.text.find_last_not_of(" \t\n");
    r.text = b == std::string::npos ? std::string() : r.text.substr(b, e - b + 1);
    r.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return r;
}

void Whisper::warm_up() {
    // One second of quiet noise compiles/caches every CUDA kernel the real work will use.
    std::vector<float> x(16000);
    unsigned s = 1;
    for (auto& v : x) {
        s = s * 1103515245u + 12345u;
        v = (static_cast<float>(s >> 9) / 8388608.0f - 1.0f) * 1e-4f;
    }
    transcribe(x.data(), x.size());
}

std::string slang_prompt_from_file(const std::filesystem::path& file) { return slang_prompt({}, file); }

std::string slang_prompt(const std::vector<std::string>& yours, const std::filesystem::path& file) {
    std::string line, words;
    int n = 0;
    for (const auto& w : yours) {
        if (n >= 60) break;
        words += (n ? ", " : "") + w;
        ++n;
    }
    std::ifstream in(file);
    while (n < 60 && std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.size() >= 3 && static_cast<unsigned char>(line[0]) == 0xEF) line.erase(0, 3);  // BOM
        if (line.empty() || line[0] == '#') continue;
        words += (n ? ", " : "") + line;
        ++n;
    }
    return n ? "Casual talk with slang: " + words : std::string();
}

}  // namespace th::engine
