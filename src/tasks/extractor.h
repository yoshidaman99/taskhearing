#pragma once
// AI 3, the task organizer: Qwen + the "tasks" LoRA slot reads Laya's clean lines and returns
// action items as grammar-forced JSON. The model only COPIES the due words ("by Friday"); dates
// are resolved in code (dates.h). Found items become Task Inbox suggestions, never tasks:
// you accept, edit or reject each one (PLAN.md 5.1).
// Runs on the GPU scheduler's thread.

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "engine/llm_qwen.h"
#include "tasks/dates.h"
#include "tasks/planner.h"

namespace th::tasks {

struct SpokenLine {
    std::int64_t id = 0;  // Laya line id
    std::string who;      // "me" (mic) or "them" (computer audio / others)
    std::string text;     // Laya's clean text (raw if Laya is off)
};

struct FoundTask {
    std::string title, when, owner, priority, quote;
};

struct ExtractResult {
    bool ok = false;
    std::vector<FoundTask> tasks;
    std::string error;
    double ms = 0;
    int prompt_tokens = 0;
};

class Extractor {
public:
    explicit Extractor(engine::Llm& llm) : llm_(llm) {}
    // Uses the most recent lines that fit (~60 lines).
    ExtractResult extract(const std::vector<SpokenLine>& lines, const LocalTime& now,
                          const std::function<void()>& between_tokens = {});

    std::string slot = "tasks";  // LoRA slot

    // The exact prompt parts (Phase 7 trains on them).
    static std::string system_prompt(const LocalTime& now);
    static std::string conversation(const std::vector<SpokenLine>& lines);  // "Me: ..." / "Them: ..."

private:
    engine::Llm& llm_;
};

// Adds found tasks to the Inbox: resolves due dates, links the source line, skips repeats of
// anything already suggested in this session or already on your list. Returns how many were added.
int add_suggestions(Planner& planner, const std::vector<FoundTask>& found, const std::vector<SpokenLine>& lines,
                    const std::string& session, const LocalTime& now);

extern const char* kTaskGrammar;

}  // namespace th::tasks
