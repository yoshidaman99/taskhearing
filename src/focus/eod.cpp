#include "focus/eod.h"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <map>

namespace th::focus {

namespace {

// Minutes between two "YYYY-MM-DD HH:MM:SS" local times (0 if either is unreadable).
int minutes_between(const std::string& a, const std::string& b) {
    auto parse = [](const std::string& s, std::time_t& out) {
        std::tm t{};
        if (std::sscanf(s.c_str(), "%d-%d-%d %d:%d:%d", &t.tm_year, &t.tm_mon, &t.tm_mday, &t.tm_hour, &t.tm_min, &t.tm_sec) < 5)
            return false;
        t.tm_year -= 1900;
        t.tm_mon -= 1;
        t.tm_isdst = -1;
        out = std::mktime(&t);
        return out != static_cast<std::time_t>(-1);
    };
    std::time_t x = 0, y = 0;
    if (!parse(a, x) || !parse(b, y) || y < x) return 0;
    return static_cast<int>((y - x) / 60);
}

bool on_day(const std::string& at, const std::string& date) { return at.size() >= 10 && at.compare(0, 10, date) == 0; }

std::string plural(int n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

}  // namespace

std::string minutes_words(int m) {
    if (m < 60) return std::to_string(m) + " min";
    return std::to_string(m / 60) + " h" + (m % 60 ? " " + std::to_string(m % 60) + " min" : std::string());
}

EodReport build_eod(Focus& f, tasks::Planner& p, const std::string& date, const std::string& now) {
    EodReport r;
    r.date = date;

    // Focus blocks today, and today's focus minutes per task.
    std::map<std::int64_t, int> today_min;
    for (const auto& s : f.sessions(date, date)) {
        if (s.kind != "focus") continue;
        const int m = s.end.empty() ? minutes_between(s.start, now) : s.actual_min;
        r.focus_min += m;
        ++r.blocks;
        if (s.task_id) today_min[s.task_id] += m;
    }

    for (const auto& t : p.tasks(true)) {
        EodTask e;
        e.id = t.id;
        e.title = t.title;
        e.done = t.status == "done";
        e.estimate_min = f.plan(t.id).estimate_min;
        if (e.done && on_day(t.done_at, date)) {
            e.focus_min = f.minutes_spent(t.id);
            r.finished.push_back(e);
        }
        if (on_day(t.created, date)) {
            EodTask c = e;
            c.focus_min = today_min.count(t.id) ? today_min[t.id] : 0;
            r.created.push_back(c);
        }
    }

    for (const auto id : f.top3(date)) {
        const auto t = p.task(id);
        if (!t || t->status == "done") continue;
        EodTask e;
        e.id = t->id;
        e.title = t->title;
        e.estimate_min = f.plan(t->id).estimate_min;
        e.focus_min = today_min.count(t->id) ? today_min[t->id] : 0;
        r.open_top3.push_back(e);
    }
    r.parked_open = static_cast<int>(f.parked(true).size());
    return r;
}

std::string eod_summary(const EodReport& r) {
    if (r.empty()) return "A quiet day: nothing was finished, focused on or heard today. Tomorrow is a fresh start.";
    std::string s;
    if (!r.finished.empty()) {
        s += "You finished " + plural(static_cast<int>(r.finished.size()), "task", "tasks");
        const auto& top = *std::max_element(r.finished.begin(), r.finished.end(),
                                            [](const EodTask& a, const EodTask& b) { return a.focus_min < b.focus_min; });
        if (r.finished.size() == 1) s += ": " + top.title;
        else if (top.focus_min > 0) s += ", the biggest being " + top.title + " (" + minutes_words(top.focus_min) + ")";
        s += ". ";
    } else {
        s += "Nothing was ticked off today. ";
    }
    if (r.focus_min > 0)
        s += "You focused for " + minutes_words(r.focus_min) + " in " + plural(r.blocks, "block", "blocks") + ". ";
    if (!r.created.empty()) s += plural(static_cast<int>(r.created.size()), "new task was", "new tasks were") + " added. ";
    if (!r.meetings.empty()) {
        int m = 0;
        for (const auto& x : r.meetings) m += x.minutes;
        s += "You were in " + plural(static_cast<int>(r.meetings.size()), "meeting", "meetings") + (m > 0 ? " for " + minutes_words(m) : "") + ". ";
    }
    if (!r.open_top3.empty())
        s += r.open_top3.size() == 1 ? "1 task from today's list is still open: move it to tomorrow or let it go."
                                     : std::to_string(r.open_top3.size()) + " tasks from today's list are still open: move them to tomorrow or let them go.";
    else if (!r.finished.empty())
        s += "Today's list is clear.";
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s;
}

std::string eod_facts(const EodReport& r) {
    std::string t = "Date: " + r.date + "\n";
    t += "Finished today:" + std::string(r.finished.empty() ? " none\n" : "\n");
    for (const auto& e : r.finished)
        t += "- " + e.title + (e.focus_min ? ", " + minutes_words(e.focus_min) + " of focus" : "") +
             (e.estimate_min ? ", estimated " + minutes_words(e.estimate_min) : "") + "\n";
    t += "Added today:" + std::string(r.created.empty() ? " none\n" : "\n");
    for (const auto& e : r.created) t += "- " + e.title + (e.done ? " (done)" : "") + "\n";
    t += "Focus time: " + minutes_words(r.focus_min) + " in " + plural(r.blocks, "block", "blocks") + "\n";
    for (const auto& m : r.meetings) t += "Meeting: " + (m.title.empty() ? std::string("untitled") : m.title) + ", " + minutes_words(m.minutes) + "\n";
    if (r.heard_lines) t += "Conversation heard: " + plural(r.heard_lines, "line", "lines") + "\n";
    t += "Still open from today's list:" + std::string(r.open_top3.empty() ? " none\n" : "\n");
    for (const auto& e : r.open_top3) t += "- " + e.title + "\n";
    return t;
}

std::string eod_text(const EodReport& r, const std::string& summary) {
    std::string t = "End of day, " + r.date + "\n\n" + summary + "\n\n";
    if (!r.finished.empty()) {
        t += "Finished\n";
        for (const auto& e : r.finished) {
            t += "- " + e.title;
            if (e.focus_min) t += " (" + minutes_words(e.focus_min) + (e.estimate_min ? " of " + minutes_words(e.estimate_min) + " planned" : "") + ")";
            t += "\n";
        }
        t += "\n";
    }
    if (!r.created.empty()) {
        t += "Added\n";
        for (const auto& e : r.created) t += "- " + e.title + (e.done ? " (done)" : "") + "\n";
        t += "\n";
    }
    t += "Focus: " + minutes_words(r.focus_min) + " in " + plural(r.blocks, "block", "blocks") + "\n";
    for (const auto& m : r.meetings) t += "Meeting: " + (m.title.empty() ? std::string("Meeting") : m.title) + ", " + minutes_words(m.minutes) + "\n";
    if (!r.open_top3.empty()) {
        t += "\nStill open\n";
        for (const auto& e : r.open_top3) t += "- " + e.title + "\n";
    }
    return t;
}

}  // namespace th::focus
