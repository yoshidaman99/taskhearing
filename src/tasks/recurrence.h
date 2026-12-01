#pragma once
// Repeating events: the RRULE subset people actually use (FREQ=DAILY|WEEKLY|MONTHLY|YEARLY,
// INTERVAL, COUNT, UNTIL, BYDAY for weekly). Enough for .ics files from Google/Outlook in
// practice; anything else is kept as text and treated as a one-off.

#include <string>
#include <vector>

#include "tasks/dates.h"

namespace th::tasks {

bool rrule_supported(const std::string& rrule);
// Starts of the occurrences of an event first starting at `first`, with dates in [from, to].
std::vector<LocalTime> expand_rrule(const LocalTime& first, const std::string& rrule, const std::chrono::year_month_day& from,
                                    const std::chrono::year_month_day& to, std::size_t max_out = 1000);
// "every week on Mon, Wed" for the UI.
std::string describe_rrule(const std::string& rrule);

}  // namespace th::tasks
