#pragma once
// Meeting summary: the task model reads one listening run ("Me" and "Them" lines) and writes a
// short title, a two-to-four sentence summary and the key points (decisions, numbers, dates, who
// does what). Long meetings are read in parts: each part gives its points, then the points of all
// parts are summarized together, so the start of a long meeting counts as much as the end.

#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "engine/llm_qwen.h"

namespace th::focus {

struct SaidLine {
    std::string who;    // "me" or "them"
    std::string text;
    std::string name;   // who said it, if known ("Sam", "Speaker 2"); "" = Me / Them
};

// How you want meetings summarized. Laya reads it with every summary.
struct SummaryGuide {
    std::string people;      // who to focus on, e.g. "Sam (my manager), the client"
    std::string focus;       // what matters, e.g. "deadlines, budget numbers, anything I promised"
    std::string attendees;   // who was in this meeting, so "Them" lines can get names
    // Summaries you rewrote: (what Laya wrote, what you changed it to), newest first. Laya copies
    // your way of writing them: length, wording, what to keep and what to leave out.
    std::vector<std::pair<std::string, std::string>> examples;
    bool empty() const { return people.empty() && focus.empty() && attendees.empty() && examples.empty(); }
};

// The guide as instructions for the model ("" when empty).
std::string guide_text(const SummaryGuide& g, bool with_examples);

struct MeetingSummary {
    bool ok = false;
    std::string error;
    std::string title;
    std::string summary;
    std::vector<std::string> points;
    int parts = 0;      // how many parts the meeting was read in
    double ms = 0;
};

// The lines in order, split into parts of at most `max_chars` characters of "Me: ..." text.
std::vector<std::string> meeting_parts(const std::vector<SaidLine>& lines, std::size_t max_chars = 6000);

MeetingSummary summarize_meeting(engine::Llm& llm, const std::vector<SaidLine>& lines, const SummaryGuide& guide = {},
                                 const std::function<void()>& between_tokens = {});

// End of day: a few warm, plain sentences about the day from eod_facts(). "" + error if it failed.
std::string summarize_day(engine::Llm& llm, const std::string& facts, std::string& error,
                          const std::function<void()>& between_tokens = {});

// Your own text with grammar, spelling and punctuation fixed, nothing else changed: same meaning,
// facts, person and tone, nothing added. "" + error if it failed.
std::string fix_grammar(engine::Llm& llm, const std::string& text, std::string& error,
                        const std::function<void()>& between_tokens = {});

}  // namespace th::focus
