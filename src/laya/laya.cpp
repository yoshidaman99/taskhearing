#include "laya/laya.h"

#include <algorithm>

#include "laya/text.h"

namespace th::laya {

namespace {

// Phase 0's cleanup instruction (bakeoff/prompts), minus the correct/wrong question.
const char* kBase =
    "You are Laya, a transcript cleaner. Input is one raw speech-to-text line from a casual conversation. "
    "Return the same sentence cleaned: remove filler sounds (um, uh, mm hmm), stutters/repeated words and "
    "non-speech tags like [Music] or *cough*; add punctuation and capitalization; fix obvious "
    "speech-recognition mistakes. KEEP the speaker's slang and wording exactly (gonna, finna, ion, no cap, "
    "lowkey, ain't...). Never make it formal and never add information.";

std::string quoted(const std::string& s) { return "\"" + s + "\""; }

std::string json_string_field(const std::string& j, const std::string& key) {
    auto p = j.find("\"" + key + "\"");
    if (p == std::string::npos) return {};
    p = j.find(':', p);
    if (p == std::string::npos) return {};
    p = j.find('"', p);
    if (p == std::string::npos) return {};
    std::string out;
    for (++p; p < j.size() && j[p] != '"'; ++p) {
        if (j[p] == '\\' && p + 1 < j.size()) {
            const char c = j[++p];
            out += c == 'n' ? ' ' : c == 't' ? ' ' : c;
        } else {
            out += j[p];
        }
    }
    return out;
}

}  // namespace

const char* kLayaGrammar = R"(root ::= "{" ws "\"clean\"" ws ":" ws str ws "}"
str ::= "\"" ( [^"\\\x7F\x00-\x1F] | "\\" ["\\/bfnrt] )* "\""
ws ::= [ \t\n]{0,2}
)";

std::string Laya::system_prompt(const Recall& r) {
    std::string s = kBase;
    if (!r.rules.empty()) {
        s += "\n\nThis speaker's own corrections (they override your guesses):";
        for (const Rule& rule : r.rules) {
            if (rule.kind == "heard" && rule.mode == "always")
                s += "\n- Speech recognition writes " + quoted(rule.wrong) + " when they say " + quoted(rule.right) +
                     ". Always write " + quoted(rule.right) + ".";
            else if (rule.kind == "heard")
                s += "\n- Their " + quoted(rule.right) + " sometimes comes out as " + quoted(rule.wrong) +
                     ". Change it to " + quoted(rule.right) + " ONLY if " + quoted(rule.wrong) +
                     " makes no sense in this sentence. If " + quoted(rule.wrong) + " fits the meaning, leave it.";
            else
                s += "\n- They say " + quoted(rule.right) + ". Keep it exactly; never change it to " + quoted(rule.wrong) + ".";
        }
    }
    if (!r.examples.empty()) {
        s += "\n\nLines this speaker corrected before (fix the same mistakes the same way):";
        for (const Example& e : r.examples) {
            s += "\nHeard: " + e.raw + "\nCorrect: " + e.fixed;
            if (!e.note.empty()) s += "\nTheir note: " + e.note;
        }
    }
    return s;
}

bool Laya::confirm_swap(const std::string& raw, const Rule& rule, const Recall& r,
                        const std::function<void()>& between_tokens, double& ms) {
    std::string example;
    for (const Example& e : r.examples)
        if (e.line_id == rule.from_line) example = " (e.g. \"" + e.raw + "\" was really \"" + e.fixed + "\")";
    engine::LlmRequest q;
    q.system = "You check speech-to-text output for one speaker. Answer only yes or no.";
    // Measured with th_laya eval: this wording kept 10/10 real fixes and stopped 3 of 4 wrong
    // swaps; asking "does the heard word make sense?" instead kept only 5/10 fixes.
    q.user = "Heard: \"" + raw + "\"\nThis speaker's " + quoted(rule.right) + " sometimes comes out as " + quoted(rule.wrong) +
             example + ". But " + quoted(rule.wrong) + " is also a normal word.\nIn this sentence, did they most likely say " +
             quoted(rule.right) + " rather than " + quoted(rule.wrong) + "?";
    q.grammar = "root ::= \"yes\" | \"no\"\n";
    q.max_tokens = 2;
    const engine::LlmResult a = llm_.chat(q, between_tokens);
    ms += a.prompt_ms + a.gen_ms;
    return !a.ok || a.text.rfind("yes", 0) == 0;
}

CleanResult Laya::run(const std::string& raw, const Recall& r, const std::function<void()>& between_tokens) {
    CleanResult out;
    out.rules_used = static_cast<int>(r.rules.size());
    out.examples_used = static_cast<int>(r.examples.size());
    engine::LlmRequest q;
    q.system = system_prompt(r);
    q.user = memory_.apply_before(raw, r, &out.enforced);
    q.grammar = kLayaGrammar;
    q.adapter = slot;
    q.max_tokens = 300;
    const engine::LlmResult lr = llm_.chat(q, between_tokens);
    out.ms = lr.prompt_ms + lr.gen_ms;
    out.tok_per_s = lr.gen_tokens / std::max(1e-3, lr.gen_ms / 1000.0);
    if (!lr.ok) {
        out.error = lr.error;
        return out;
    }
    std::string clean = json_string_field(lr.text, "clean");
    // Phase 0: Qwen3.5 left um/uh in 20% of lines, so a code pass finishes the job.
    clean = strip_fillers(strip_tags(clean));
    clean = memory_.enforce_after(raw, clean, r, &out.enforced);
    out.clean = clean;
    out.ok = true;
    return out;
}

CleanResult Laya::clean_plain(engine::Llm& llm, const std::string& raw, const std::string& slot) {
    CleanResult out;
    engine::LlmRequest q;
    q.system = system_prompt(Recall{});
    q.user = raw;
    q.grammar = kLayaGrammar;
    q.adapter = slot;
    q.max_tokens = 300;
    const engine::LlmResult lr = llm.chat(q);
    out.ms = lr.prompt_ms + lr.gen_ms;
    if (!lr.ok) {
        out.error = lr.error;
        return out;
    }
    out.clean = strip_fillers(strip_tags(json_string_field(lr.text, "clean")));
    out.ok = true;
    return out;
}

CleanResult Laya::clean(const std::string& raw, const std::function<void()>& between_tokens) {
    memory_.refresh();  // picks up fixes sent since the last line, even from another process
    Recall r = memory_.recall(raw);
    memory_.count_use(r);
    CleanResult out = run(raw, r, between_tokens);
    if (!out.ok) return out;

    // A hint rule swapped a word that is also a real word ("website" -> "Wednesday"). The 4B model
    // over-applies hints, so it gets one short yes/no question about this sentence; on "no" the
    // line is cleaned again without that rule.
    bool dropped = false;
    for (std::size_t i = 0; i < r.rules.size();) {
        const Rule& rule = r.rules[i];
        const bool swapped = rule.kind == "heard" && rule.mode == "hint" && contains_phrase(out.clean, join(norm_words(rule.right))) &&
                             !contains_phrase(out.clean, rule.wrong) && !contains_phrase(raw, join(norm_words(rule.right)));
        if (swapped && !confirm_swap(raw, rule, r, between_tokens, out.ms)) {
            const std::int64_t taught_by = rule.from_line;
            r.examples.erase(std::remove_if(r.examples.begin(), r.examples.end(),
                                            [&](const Example& e) { return e.line_id == taught_by; }),
                             r.examples.end());
            r.rules.erase(r.rules.begin() + static_cast<std::ptrdiff_t>(i));
            ++out.rules_rejected;
            dropped = true;
            continue;
        }
        ++i;
    }
    if (dropped) {
        const double ms = out.ms;
        const int rejected = out.rules_rejected;
        out = run(raw, r, between_tokens);
        out.ms += ms;
        out.rules_rejected = rejected;
        if (!out.ok) return out;
    }
    std::sort(out.enforced.begin(), out.enforced.end());
    out.enforced.erase(std::unique(out.enforced.begin(), out.enforced.end()), out.enforced.end());
    out.was_correct = same_words(raw, out.clean);
    return out;
}

}  // namespace th::laya
