#pragma once
// End of day: what you did today, from the task and focus records (no GPU needed). Laya can
// turn the facts into a few sentences (summary.h: summarize_day); without it, eod_summary()
// writes them from the numbers.

#include <cstdint>
#include <string>
#include <vector>

#include "focus/focus.h"
#include "tasks/planner.h"

namespace th::focus {

struct EodTask {
    std::int64_t id = 0;
    std::string title;
    int focus_min = 0;      // focus time on it: all of it for a finished task, today's otherwise
    int estimate_min = 0;   // 0 = no estimate
    bool done = false;
};

struct EodMeeting {
    std::string title;
    int minutes = 0;
};

struct EodReport {
    std::string date;                     // "YYYY-MM-DD"
    std::vector<EodTask> finished;        // done today
    std::vector<EodTask> created;         // added today (typed, accepted from the Inbox)
    std::vector<EodTask> open_top3;       // picked for today, not done
    int focus_min = 0;                    // focus blocks today
    int blocks = 0;
    std::vector<EodMeeting> meetings;     // filled by the caller (Laya's store)
    int heard_lines = 0;                  // lines heard today (filled by the caller)
    int listened_min = 0;
    int parked_open = 0;
    bool empty() const {
        return finished.empty() && created.empty() && open_top3.empty() && focus_min == 0 && meetings.empty() && heard_lines == 0;
    }
};

// `now` = "YYYY-MM-DD HH:MM:SS", for a focus block still running.
EodReport build_eod(Focus& f, tasks::Planner& p, const std::string& date, const std::string& now);

std::string minutes_words(int minutes);              // "45 min", "2 h 10 min"
std::string eod_summary(const EodReport& r);         // a few sentences from the numbers
std::string eod_facts(const EodReport& r);           // the facts as lines, for Laya
std::string eod_text(const EodReport& r, const std::string& summary);   // "Copy": plain text

}  // namespace th::focus
