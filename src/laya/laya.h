#pragma once
// Laya v1: cleans one raw Whisper line with Qwen + the "laya" LoRA slot, using what the
// corrections memory knows about this user, then a code pass for fillers, noise tags and rules.
//
//   raw --(always-rules)--> Qwen (base prompt + your rules + similar past fixes, JSON grammar)
//       --> filler/tag pass --> enforce rules --> clean, plus correct/wrong flag
//
// The correct/wrong flag is computed by comparing raw and clean (Phase 0 decision), not asked of
// the model: a line is "correct" if Laya changed nothing but punctuation and capitals.
// Runs on the GPU scheduler's thread.

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "engine/llm_qwen.h"
#include "laya/memory.h"

namespace th::laya {

struct CleanResult {
    bool ok = false;
    std::string clean, error;
    bool was_correct = false;
    int rules_used = 0, examples_used = 0;  // memory items in the prompt
    int rules_rejected = 0;                 // hint rules the yes/no check said don't fit this line
    std::vector<std::int64_t> enforced;     // rule ids applied in code
    double ms = 0;
    double tok_per_s = 0;
};

class Laya {
public:
    Laya(engine::Llm& llm, Memory& memory) : llm_(llm), memory_(memory) {}

    CleanResult clean(const std::string& raw, const std::function<void()>& between_tokens = {});
    // The full instruction for a line (for th_laya try --show-prompt; Phase 7 trains on it).
    static std::string system_prompt(const Recall& r);
    // The model + code pass only, with no memory: what the adapter alone does (Phase 7 gate).
    static CleanResult clean_plain(engine::Llm& llm, const std::string& raw, const std::string& slot);

    std::string slot = "laya";  // LoRA slot used for cleaning

private:
    CleanResult run(const std::string& raw, const Recall& r, const std::function<void()>& between_tokens);
    bool confirm_swap(const std::string& raw, const Rule& rule, const Recall& r, const std::function<void()>& between_tokens,
                      double& ms);

    engine::Llm& llm_;
    Memory& memory_;
};

extern const char* kLayaGrammar;

}  // namespace th::laya
