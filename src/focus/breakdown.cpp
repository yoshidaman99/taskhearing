#include "focus/breakdown.h"

#include <algorithm>

#include "tasks/json.h"

namespace th::focus {

namespace {

const char* kStepsGrammar = R"(root ::= "{" ws "\"steps\"" ws ":" ws "[" ws step ( ws "," ws step ){1,7} ws "]" ws "}"
step ::= "{" ws "\"title\"" ws ":" ws str ws "," ws "\"minutes\"" ws ":" ws num ws "}"
num ::= [1-9] [0-9]?
str ::= "\"" ( [^"\\\x7F\x00-\x1F] | "\\" ["\\/bfnrt] )* "\""
ws ::= | " " | "\n" [ \t]{0,20}
)";

const char* kSystem =
    "You help someone with ADHD start a task by breaking it into small, concrete steps. "
    "Each step is one physical action you can see yourself doing, starting with a verb "
    "(\"Open the budget spreadsheet\", not \"Work on the budget\"). "
    "The FIRST step must be tiny and take 2 minutes or less, so it is easy to begin. "
    "The other steps take 5 to 15 minutes each; split anything bigger. "
    "Use 3 to 8 steps in the order they would be done; the last step finishes the task "
    "(send it, submit it, put it away). 'minutes' = a realistic estimate for that step. "
    "Keep each title under 10 words. Do not add steps the task does not need.";

}  // namespace

BreakdownResult break_down(engine::Llm& llm, const std::string& title, const std::string& notes,
                           const std::function<void()>& between_tokens) {
    BreakdownResult out;
    engine::LlmRequest q;
    q.system = kSystem;
    q.user = "Task: " + title + (notes.empty() ? "" : "\nNotes: " + notes);
    q.grammar = kStepsGrammar;
    q.adapter = "tasks";
    q.max_tokens = 400;
    const engine::LlmResult r = llm.chat(q, between_tokens);
    out.ms = r.prompt_ms + r.gen_ms;
    if (!r.ok) {
        out.error = r.error;
        return out;
    }
    tasks::Json j;
    if (!tasks::parse_json(r.text, j)) {
        out.error = "unreadable answer";
        return out;
    }
    int ord = 0;
    for (const auto& s : j["steps"].arr) {
        Step x;
        x.title = s.text("title");
        x.minutes = std::clamp(static_cast<int>(s["minutes"].num), 1, 60);
        x.ord = ord++;
        if (x.title.empty()) continue;
        out.total_min += x.minutes;
        out.steps.push_back(std::move(x));
    }
    out.ok = !out.steps.empty();
    if (!out.ok) out.error = "no steps";
    return out;
}

}  // namespace th::focus
