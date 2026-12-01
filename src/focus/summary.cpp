#include "focus/summary.h"

#include <algorithm>

#include "tasks/json.h"

namespace th::focus {

namespace {

const char* kStr = R"(str ::= "\"" ( [^"\\\x7F\x00-\x1F] | "\\" ["\\/bfnrt] )* "\""
ws ::= | " " | "\n" [ \t]{0,20}
)";

// One part of a long meeting: just its points.
const std::string kPartGrammar =
    std::string(R"(root ::= "{" ws "\"points\"" ws ":" ws "[" ws str ( ws "," ws str ){0,7} ws "]" ws "}"
)") + kStr;

const std::string kFinalGrammar =
    std::string(R"(root ::= "{" ws "\"title\"" ws ":" ws str ws "," ws "\"summary\"" ws ":" ws str ws "," ws "\"points\"" ws ":" ws "[" ws str ( ws "," ws str ){0,7} ws "]" ws "}"
)") + kStr;

const char* kRules =
    "Lines starting 'Me:' were said by the user; 'Them:' by the other people in the call. "
    "Write in plain English, past tense, third person for others ('They asked...') and 'You' for the user "
    "('You agreed to...'). Keep names, numbers, dates and amounts exactly as said. "
    "Leave out greetings, small talk, filler and anything that was not clearly said. Never invent facts.";

std::string part_system() {
    return std::string("You take notes for someone in a meeting. ") + kRules +
           " Give 1 to 8 key points from this part of the meeting: decisions, questions, numbers, dates, "
           "and who will do what. Each point is one short sentence.";
}

std::string final_system() {
    return std::string("You write meeting notes. ") + kRules +
           " 'title' = what the meeting was about in 3 to 7 words (no date). "
           "'summary' = 2 to 4 sentences: the purpose and the outcome. "
           "'points' = 1 to 8 key points: decisions, numbers, dates, and who will do what, most important first.";
}

std::string clip(const std::string& s, std::size_t n) {
    if (s.size() <= n) return s;
    std::size_t cut = n;
    while (cut > 0 && (static_cast<unsigned char>(s[cut]) & 0xC0) == 0x80) --cut;   // whole UTF-8 characters
    return s.substr(0, cut) + "...";
}

bool read_points(const tasks::Json& j, std::vector<std::string>& out) {
    for (const auto& p : j["points"].arr)
        if (!p.str.empty()) out.push_back(p.str);
    return !out.empty();
}

}  // namespace

std::string guide_text(const SummaryGuide& g, bool with_examples) {
    std::string t;
    if (!g.people.empty())
        t += "\nFocus on these people: " + clip(g.people, 300) +
             ". Always keep what they asked for, decided or promised, and say who when the transcript makes it clear.";
    if (!g.focus.empty())
        t += "\nWhat matters most to the user: " + clip(g.focus, 300) + ". Put these points first and never leave them out.";
    if (!g.attendees.empty())
        t += "\nPeople in this meeting: " + clip(g.attendees, 200) +
             ". 'Them' lines come from them; use a name only when the words make clear who spoke.";
    if (with_examples && !g.examples.empty()) {
        t += "\nThe user rewrote earlier summaries like this. Write the same way (length, tone, what to keep, what to drop):";
        int n = 0;
        for (const auto& [before, after] : g.examples) {
            if (n++ == 2) break;
            t += "\n--- Laya wrote:\n" + clip(before, 450) + "\n--- The user changed it to:\n" + clip(after, 450);
        }
    }
    return t;
}

std::vector<std::string> meeting_parts(const std::vector<SaidLine>& lines, std::size_t max_chars) {
    std::vector<std::string> parts;
    std::string cur;
    for (const auto& l : lines) {
        if (l.text.empty()) continue;
        std::string row = (l.who == "me" ? std::string("Me: ") : l.name.empty() ? std::string("Them: ") : l.name + ": ") +
                          l.text + "\n";
        if (row.size() > max_chars) row = row.substr(0, max_chars - 1) + "\n";
        if (!cur.empty() && cur.size() + row.size() > max_chars) {
            parts.push_back(std::move(cur));
            cur.clear();
        }
        cur += row;
    }
    if (!cur.empty()) parts.push_back(std::move(cur));
    return parts;
}

MeetingSummary summarize_meeting(engine::Llm& llm, const std::vector<SaidLine>& lines, const SummaryGuide& guide,
                                 const std::function<void()>& between_tokens) {
    MeetingSummary out;
    // Leave room for the guide and your examples in the model's context.
    auto parts = meeting_parts(lines, guide.examples.empty() ? 6000 : 4800);
    if (parts.empty()) {
        out.error = "nothing was said in this meeting";
        return out;
    }
    // Very long meetings: read at most 12 parts, spread evenly over the whole meeting.
    if (parts.size() > 12) {
        std::vector<std::string> picked;
        for (int i = 0; i < 12; ++i) picked.push_back(parts[i * (parts.size() - 1) / 11]);
        parts.swap(picked);
    }
    out.parts = static_cast<int>(parts.size());

    auto ask = [&](const std::string& system, const std::string& user, const std::string& grammar, int max_tokens,
                   tasks::Json& j) -> bool {
        engine::LlmRequest q;
        q.system = system;
        q.user = user;
        q.grammar = grammar;
        q.adapter = "tasks";
        q.max_tokens = max_tokens;
        const engine::LlmResult r = llm.chat(q, between_tokens);
        out.ms += r.prompt_ms + r.gen_ms;
        if (!r.ok) {
            out.error = r.error;
            return false;
        }
        if (!tasks::parse_json(r.text, j)) {
            out.error = "unreadable answer";
            return false;
        }
        return true;
    };

    // One part: summarize it directly. Several: notes per part, then the notes together.
    std::string material;
    if (parts.size() == 1) {
        material = "Meeting transcript:\n" + parts[0];
    } else {
        material = "Notes from the meeting, in order:\n";
        for (std::size_t i = 0; i < parts.size(); ++i) {
            tasks::Json j;
            std::vector<std::string> pts;
            if (!ask(part_system() + guide_text(guide, false), "Part " + std::to_string(i + 1) + " of " + std::to_string(parts.size()) +
                                        " of the meeting:\n" + parts[i],
                     kPartGrammar, 350, j))
                return out;
            read_points(j, pts);
            for (const auto& p : pts) material += "- " + p + "\n";
        }
    }

    tasks::Json j;
    if (!ask(final_system() + guide_text(guide, true), material, kFinalGrammar, 600, j)) return out;
    out.title = j.text("title");
    out.summary = j.text("summary");
    read_points(j, out.points);
    out.ok = !out.summary.empty() || !out.points.empty();
    if (!out.ok) out.error = "empty summary";
    return out;
}

std::string summarize_day(engine::Llm& llm, const std::string& facts, std::string& error,
                          const std::function<void()>& between_tokens) {
    static const std::string grammar = std::string(R"(root ::= "{" ws "\"summary\"" ws ":" ws str ws "}"
)") + kStr;
    engine::LlmRequest q;
    q.system =
        "You write a short end-of-day note for the user from the facts given. 2 to 4 sentences, plain English, "
        "second person ('You finished...'). Mention what got done and roughly how long it took, the meetings, and "
        "what is still open, kindly and without judging. Use only the facts given; never invent tasks, names or times. "
        "No lists, no emoji. Answer as JSON {\"summary\": \"...\"}.";
    q.user = facts;
    q.grammar = grammar;
    q.adapter = "tasks";
    q.max_tokens = 220;
    const engine::LlmResult r = llm.chat(q, between_tokens);
    if (!r.ok) {
        error = r.error;
        return {};
    }
    tasks::Json j;
    if (!tasks::parse_json(r.text, j)) {
        error = "unreadable answer";
        return {};
    }
    const std::string out = j.text("summary");
    if (out.empty()) error = "empty summary";
    return out;
}

std::string fix_grammar(engine::Llm& llm, const std::string& text, std::string& error,
                        const std::function<void()>& between_tokens) {
    if (text.find_first_not_of(" \t\r\n") == std::string::npos) {
        error = "nothing to fix";
        return {};
    }
    static const std::string grammar = std::string(R"(root ::= "{" ws "\"text\"" ws ":" ws str ws "}"
)") + kStr;
    engine::LlmRequest q;
    q.system =
        "You are a careful copy editor. Fix only the grammar, spelling and punctuation of the user's text. "
        "Keep the meaning, every fact, name, number and time, the person (I / you) and the tone exactly as they are. "
        "Do not add, remove or reorder ideas, do not summarize, do not add a greeting or a comment. "
        "If the text is already correct, return it unchanged. Answer as JSON {\"text\": \"...\"}.";
    q.user = text;
    q.grammar = grammar;
    q.adapter = "";   // the base model: the tasks adapter writes notes, this only corrects
    q.max_tokens = static_cast<int>(std::min<std::size_t>(900, text.size() / 2 + 96));
    const engine::LlmResult r = llm.chat(q, between_tokens);
    if (!r.ok) {
        error = r.error;
        return {};
    }
    tasks::Json j;
    if (!tasks::parse_json(r.text, j)) {
        error = "unreadable answer";
        return {};
    }
    const std::string out = j.text("text");
    if (out.empty()) error = "empty answer";
    return out;
}

}  // namespace th::focus
