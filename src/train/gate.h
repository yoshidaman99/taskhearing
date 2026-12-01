#pragma once
// Phase 7 quality gate: a newly trained adapter goes live only if it is not worse than what runs
// now. Both are measured in the same process on the same GPU model, on data the trainer never saw
// (bakeoff\data\llm_cases.jsonl, written in Phase 0), plus, for Laya, your own corrections: a
// mistake you already fixed must stay fixed.
//
//   Laya   word accuracy against the reference clean lines (held out)   no drop > 1 point
//          your fixed lines reproduced exactly                           no fewer than now
//   Tasks  F1 of found tasks against the answer key (held out)           no drop > 2 points
//
// Runs on the GPU thread (it calls the language model directly).

#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "engine/llm_qwen.h"
#include "laya/store.h"
#include "tasks/json.h"

namespace th::train {

struct Score {
    double main = 0;            // Laya: word accuracy %, Tasks: F1
    int fixes_ok = 0, fixes = 0;  // Laya: your corrections reproduced
    int cases = 0;
    double ms = 0;
    std::string text() const;
};

Score score_laya(engine::Llm& llm, const std::string& slot, const std::vector<tasks::Json>& holdout,
                 const std::vector<laya::Line>& corrections);
Score score_tasks(engine::Llm& llm, const std::string& slot, const std::vector<tasks::Json>& holdout);

struct GateResult {
    bool ran = false, pass = false;
    Score now, candidate;
    std::string summary;   // "word accuracy 91.2 -> 93.0, fixes 4/4 -> 4/4: passed"
    std::string error;
};

// Loads `candidate` into a temporary slot, scores it and the adapter now in `slot` (or the plain
// model if the slot is empty), then frees the temporary slot. Nothing goes live here.
GateResult run_gate(engine::Llm& llm, const std::string& slot, const std::filesystem::path& candidate,
                    const std::vector<tasks::Json>& holdout, const std::vector<laya::Line>& corrections);

// After a run: keeps the candidate as the next version (with its scores, passed or not) and makes
// it active if it passed, or if `force`. The caller then hot-swaps the slot (Llm::set_adapter).
struct Recorded {
    bool ok = false, activated = false;
    std::string version, error;
};
Recorded record_candidate(const std::filesystem::path& adapters, const std::string& slot, const std::filesystem::path& worker_out,
                          const tasks::Json& worker_result, const GateResult& gate, const std::string& base_sha256,
                          int user_examples, bool force);

}  // namespace th::train
