#include "tasks/recurrence.h"

#include <algorithm>
#include <sstream>

namespace th::tasks {

using namespace std::chrono;

namespace {

struct RRule {
    std::string freq;
    int interval = 1;
    int count = 0;
    std::string until;          // local "YYYY-MM-DD[ HH:MM]" or ""
    std::vector<int> byday;     // Mon = 0
    bool ok = false;
};

const char* kDays[] = {"MO", "TU", "WE", "TH", "FR", "SA", "SU"};

RRule parse(const std::string& s) {
    RRule r;
    std::istringstream in(s);
    for (std::string part; std::getline(in, part, ';');) {
        const auto eq = part.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = part.substr(0, eq), v = part.substr(eq + 1);
        if (k == "FREQ") r.freq = v;
        else if (k == "INTERVAL") r.interval = std::max(1, std::atoi(v.c_str()));
        else if (k == "COUNT") r.count = std::max(0, std::atoi(v.c_str()));
        else if (k == "UNTIL" && v.size() >= 8) {
            r.until = v.substr(0, 4) + "-" + v.substr(4, 2) + "-" + v.substr(6, 2);
            if (v.size() >= 13 && v[8] == 'T') r.until += " " + v.substr(9, 2) + ":" + v.substr(11, 2);
        } else if (k == "BYDAY") {
            std::istringstream days(v);
            for (std::string d; std::getline(days, d, ',');) {
                if (d.size() > 2) d = d.substr(d.size() - 2);  // "1MO" (monthly position) -> treated as weekday
                for (int i = 0; i < 7; ++i)
                    if (d == kDays[i]) r.byday.push_back(i);
            }
            std::sort(r.byday.begin(), r.byday.end());
        } else if (k != "WKST") {
            return r;  // BYMONTHDAY, BYSETPOS...: not supported
        }
    }
    r.ok = r.freq == "DAILY" || r.freq == "WEEKLY" || r.freq == "MONTHLY" || r.freq == "YEARLY";
    if (r.ok && !r.byday.empty() && r.freq != "WEEKLY") r.ok = false;
    return r;
}

int iso_wd(year_month_day d) { return static_cast<int>((weekday{sys_days{d}}.c_encoding() + 6) % 7); }

}  // namespace

bool rrule_supported(const std::string& rrule) { return parse(rrule).ok; }

std::vector<LocalTime> expand_rrule(const LocalTime& first, const std::string& rrule, const year_month_day& from,
                                    const year_month_day& to, std::size_t max_out) {
    std::vector<LocalTime> out;
    const RRule r = rrule.empty() ? RRule{} : parse(rrule);
    auto in_range = [&](const year_month_day& d) { return sys_days{d} >= sys_days{from} && sys_days{d} <= sys_days{to}; };
    if (!r.ok) {
        if (in_range(first.date)) out.push_back(first);
        return out;
    }
    int produced = 0;
    auto emit = [&](const LocalTime& t) {  // false = stop
        if (sys_days{t.date} > sys_days{to}) return false;
        if (!r.until.empty() && format_local(t) > r.until && format_date(t.date) > r.until.substr(0, 10)) return false;
        if (r.count && produced >= r.count) return false;
        ++produced;
        if (in_range(t.date)) out.push_back(t);
        return out.size() < max_out;
    };
    for (int k = 0; k < 200000; ++k) {
        LocalTime t = first;
        if (r.freq == "DAILY") {
            t.date = year_month_day{sys_days{first.date} + days{k * r.interval}};
        } else if (r.freq == "WEEKLY" && !r.byday.empty()) {
            const sys_days monday = sys_days{first.date} - days{iso_wd(first.date)};
            const sys_days week = monday + days{7 * k * r.interval};
            for (int d : r.byday) {
                t.date = year_month_day{week + days{d}};
                if (sys_days{t.date} < sys_days{first.date}) continue;
                if (!emit(t)) return out;
            }
            continue;
        } else if (r.freq == "WEEKLY") {
            t.date = year_month_day{sys_days{first.date} + days{7 * k * r.interval}};
        } else if (r.freq == "MONTHLY") {
            const year_month ym = first.date.year() / first.date.month() + months{k * r.interval};
            t.date = ym / first.date.day();
            if (!t.date.ok()) continue;  // the 31st in a 30-day month: skipped, as in RFC 5545
        } else {  // YEARLY
            t.date = (first.date.year() + years{k * r.interval}) / first.date.month() / first.date.day();
            if (!t.date.ok()) continue;  // Feb 29
        }
        if (!emit(t)) return out;
    }
    return out;
}

std::string describe_rrule(const std::string& rrule) {
    const RRule r = parse(rrule);
    if (!r.ok) return rrule.empty() ? "" : "repeats (custom rule)";
    static const char* unit[] = {"day", "week", "month", "year"};
    const int u = r.freq == "DAILY" ? 0 : r.freq == "WEEKLY" ? 1 : r.freq == "MONTHLY" ? 2 : 3;
    std::string s = r.interval == 1 ? std::string("every ") + unit[u] : "every " + std::to_string(r.interval) + " " + unit[u] + "s";
    if (!r.byday.empty()) {
        static const char* names[] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};
        s += " on ";
        for (std::size_t i = 0; i < r.byday.size(); ++i) s += (i ? ", " : "") + std::string(names[r.byday[i]]);
    }
    if (r.count) s += ", " + std::to_string(r.count) + " times";
    if (!r.until.empty()) s += ", until " + r.until.substr(0, 10);
    return s;
}

}  // namespace th::tasks
