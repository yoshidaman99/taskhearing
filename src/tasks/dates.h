#pragma once
// Spoken due phrases -> a real date and time ("next Tuesday", "the fifth", "tomorrow at nine",
// "end of day", "in two hours"). Small language models are bad at calendar arithmetic, so the
// task model only copies the words that were said and this code does the math (Phase 0 decision;
// C++ port of bakeoff/dates.py plus times of day).

#include <chrono>
#include <optional>
#include <string>

namespace th::tasks {

struct LocalTime {  // a wall-clock moment in the user's time zone
    std::chrono::year_month_day date{};
    int minute = -1;  // minutes after midnight, -1 = no time of day ("by Friday")
    bool has_time() const { return minute >= 0; }
};

LocalTime now_local_time();  // date + current minute
std::optional<LocalTime> resolve_due(const std::string& phrase, const LocalTime& now);
// What a person typed in a date field: like resolve_due, but numbers it couldn't use ("tomorrow
// 10amn") make it unreadable instead of being dropped.
std::optional<LocalTime> resolve_typed(const std::string& text, const LocalTime& now);

// "2026-11-27", "2026-11-27 09:00" and back.
std::string format_date(const std::chrono::year_month_day& d);
std::string format_local(const LocalTime& t);
std::optional<LocalTime> parse_local(const std::string& s);
// Minutes between two local times (b - a), assuming no DST jump in between (good to 1 hour).
long long minutes_between(const LocalTime& a, const LocalTime& b);
LocalTime add_minutes(const LocalTime& t, long long minutes);
// "Fri 27 Nov 09:00", "today 14:00", "tomorrow" for the UI.
std::string friendly(const LocalTime& t, const LocalTime& now);
// Snooze choices from a toast or the alarm window: "5", "15", "60" (minutes), "tonight" (20:00,
// or +1 h if it is already evening), "tomorrow" (09:00 tomorrow). Unknown = 15 minutes.
LocalTime snooze_target(const std::string& choice, const LocalTime& now);

}  // namespace th::tasks
