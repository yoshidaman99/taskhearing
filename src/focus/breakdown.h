#pragma once
// "Break it down": the task model splits a task into concrete 5-15 minute steps whose first step
// takes 2 minutes or less (an easy way in). You edit the result; nothing is saved until you do.

#include <functional>
#include <string>
#include <vector>

#include "engine/llm_qwen.h"
#include "focus/focus.h"

namespace th::focus {

struct BreakdownResult {
    bool ok = false;
    std::string error;
    std::vector<Step> steps;   // ids 0: not saved yet
    int total_min = 0;         // suggested estimate
    double ms = 0;
};

BreakdownResult break_down(engine::Llm& llm, const std::string& title, const std::string& notes,
                           const std::function<void()>& between_tokens = {});

}  // namespace th::focus
