#pragma once
// AI 1, the listener: Whisper large-v3-turbo (q5_0) through whisper.cpp on CUDA.
// One context + one state, allocated at load and reused for every segment (no growth).

#include <filesystem>
#include <string>
#include <vector>

struct whisper_context;
struct whisper_state;

namespace th::engine {

struct AsrPiece {
    double t0 = 0, t1 = 0;  // seconds from the start of the segment
    std::string text;
    float no_speech = 0;  // Whisper's probability that this piece is not speech
};

struct AsrResult {
    std::string text;  // all pieces joined, trimmed; empty if nothing was said
    std::vector<AsrPiece> pieces;
    double ms = 0;  // compute time
};

class Whisper {
public:
    Whisper() = default;
    ~Whisper();
    Whisper(const Whisper&) = delete;
    Whisper& operator=(const Whisper&) = delete;

    bool load(const std::filesystem::path& model, std::string& error);
    // Hint words (slang, names) passed as Whisper's initial prompt. Phase 0: +slang list helped.
    void set_prompt(std::string prompt) { prompt_ = std::move(prompt); }
    // Trimmed encoder: encode only the segment's length (+1 s) instead of the full 30 s window.
    // ~4x faster for short sentences on the RTX 3050; accuracy measured in th_listen --batch.
    void set_trimmed_encoder(bool on) { trimmed_ = on; }
    // 16 kHz mono speech. Safe to call only from the GPU scheduler thread.
    AsrResult transcribe(const float* samples, std::size_t n);
    void warm_up();

private:
    AsrResult transcribe_once(const float* samples, std::size_t n, bool trimmed);

    whisper_context* ctx_ = nullptr;
    whisper_state* state_ = nullptr;
    std::string prompt_;
    bool trimmed_ = false;
};

// The default hint: "Casual talk with slang: " + the words in a slang list file (one per line,
// '#' comments), at most 60 words as in the Phase 0 bake-off.
std::string slang_prompt_from_file(const std::filesystem::path& file);
// Your own words first (names, slang you taught Laya), then the list file; 60 terms at most.
std::string slang_prompt(const std::vector<std::string>& yours, const std::filesystem::path& file);

// Whisper's typical failure on short clips: a 1-4 word pattern repeated 3+ times in a row.
bool looks_looped(const std::string& text);
std::string collapse_loop(const std::string& text);  // keeps one copy of the repeated pattern

}  // namespace th::engine
