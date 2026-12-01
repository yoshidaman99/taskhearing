#include "tasks/dates.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <regex>
#include <utility>
#include <vector>

namespace th::tasks {

using namespace std::chrono;

namespace {

const char* kWeekdays[] = {"monday", "tuesday", "wednesday", "thursday", "friday", "saturday", "sunday"};
const char* kMonths[] = {"january", "february", "march",     "april",   "may",      "june",
                         "july",    "august",   "september", "october", "november", "december"};
const std::pair<const char*, int> kOrdinals[] = {
    {"twenty first", 21}, {"twenty second", 22}, {"twenty third", 23}, {"twenty fourth", 24}, {"twenty fifth", 25},
    {"twenty sixth", 26}, {"twenty seventh", 27}, {"twenty eighth", 28}, {"twenty ninth", 29}, {"thirty first", 31},
    {"seventeenth", 17}, {"thirteenth", 13},     {"fourteenth", 14},    {"eighteenth", 18},   {"nineteenth", 19},
    {"fifteenth", 15},    {"sixteenth", 16},     {"eleventh", 11},      {"twentieth", 20},    {"thirtieth", 30},
    {"seventh", 7},       {"twelfth", 12},       {"second", 2},         {"fourth", 4},        {"eighth", 8},
    {"first", 1},         {"third", 3},          {"fifth", 5},          {"sixth", 6},         {"ninth", 9},
    {"tenth", 10}};
const std::pair<const char*, int> kNumbers[] = {
    {"one", 1}, {"two", 2},   {"three", 3}, {"four", 4},    {"five", 5},   {"six", 6},      {"seven", 7},
    {"eight", 8}, {"nine", 9}, {"ten", 10}, {"eleven", 11}, {"twelve", 12}, {"a", 1},       {"an", 1},
    {"couple", 2}, {"few", 3}, {"fifteen", 15}, {"twenty", 20}, {"thirty", 30}, {"forty five", 45}, {"forty", 40}};

int iso_weekday(year_month_day d) { return static_cast<int>((weekday{sys_days{d}}.c_encoding() + 6) % 7); }  // Mon=0
year_month_day plus_days(year_month_day d, int n) { return year_month_day{sys_days{d} + days{n}}; }
year_month_day month_end(year_month_day d) { return year_month_day{d.year() / d.month() / last}; }

std::optional<year_month_day> next_day_of_month(year_month_day today, int day) {
    year_month ym = today.year() / today.month();
    for (int i = 0; i < 13; ++i, ym += months{1}) {
        const year_month_day d = ym / std::chrono::day(static_cast<unsigned>(day));
        if (d.ok() && sys_days{d} >= sys_days{today}) return d;
    }
    return std::nullopt;
}

bool has(const std::string& p, const std::string& re) { return std::regex_search(p, std::regex(re)); }

int number_word(const std::string& w) {
    for (const auto& [name, n] : kNumbers)
        if (w == name) return n;
    return std::atoi(w.c_str());
}

// Spoken numbers for clock times: "nine" -> 9, "ten thirty" handled by the caller.
const char* kClockWords = "(\\d{1,2}|one|two|three|four|five|six|seven|eight|nine|ten|eleven|twelve)";
const char* kMinuteWords = "(\\d{2}|fifteen|thirty|forty five|o clock|oh five)";

int minute_word(const std::string& w) {
    if (w.empty() || w == "o clock") return 0;
    if (w == "oh five") return 5;
    return number_word(w);
}

// Time of day in the phrase, in minutes after midnight, or -1.
int resolve_time(const std::string& p, bool& relative_hours, long long& delta_minutes) {
    relative_hours = false;
    std::smatch m;
    if (std::regex_search(p, m, std::regex("\\bin (a|an|one|two|three|four|five|six|ten|fifteen|twenty|thirty|forty five|couple|few|\\d+)( of)? (hour|minute|min)s?\\b"))) {
        relative_hours = true;
        delta_minutes = static_cast<long long>(number_word(m[1].str())) * (m[3].str() == "hour" ? 60 : 1);
        return -1;
    }
    if (has(p, "\\bhalf an hour\\b")) {
        relative_hours = true;
        delta_minutes = 30;
        return -1;
    }
    if (has(p, "\\b(noon|midday)\\b")) return 12 * 60;
    if (has(p, "\\bmidnight\\b")) return 23 * 60 + 59;
    // "9am", "9 30 pm", "nine thirty pm", "9 a m"
    if (std::regex_search(p, m, std::regex(std::string("\\b") + kClockWords + "(?: " + kMinuteWords + ")? ?(am|pm|a m|p m)\\b"))) {
        int h = number_word(m[1].str()) % 12;
        if (m[3].str()[0] == 'p') h += 12;
        return h * 60 + minute_word(m[2].str());
    }
    // "at 9", "at nine thirty", "at 3 o clock": 1-6 means afternoon, 7-11 morning, 12 noon.
    if (std::regex_search(p, m, std::regex(std::string("\\b(?:at|around|by) ") + kClockWords + "(?: " + kMinuteWords + ")?\\b"))) {
        int h = number_word(m[1].str());
        if (h >= 1 && h <= 23) {
            if (h <= 6) h += 12;
            const int mins = minute_word(m[2].str());
            int base = h * 60 + mins;
            if (has(p, "\\b(tonight|evening)\\b") && h < 12) base += 12 * 60;
            return base;
        }
    }
    if (has(p, "\\b(end of (the )?day|eod|close of business|cob)\\b")) return 17 * 60;
    if (has(p, "\\btonight\\b")) return 20 * 60;
    if (has(p, "\\bmorning\\b")) return 9 * 60;
    if (has(p, "\\blunch\\b")) return 12 * 60;
    if (has(p, "\\bafternoon\\b")) return 14 * 60;
    if (has(p, "\\bevening\\b")) return 18 * 60;
    return -1;
}

std::optional<year_month_day> resolve_date(const std::string& p, year_month_day today) {
    if (has(p, "\\bday after tomorrow\\b")) return plus_days(today, 2);
    if (has(p, "\\b(today|tonight|this (morning|afternoon|evening)|rn|right now|asap|end of (the )?day|eod)\\b")) return today;
    if (has(p, "\\b(tomorrow|tmrw|tmr)\\b")) return plus_days(today, 1);
    if (has(p, "\\bend of next month\\b")) return month_end(plus_days(month_end(today), 1));
    if (has(p, "\\bend of (the )?(this )?week\\b")) return plus_days(today, (4 - iso_weekday(today) + 7) % 7);
    if (has(p, "\\bend of (the )?(this )?month\\b")) return month_end(today);

    std::smatch m;
    if (std::regex_search(p, m, std::regex("\\bin (a|one|two|three|four|five|six|seven|ten|couple|few|\\d+)( of)? (day|week)s?\\b")))
        return plus_days(today, number_word(m[1].str()) * (m[3].str() == "week" ? 7 : 1));

    // Month + day: "december 5", "dec 5th", "5th of december".
    for (int i = 0; i < 12; ++i) {
        const std::string name = kMonths[i];
        for (const std::string& mon : {name, name.substr(0, 3)}) {
            if (std::regex_search(p, m, std::regex("\\b" + mon + "\\b (\\d{1,2})(st|nd|rd|th)?\\b")) ||
                std::regex_search(p, m, std::regex("\\b(\\d{1,2})(st|nd|rd|th)? of " + mon + "\\b"))) {
                const auto dnum = static_cast<unsigned>(std::atoi(m[1].str().c_str()));
                year_month_day d = today.year() / month(static_cast<unsigned>(i + 1)) / std::chrono::day(dnum);
                if (!d.ok()) return std::nullopt;
                if (sys_days{d} < sys_days{today}) d = (today.year() + years{1}) / d.month() / d.day();
                return d;
            }
        }
    }
    // Weekday: "friday", "next tuesday", "before wednesday"; the same weekday means next week's.
    for (int i = 0; i < 7; ++i) {
        const std::string wd = kWeekdays[i];
        if (has(p, "\\b" + wd + "s?\\b")) {
            int ahead = (i - iso_weekday(today) + 7) % 7;
            if (ahead == 0) ahead = 7;
            if (has(p, "\\bnext week " + wd + "\\b|\\b" + wd + " next week\\b") && ahead < 7) ahead += 7;
            return plus_days(today, ahead);
        }
    }
    // Day of month: "the fifth", "the 23rd".
    for (const auto& [word, n] : kOrdinals)
        if (has(p, std::string("\\b") + word + "\\b")) return next_day_of_month(today, n);
    if (std::regex_search(p, m, std::regex("\\b(\\d{1,2})(st|nd|rd|th)\\b"))) return next_day_of_month(today, std::atoi(m[1].str().c_str()));
    return std::nullopt;
}

}  // namespace

LocalTime now_local_time() {
    SYSTEMTIME st;
    GetLocalTime(&st);
    LocalTime t;
    t.date = year{st.wYear} / month{st.wMonth} / std::chrono::day{st.wDay};
    t.minute = st.wHour * 60 + st.wMinute;
    return t;
}

std::optional<LocalTime> resolve_due(const std::string& phrase, const LocalTime& now) {
    if (phrase.empty()) return std::nullopt;
    std::string p;
    for (char c : phrase) {
        const auto u = static_cast<unsigned char>(c);
        p += std::isalnum(u) ? static_cast<char>(std::tolower(u)) : ' ';
    }
    p = std::regex_replace(p, std::regex(" +"), " ");
    bool relative = false;
    long long delta = 0;
    // A 24-hour clock time written with a colon ("14:00", "friday 9:15") and no am/pm. The app
    // shows 24-hour times, so people type them back. With am/pm, resolve_time reads it instead.
    int clock24 = -1;
    std::smatch hm;
    if (std::regex_search(phrase, hm, std::regex(R"((^|[^\d:])([01]?\d|2[0-3]):([0-5]\d)(?![\d:])( ?[ap]\.? ?m\b)?)",
                                                 std::regex::icase)) &&
        !hm[4].matched)
        clock24 = std::atoi(hm[2].str().c_str()) * 60 + std::atoi(hm[3].str().c_str());
    const int minute = clock24 >= 0 ? clock24 : resolve_time(p, relative, delta);
    if (relative) return add_minutes(LocalTime{now.date, std::max(now.minute, 0)}, delta);
    const auto date = resolve_date(p, now.date);
    if (!date && minute < 0) return std::nullopt;
    LocalTime t;
    t.minute = minute;
    if (date) {
        t.date = *date;
    } else {
        // Only a time ("at 3"): today if it is still ahead, otherwise tomorrow.
        t.date = minute > now.minute ? now.date : plus_days(now.date, 1);
    }
    return t;
}

std::optional<LocalTime> resolve_typed(const std::string& text, const LocalTime& now) {
    const auto got = resolve_due(text, now);
    if (!got || got->has_time()) return got;
    // No time came out. If the words with digits in them did not change the date either, those
    // numbers were not understood: say so rather than quietly making it an all-day date.
    std::string rest;
    bool digits = false;
    std::size_t i = 0;
    while (i < text.size()) {
        std::size_t j = i;
        while (j < text.size() && !std::isspace(static_cast<unsigned char>(text[j]))) ++j;
        const std::string word = text.substr(i, j - i);
        if (std::any_of(word.begin(), word.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)); }))
            digits = true;
        else
            rest += word + ' ';
        i = j;
        while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i]))) ++i;
    }
    if (!digits) return got;
    const auto without = resolve_due(rest, now);
    if (without && without->date == got->date) return std::nullopt;
    return got;
}

std::string format_date(const year_month_day& d) {
    char b[16];
    std::snprintf(b, sizeof(b), "%04d-%02u-%02u", static_cast<int>(d.year()), static_cast<unsigned>(d.month()),
                  static_cast<unsigned>(d.day()));
    return b;
}

std::string format_local(const LocalTime& t) {
    std::string s = format_date(t.date);
    if (t.has_time()) {
        char b[8];
        std::snprintf(b, sizeof(b), " %02d:%02d", t.minute / 60, t.minute % 60);
        s += b;
    }
    return s;
}

std::optional<LocalTime> parse_local(const std::string& s) {
    int y = 0, mo = 0, d = 0, h = -1, mi = 0;
    const int n = sscanf_s(s.c_str(), "%d-%d-%d%*[ T]%d:%d", &y, &mo, &d, &h, &mi);
    if (n < 3) return std::nullopt;
    LocalTime t;
    t.date = year{y} / month{static_cast<unsigned>(mo)} / std::chrono::day{static_cast<unsigned>(d)};
    if (!t.date.ok()) return std::nullopt;
    t.minute = n >= 5 && h >= 0 ? h * 60 + mi : -1;
    return t;
}

long long minutes_between(const LocalTime& a, const LocalTime& b) {
    const long long days_diff = (sys_days{b.date} - sys_days{a.date}).count();
    return days_diff * 1440 + std::max(b.minute, 0) - std::max(a.minute, 0);
}

LocalTime add_minutes(const LocalTime& t, long long minutes) {
    long long total = std::max(t.minute, 0) + minutes;
    long long dd = total >= 0 ? total / 1440 : -((-total + 1439) / 1440);
    total -= dd * 1440;
    LocalTime r;
    r.date = year_month_day{sys_days{t.date} + days{dd}};
    r.minute = static_cast<int>(total);
    return r;
}

LocalTime snooze_target(const std::string& choice, const LocalTime& now) {
    const LocalTime base{now.date, now.has_time() ? now.minute : 9 * 60};
    if (choice == "tonight")
        return base.minute < 19 * 60 ? LocalTime{base.date, 20 * 60} : add_minutes(base, 60);
    if (choice == "tomorrow") return LocalTime{year_month_day{sys_days{base.date} + days{1}}, 9 * 60};
    const int m = std::atoi(choice.c_str());
    return add_minutes(base, m > 0 && m <= 24 * 60 ? m : 15);
}

std::string friendly(const LocalTime& t, const LocalTime& now) {
    static const char* wd[] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};
    static const char* mon[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    const long long dd = (sys_days{t.date} - sys_days{now.date}).count();
    char b[48];
    if (dd == 0) std::snprintf(b, sizeof(b), "today");
    else if (dd == 1) std::snprintf(b, sizeof(b), "tomorrow");
    else if (dd == -1) std::snprintf(b, sizeof(b), "yesterday");
    else
        std::snprintf(b, sizeof(b), "%s %u %s", wd[iso_weekday(t.date)], static_cast<unsigned>(t.date.day()),
                      mon[static_cast<unsigned>(t.date.month()) - 1]);
    std::string s = b;
    if (t.has_time()) {
        std::snprintf(b, sizeof(b), " %02d:%02d", t.minute / 60, t.minute % 60);
        s += b;
    }
    return s;
}

}  // namespace th::tasks
