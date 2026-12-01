// .ics import/export for the Planner (RFC 5545 subset: VEVENT with DTSTART/DTEND/DURATION,
// SUMMARY, DESCRIPTION, UID, RRULE, VALARM triggers). Files only: no account, no sync, no network.

#include <windows.h>

#include <cstdio>
#include <map>
#include <sstream>
#include <vector>

#include "laya/sqlite.h"
#include "tasks/planner.h"
#include "tasks/recurrence.h"

namespace th::tasks {

using namespace std::chrono;

namespace {

std::string escape(const std::string& s) {
    std::string o;
    for (char c : s) {
        if (c == '\\' || c == ';' || c == ',') o += '\\', o += c;
        else if (c == '\n') o += "\\n";
        else if (c != '\r') o += c;
    }
    return o;
}

std::string unescape(const std::string& s) {
    std::string o;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            const char c = s[++i];
            o += c == 'n' || c == 'N' ? '\n' : c;
        } else {
            o += s[i];
        }
    }
    return o;
}

// Lines longer than 75 bytes are folded (CRLF + space), never inside a UTF-8 character.
std::string fold(const std::string& line) {
    std::string o;
    std::size_t col = 0;
    for (std::size_t i = 0; i < line.size(); ++i) {
        const auto c = static_cast<unsigned char>(line[i]);
        if (col >= 74 && (c & 0xC0) != 0x80) {
            o += "\r\n ";
            col = 1;
        }
        o += line[i];
        ++col;
    }
    return o + "\r\n";
}

std::string ics_time(const LocalTime& t) {
    char b[24];
    if (t.has_time())
        std::snprintf(b, sizeof(b), "%04d%02u%02uT%02d%02d00", static_cast<int>(t.date.year()), static_cast<unsigned>(t.date.month()),
                      static_cast<unsigned>(t.date.day()), t.minute / 60, t.minute % 60);
    else
        std::snprintf(b, sizeof(b), "%04d%02u%02u", static_cast<int>(t.date.year()), static_cast<unsigned>(t.date.month()),
                      static_cast<unsigned>(t.date.day()));
    return b;
}

std::string utc_stamp() {
    SYSTEMTIME st;
    GetSystemTime(&st);
    char b[24];
    std::snprintf(b, sizeof(b), "%04u%02u%02uT%02u%02u%02uZ", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    return b;
}

// "20261127", "20261127T090000" (floating/local), "20261127T090000Z" (UTC -> local).
std::optional<LocalTime> parse_ics_time(const std::string& v) {
    if (v.size() < 8) return std::nullopt;
    SYSTEMTIME st{};
    st.wYear = static_cast<WORD>(std::atoi(v.substr(0, 4).c_str()));
    st.wMonth = static_cast<WORD>(std::atoi(v.substr(4, 2).c_str()));
    st.wDay = static_cast<WORD>(std::atoi(v.substr(6, 2).c_str()));
    LocalTime t;
    if (v.size() >= 13 && v[8] == 'T') {
        st.wHour = static_cast<WORD>(std::atoi(v.substr(9, 2).c_str()));
        st.wMinute = static_cast<WORD>(std::atoi(v.substr(11, 2).c_str()));
        if (v.back() == 'Z') {
            SYSTEMTIME local{};
            if (SystemTimeToTzSpecificLocalTime(nullptr, &st, &local)) st = local;
        }
        t.minute = st.wHour * 60 + st.wMinute;
    }
    t.date = year{st.wYear} / month{st.wMonth} / std::chrono::day{st.wDay};
    if (!t.date.ok()) return std::nullopt;
    return t;
}

// "-PT15M", "-P1D", "-PT1H30M", "P1DT2H" -> minutes (sign kept).
long long parse_duration(const std::string& v) {
    long long sign = 1, total = 0, num = 0;
    bool in_time = false;
    for (char c : v) {
        if (c == '-') sign = -1;
        else if (c == 'T') in_time = true;
        else if (c >= '0' && c <= '9') num = num * 10 + (c - '0');
        else {
            if (c == 'W') total += num * 7 * 1440;
            else if (c == 'D') total += num * 1440;
            else if (c == 'H' && in_time) total += num * 60;
            else if (c == 'M' && in_time) total += num;
            num = 0;
        }
    }
    return sign * total;
}

}  // namespace

std::string Planner::export_ics() {
    std::string o = "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//TaskHearing//Local calendar//EN\r\nCALSCALE:GREGORIAN\r\n";
    const std::string stamp = utc_stamp();
    std::vector<Event> events;
    {
        laya::Stmt s(db_, "SELECT id FROM events ORDER BY start");
        std::vector<std::int64_t> ids;
        while (s.row()) ids.push_back(s.i64(0));
        for (auto id : ids)
            if (auto e = event(id)) events.push_back(*e);
    }
    for (const Event& e : events) {
        const auto start = parse_local(e.start);
        if (!start) continue;
        o += "BEGIN:VEVENT\r\n";
        o += fold("UID:" + e.uid);
        o += "DTSTAMP:" + stamp + "\r\n";
        if (start->has_time()) {
            o += "DTSTART:" + ics_time(*start) + "\r\n";
            const auto end = parse_local(e.end);
            o += "DTEND:" + ics_time(end ? *end : add_minutes(*start, 30)) + "\r\n";
        } else {
            // All-day: DTEND is the day after the last day (exclusive).
            const auto last_day = parse_local(e.end);
            const LocalTime after{year_month_day{sys_days{(last_day ? last_day->date : start->date)} + days{1}}, -1};
            o += "DTSTART;VALUE=DATE:" + ics_time(*start) + "\r\n";
            o += "DTEND;VALUE=DATE:" + ics_time(after) + "\r\n";
        }
        o += fold("SUMMARY:" + escape(e.title));
        if (!e.notes.empty()) o += fold("DESCRIPTION:" + escape(e.notes));
        if (!e.rrule.empty()) o += fold("RRULE:" + e.rrule);
        for (const Reminder& r : reminders(e.id)) {
            o += "BEGIN:VALARM\r\nACTION:DISPLAY\r\n" + fold("DESCRIPTION:" + escape(e.title));
            // All-day reminders count from 09:00 in the app; in the file they count from midnight.
            const int off = start->has_time() ? r.offset_min : r.offset_min - 9 * 60;
            o += off >= 0 ? "TRIGGER:-PT" + std::to_string(off) + "M\r\n" : "TRIGGER:PT" + std::to_string(-off) + "M\r\n";
            o += "END:VALARM\r\n";
        }
        o += "END:VEVENT\r\n";
    }
    return o + "END:VCALENDAR\r\n";
}

int Planner::import_ics(const std::string& text, std::string* note) {
    // Unfold: a line starting with a space or tab continues the previous one.
    std::vector<std::string> lines;
    std::istringstream in(text);
    for (std::string l; std::getline(in, l);) {
        if (!l.empty() && l.back() == '\r') l.pop_back();
        if (!l.empty() && (l[0] == ' ' || l[0] == '\t') && !lines.empty()) lines.back() += l.substr(1);
        else lines.push_back(l);
    }
    int added = 0, skipped = 0, unsupported = 0;
    std::map<std::string, std::string> ev;   // property -> value (with ";VALUE=DATE" noted)
    std::vector<int> alarms;
    bool in_event = false, in_alarm = false;
    for (const std::string& l : lines) {
        const auto colon = l.find(':');
        if (colon == std::string::npos) continue;
        std::string name = l.substr(0, colon);
        const std::string value = l.substr(colon + 1);
        std::string params;
        if (const auto semi = name.find(';'); semi != std::string::npos) {
            params = name.substr(semi + 1);
            name = name.substr(0, semi);
        }
        for (auto& c : name) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        if (name == "BEGIN" && value == "VEVENT") {
            in_event = true;
            ev.clear();
            alarms.clear();
        } else if (name == "BEGIN" && value == "VALARM" && in_event) {
            in_alarm = true;
        } else if (name == "END" && value == "VALARM") {
            in_alarm = false;
        } else if (name == "TRIGGER" && in_alarm) {
            if (params.find("VALUE=DATE-TIME") == std::string::npos) alarms.push_back(static_cast<int>(-parse_duration(value)));
        } else if (name == "END" && value == "VEVENT" && in_event) {
            in_event = false;
            const auto start = parse_ics_time(ev["DTSTART"]);
            if (!start || ev["SUMMARY"].empty()) {
                ++skipped;
                continue;
            }
            Event e;
            e.uid = ev["UID"];
            if (!e.uid.empty()) {
                laya::Stmt s(db_, "SELECT 1 FROM events WHERE uid = ?");
                s.bind(1, e.uid);
                if (s.row()) {
                    ++skipped;  // already imported
                    continue;
                }
            }
            e.title = unescape(ev["SUMMARY"]);
            e.notes = unescape(ev["DESCRIPTION"]);
            e.start = format_local(*start);
            if (auto end = parse_ics_time(ev["DTEND"])) {
                if (start->has_time()) e.end = format_local(*end);
                else if (sys_days{end->date} - sys_days{start->date} > days{1})
                    e.end = format_date(year_month_day{sys_days{end->date} - days{1}});
            } else if (!ev["DURATION"].empty() && start->has_time()) {
                e.end = format_local(add_minutes(*start, parse_duration(ev["DURATION"])));
            }
            e.rrule = ev["RRULE"];
            if (!e.rrule.empty() && !rrule_supported(e.rrule)) ++unsupported;
            std::vector<int> offsets;
            for (int a : alarms) offsets.push_back(start->has_time() ? a : a + 9 * 60);
            if (add_event(e, offsets)) ++added;
        } else if (in_event && !in_alarm) {
            ev[name] = value;
        }
    }
    if (note) {
        *note = std::to_string(added) + " added";
        if (skipped) *note += ", " + std::to_string(skipped) + " skipped (already here or incomplete)";
        if (unsupported) *note += ", " + std::to_string(unsupported) + " with repeat rules shown as one-off";
    }
    return added;
}

}  // namespace th::tasks
