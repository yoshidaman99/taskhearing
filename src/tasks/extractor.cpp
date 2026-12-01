#include "tasks/extractor.h"

#include <algorithm>
#include <cstdio>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "laya/text.h"
#include "tasks/json.h"

namespace th::tasks {

const char* kTaskGrammar = R"(root ::= "{" ws "\"tasks\"" ws ":" ws "[" ws ( task ( ws "," ws task ){0,7} )? ws "]" ws "}"
task ::= "{" ws "\"title\"" ws ":" ws str ws "," ws "\"when\"" ws ":" ws ( str | "null" ) ws "," ws "\"owner\"" ws ":" ws ( "\"me\"" | "\"other\"" ) ws "," ws "\"priority\"" ws ":" ws ( "\"low\"" | "\"normal\"" | "\"high\"" ) ws "," ws "\"quote\"" ws ":" ws str ws "}"
str ::= "\"" ( [^"\\\x7F\x00-\x1F] | "\\" ["\\/bfnrt] )* "\""
ws ::= | " " | "\n" [ \t]{0,20}
)";

std::string Extractor::system_prompt(const LocalTime& now) {
    static const char* wd[] = {"Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday"};
    const int iso = static_cast<int>((std::chrono::weekday{std::chrono::sys_days{now.date}}.c_encoding() + 6) % 7);
    // Phase 0's task instruction (bakeoff/llm_bench.py), plus speakers, priority and the quote.
    return std::string("You extract action items from a conversation. Today is ") + wd[iso] + " " + format_local(now) +
           ". Lines start with \"Me:\" (the user of this app) or \"Them:\" (other people). "
           "Return only real tasks, reminders or appointments someone committed to or asked for; chit-chat and "
           "complaints are not tasks. 'when' = the exact words that say when it is due, copied from the text "
           "(for example 'by Friday', 'tomorrow at nine', 'the fifth', 'end of the month'); null if no time is said. "
           "Do NOT compute dates. owner is 'me' if the user should do it (also when someone asks the user to do "
           "something), 'other' if someone else said they will do it. Titles are short and start with a verb. "
           "priority is 'high' only if it was called urgent or important, 'low' if optional, else 'normal'. "
           "'quote' = the line it came from, copied exactly without the speaker label.";
}

std::string Extractor::conversation(const std::vector<SpokenLine>& lines) {
    // Most recent lines that fit the context with room for the answer.
    std::size_t used = 0, first = lines.size();
    while (first > 0 && lines.size() - first < 60) {
        const auto& l = lines[first - 1];
        const std::size_t n = l.text.size() + 8;
        if (used + n > 7000) break;
        used += n;
        --first;
    }
    std::string convo;
    for (std::size_t i = first; i < lines.size(); ++i)
        convo += (lines[i].who == "me" ? "Me: " : "Them: ") + lines[i].text + "\n";
    return convo;
}

ExtractResult Extractor::extract(const std::vector<SpokenLine>& lines, const LocalTime& now,
                                 const std::function<void()>& between_tokens) {
    ExtractResult out;
    const std::string convo = conversation(lines);
    if (convo.empty()) {
        out.ok = true;
        return out;
    }
    engine::LlmRequest q;
    q.system = system_prompt(now);
    q.user = convo;
    q.grammar = kTaskGrammar;
    q.adapter = slot;
    q.max_tokens = 700;
    const engine::LlmResult r = llm_.chat(q, between_tokens);
    out.ms = r.prompt_ms + r.gen_ms;
    out.prompt_tokens = r.prompt_tokens;
    if (!r.ok) {
        out.error = r.error;
        return out;
    }
    if (GetEnvironmentVariableA("TH_DEBUG_TASKS", nullptr, 0)) std::fprintf(stderr, "[tasks raw] %s\n", r.text.c_str());
    Json j;
    if (!parse_json(r.text, j)) {
        out.error = "unreadable answer: " + r.text.substr(0, 200);
        return out;
    }
    for (const Json& t : j["tasks"].arr) {
        FoundTask f{t.text("title"), t.text("when"), t.text("owner"), t.text("priority"), t.text("quote")};
        if (f.title.empty()) continue;
        out.tasks.push_back(std::move(f));
    }
    out.ok = true;
    return out;
}

int add_suggestions(Planner& planner, const std::vector<FoundTask>& found, const std::vector<SpokenLine>& lines,
                    const std::string& session, const LocalTime& now) {
    int added = 0;
    for (const FoundTask& f : found) {
        if (planner.is_known(f.title, session)) continue;
        Suggestion s;
        s.session = session;
        s.title = f.title;
        s.owner = f.owner == "other" ? "other" : "me";
        s.priority = f.priority.empty() ? "normal" : f.priority;
        s.when_text = f.when;
        if (auto due = resolve_due(f.when, now)) s.due = format_local(*due);
        // Link the line it came from: the best word overlap with the quote.
        s.quote = f.quote;
        double best = 0;
        const auto q = laya::norm_words(f.quote.empty() ? f.title : f.quote);
        for (const auto& l : lines) {
            const auto w = laya::norm_words(l.text);
            std::size_t common = 0;
            for (const auto& x : q) common += std::count(w.begin(), w.end(), x) ? 1 : 0;
            const double score = q.empty() ? 0 : static_cast<double>(common) / static_cast<double>(std::max(q.size(), w.size()));
            if (score > best) {
                best = score;
                s.line_from = s.line_to = l.id;
                if (f.quote.empty()) s.quote = l.text;
            }
        }
        if (planner.add_suggestion(s)) ++added;
    }
    return added;
}

}  // namespace th::tasks
