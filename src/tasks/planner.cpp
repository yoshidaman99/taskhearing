#include "tasks/planner.h"

#include <algorithm>
#include <cstdio>
#include <set>
#include <sstream>

#include "laya/db.h"
#include "laya/files.h"
#include "laya/sqlite.h"
#include "laya/store.h"
#include "laya/text.h"
#include "tasks/recurrence.h"

namespace th::tasks {

using laya::Stmt;
using namespace std::chrono;

namespace {

const char* kSchema = R"(
CREATE TABLE IF NOT EXISTS suggestions(
  id INTEGER PRIMARY KEY, created TEXT, session TEXT, line_from INTEGER DEFAULT 0, line_to INTEGER DEFAULT 0,
  title TEXT NOT NULL, owner TEXT DEFAULT 'me', when_text TEXT DEFAULT '', due TEXT DEFAULT '',
  priority TEXT DEFAULT 'normal', quote TEXT DEFAULT '', status TEXT DEFAULT 'pending', task_id INTEGER DEFAULT 0);
CREATE INDEX IF NOT EXISTS suggestions_status ON suggestions(status);
CREATE TABLE IF NOT EXISTS tasks(
  id INTEGER PRIMARY KEY, created TEXT, title TEXT NOT NULL, notes TEXT DEFAULT '', due TEXT DEFAULT '',
  priority TEXT DEFAULT 'normal', status TEXT DEFAULT 'open', locked INTEGER DEFAULT 0, session TEXT DEFAULT '',
  line_id INTEGER DEFAULT 0, suggestion_id INTEGER DEFAULT 0, event_id INTEGER DEFAULT 0, done_at TEXT DEFAULT '');
CREATE TABLE IF NOT EXISTS events(
  id INTEGER PRIMARY KEY, uid TEXT UNIQUE, title TEXT NOT NULL, notes TEXT DEFAULT '', start TEXT NOT NULL,
  end_ TEXT DEFAULT '', rrule TEXT DEFAULT '', task_id INTEGER DEFAULT 0);
CREATE INDEX IF NOT EXISTS events_start ON events(start);
CREATE TABLE IF NOT EXISTS reminders(
  id INTEGER PRIMARY KEY, event_id INTEGER NOT NULL, offset_min INTEGER NOT NULL, persistent INTEGER DEFAULT 0,
  created TEXT DEFAULT '', last_occ TEXT DEFAULT '', fired_at TEXT DEFAULT '', snooze_until TEXT DEFAULT '',
  acked_occ TEXT DEFAULT '');
CREATE INDEX IF NOT EXISTS reminders_event ON reminders(event_id);
CREATE TABLE IF NOT EXISTS meta(key TEXT PRIMARY KEY, value TEXT);
INSERT OR IGNORE INTO meta VALUES('plan_rev', '0');
)";

const char* kSugCols = "id, created, session, line_from, line_to, title, owner, when_text, due, priority, quote, status, task_id";
const char* kTaskCols = "id, created, title, notes, due, priority, status, locked, session, line_id, suggestion_id, event_id, done_at";
const char* kEventCols = "id, uid, title, notes, start, end_, rrule, task_id";

Suggestion read_sug(const Stmt& s) {
    Suggestion g;
    g.id = s.i64(0);
    g.created = s.text(1);
    g.session = s.text(2);
    g.line_from = s.i64(3);
    g.line_to = s.i64(4);
    g.title = s.text(5);
    g.owner = s.text(6);
    g.when_text = s.text(7);
    g.due = s.text(8);
    g.priority = s.text(9);
    g.quote = s.text(10);
    g.status = s.text(11);
    g.task_id = s.i64(12);
    return g;
}

Task read_task(const Stmt& s) {
    Task t;
    t.id = s.i64(0);
    t.created = s.text(1);
    t.title = s.text(2);
    t.notes = s.text(3);
    t.due = s.text(4);
    t.priority = s.text(5);
    t.status = s.text(6);
    t.locked = s.i64(7) != 0;
    t.session = s.text(8);
    t.line_id = s.i64(9);
    t.suggestion_id = s.i64(10);
    t.event_id = s.i64(11);
    t.done_at = s.text(12);
    return t;
}

Event read_event(const Stmt& s) {
    Event e;
    e.id = s.i64(0);
    e.uid = s.text(1);
    e.title = s.text(2);
    e.notes = s.text(3);
    e.start = s.text(4);
    e.end = s.text(5);
    e.rrule = s.text(6);
    e.task_id = s.i64(7);
    return e;
}

std::string new_uid() {
    static unsigned counter = 0;
    char b[64];
    std::snprintf(b, sizeof(b), "%llx-%x-%x@taskhearing.local",
                  static_cast<unsigned long long>(system_clock::now().time_since_epoch().count()), GetCurrentProcessId(),
                  ++counter);
    return b;
}

// All-day occurrences count from 09:00 for reminders.
LocalTime alarm_base(const LocalTime& start) { return start.has_time() ? start : LocalTime{start.date, 9 * 60}; }

// Word-overlap similarity of two task titles (0..1).
double title_similarity(const std::string& a, const std::string& b) {
    auto wa = laya::norm_words(a), wb = laya::norm_words(b);
    static const std::set<std::string> kSkip = {"the", "a", "an", "to", "my", "for", "about", "with", "on", "of", "and"};
    std::set<std::string> sa, sb;
    for (auto& w : wa)
        if (!kSkip.count(w)) sa.insert(w);
    for (auto& w : wb)
        if (!kSkip.count(w)) sb.insert(w);
    if (sa.empty() || sb.empty()) return 0;
    std::size_t common = 0;
    for (const auto& w : sa) common += sb.count(w);
    return static_cast<double>(common) / static_cast<double>(std::max(sa.size(), sb.size()));
}

}  // namespace

std::vector<int> default_offsets(bool all_day) { return all_day ? std::vector<int>{24 * 60, 0} : std::vector<int>{24 * 60, 60, 10}; }

Planner::~Planner() {
    if (db_) sqlite3_close(db_);
}

bool Planner::exec(const char* sql) { return sqlite3_exec(db_, sql, nullptr, nullptr, nullptr) == SQLITE_OK; }
void Planner::bump() { exec("UPDATE meta SET value = CAST(value AS INTEGER) + 1 WHERE key = 'plan_rev'"); }

std::int64_t Planner::revision() {
    Stmt s(db_, "SELECT CAST(value AS INTEGER) FROM meta WHERE key = 'plan_rev'");
    return s.row() ? s.i64(0) : 0;
}

bool Planner::open(const std::filesystem::path& file, std::string& error) {
    db_ = laya::open_database(file, error);
    if (!db_) return false;
    sqlite3_busy_timeout(db_, 5000);
    exec("PRAGMA journal_mode=WAL; PRAGMA synchronous=NORMAL;");
    if (!exec(kSchema)) {
        error = std::string("couldn't create tables: ") + sqlite3_errmsg(db_);
        return false;
    }
    return true;
}

// ---------------------------------------------------------------- Task Inbox

std::int64_t Planner::add_suggestion(const Suggestion& g) {
    Stmt s(db_, "INSERT INTO suggestions(created, session, line_from, line_to, title, owner, when_text, due, priority, quote, status) "
                "VALUES(?,?,?,?,?,?,?,?,?,?,'pending')");
    s.bind(1, laya::now_local()).bind(2, g.session).bind(3, g.line_from).bind(4, g.line_to).bind(5, g.title);
    s.bind(6, g.owner).bind(7, g.when_text).bind(8, g.due).bind(9, g.priority).bind(10, g.quote);
    if (!s.done()) return 0;
    bump();
    return sqlite3_last_insert_rowid(db_);
}

std::vector<Suggestion> Planner::suggestions(const std::string& status) {
    std::vector<Suggestion> out;
    Stmt s(db_, (std::string("SELECT ") + kSugCols + " FROM suggestions WHERE status = ? ORDER BY id").c_str());
    s.bind(1, status);
    while (s.row()) out.push_back(read_sug(s));
    return out;
}

std::optional<Suggestion> Planner::suggestion(std::int64_t id) {
    Stmt s(db_, (std::string("SELECT ") + kSugCols + " FROM suggestions WHERE id = ?").c_str());
    s.bind(1, id);
    if (!s.row()) return std::nullopt;
    return read_sug(s);
}

bool Planner::is_known(const std::string& title, const std::string& session) {
    {
        // Rejected ones count too: a "no" shouldn't come back two minutes later.
        // Anything still waiting in the Inbox counts, whichever conversation it came from.
        Stmt s(db_, "SELECT title FROM suggestions WHERE session = ? OR status = 'pending'");
        s.bind(1, session);
        while (s.row())
            if (title_similarity(title, s.text(0)) >= 0.6) return true;
    }
    Stmt t(db_, "SELECT title FROM tasks WHERE status = 'open'");
    while (t.row())
        if (title_similarity(title, t.text(0)) >= 0.6) return true;
    return false;
}

std::int64_t Planner::accept(std::int64_t suggestion_id, const std::optional<Suggestion>& edited) {
    auto g = suggestion(suggestion_id);
    if (!g || g->status != "pending") return 0;
    if (edited) {
        g->title = edited->title;
        g->due = edited->due;
        g->priority = edited->priority;
        g->owner = edited->owner;
    }
    Task t;
    t.title = g->title;
    t.due = g->due;
    t.priority = g->priority;
    t.session = g->session;
    t.line_id = g->line_from;
    t.suggestion_id = g->id;
    if (g->owner == "other") t.notes = "Someone else's task (from the conversation): " + g->quote;
    else if (!g->quote.empty()) t.notes = "Said: \"" + g->quote + "\"";
    const std::int64_t task_id = add_task(t);
    if (!task_id) return 0;
    Stmt s(db_, "UPDATE suggestions SET status = 'accepted', task_id = ?, title = ?, due = ?, priority = ?, owner = ? WHERE id = ?");
    s.bind(1, task_id).bind(2, g->title).bind(3, g->due).bind(4, g->priority).bind(5, g->owner).bind(6, g->id).done();
    bump();
    return task_id;
}

bool Planner::reject(std::int64_t suggestion_id) {
    Stmt s(db_, "UPDATE suggestions SET status = 'rejected' WHERE id = ? AND status = 'pending'");
    if (!s.bind(1, suggestion_id).done() || sqlite3_changes(db_) != 1) return false;
    bump();
    return true;
}

// ---------------------------------------------------------------- Tasks

void Planner::make_event_for_task(Task& t) {
    if (t.due.empty() || t.event_id) return;
    const auto due = parse_local(t.due);
    if (!due) return;
    Event e;
    e.title = t.title;
    e.start = format_local(*due);
    e.end = due->has_time() ? format_local(add_minutes(*due, 30)) : "";
    e.task_id = t.id;
    t.event_id = add_event(e, default_offsets(!due->has_time()));
}

std::int64_t Planner::add_task(const Task& in, bool with_event) {
    Task t = in;
    Stmt s(db_, "INSERT INTO tasks(created, title, notes, due, priority, status, locked, session, line_id, suggestion_id) "
                "VALUES(?,?,?,?,?,?,?,?,?,?)");
    s.bind(1, laya::now_local()).bind(2, t.title).bind(3, t.notes).bind(4, t.due).bind(5, t.priority).bind(6, t.status);
    s.bind(7, t.locked ? 1 : 0).bind(8, t.session).bind(9, t.line_id).bind(10, t.suggestion_id);
    if (!s.done()) return 0;
    t.id = sqlite3_last_insert_rowid(db_);
    if (with_event) {
        make_event_for_task(t);
        if (t.event_id) {
            Stmt u(db_, "UPDATE tasks SET event_id = ? WHERE id = ?");
            u.bind(1, t.event_id).bind(2, t.id).done();
        }
    }
    bump();
    return t.id;
}

std::vector<Task> Planner::tasks(bool include_done) {
    std::vector<Task> out;
    // Open first; by due (no due date last), then priority.
    std::string sql = std::string("SELECT ") + kTaskCols + " FROM tasks " + (include_done ? "" : "WHERE status = 'open' ") +
                      "ORDER BY status = 'done', due = '', due, CASE priority WHEN 'high' THEN 0 WHEN 'normal' THEN 1 ELSE 2 END, id";
    Stmt s(db_, sql.c_str());
    while (s.row()) out.push_back(read_task(s));
    return out;
}

std::optional<Task> Planner::task(std::int64_t id) {
    Stmt s(db_, (std::string("SELECT ") + kTaskCols + " FROM tasks WHERE id = ?").c_str());
    s.bind(1, id);
    if (!s.row()) return std::nullopt;
    return read_task(s);
}

bool Planner::update_task(const Task& in) {
    auto old = task(in.id);
    if (!old) return false;
    Task t = in;
    t.event_id = old->event_id;
    if (t.due != old->due) {
        if (t.event_id && t.due.empty()) {
            delete_event(t.event_id);
            t.event_id = 0;
        } else if (t.event_id) {
            auto e = event(t.event_id);
            const auto due = parse_local(t.due);
            if (e && due) {
                e->start = format_local(*due);
                e->end = due->has_time() ? format_local(add_minutes(*due, 30)) : "";
                update_event(*e);
                set_reminders(e->id, default_offsets(!due->has_time()), false);
            }
        } else {
            make_event_for_task(t);
        }
    }
    if (t.event_id && t.title != old->title) {
        if (auto e = event(t.event_id)) {
            e->title = t.title;
            update_event(*e);
        }
    }
    Stmt s(db_, "UPDATE tasks SET title = ?, notes = ?, due = ?, priority = ?, locked = ?, event_id = ? WHERE id = ?");
    s.bind(1, t.title).bind(2, t.notes).bind(3, t.due).bind(4, t.priority).bind(5, t.locked ? 1 : 0).bind(6, t.event_id).bind(7, t.id);
    const bool ok = s.done();
    bump();
    return ok;
}

bool Planner::set_done(std::int64_t id, bool done) {
    auto t = task(id);
    if (!t) return false;
    Stmt s(db_, "UPDATE tasks SET status = ?, done_at = ? WHERE id = ?");
    s.bind(1, std::string(done ? "done" : "open")).bind(2, done ? laya::now_local() : std::string()).bind(3, id).done();
    // A finished task stops alarming; reopening it brings the default reminders back.
    if (t->event_id) {
        const auto due = parse_local(t->due);
        set_reminders(t->event_id, done || !due ? std::vector<int>{} : default_offsets(!due->has_time()), false);
    }
    bump();
    return true;
}

bool Planner::delete_task(std::int64_t id) {
    auto t = task(id);
    if (!t) return false;
    if (t->event_id) delete_event(t->event_id);
    Stmt s(db_, "DELETE FROM tasks WHERE id = ?");
    s.bind(1, id).done();
    bump();
    return true;
}

// ---------------------------------------------------------------- Calendar

std::int64_t Planner::add_event(const Event& e, const std::vector<int>& offsets) {
    Stmt s(db_, "INSERT INTO events(uid, title, notes, start, end_, rrule, task_id) VALUES(?,?,?,?,?,?,?)");
    s.bind(1, e.uid.empty() ? new_uid() : e.uid).bind(2, e.title).bind(3, e.notes).bind(4, e.start).bind(5, e.end);
    s.bind(6, e.rrule).bind(7, e.task_id);
    if (!s.done()) return 0;
    const std::int64_t id = sqlite3_last_insert_rowid(db_);
    set_reminders(id, offsets, false);
    bump();
    return id;
}

bool Planner::update_event(const Event& e) {
    Stmt s(db_, "UPDATE events SET title = ?, notes = ?, start = ?, end_ = ?, rrule = ? WHERE id = ?");
    const bool ok = s.bind(1, e.title).bind(2, e.notes).bind(3, e.start).bind(4, e.end).bind(5, e.rrule).bind(6, e.id).done();
    // Moved: the reminders start over for the new time.
    Stmt r(db_, "UPDATE reminders SET last_occ = '', fired_at = '', snooze_until = '', acked_occ = '', created = ? WHERE event_id = ?");
    r.bind(1, format_local(clock_())).bind(2, e.id).done();
    bump();
    return ok;
}

bool Planner::delete_event(std::int64_t id) {
    Stmt r(db_, "DELETE FROM reminders WHERE event_id = ?");
    r.bind(1, id).done();
    Stmt s(db_, "DELETE FROM events WHERE id = ?");
    s.bind(1, id).done();
    Stmt t(db_, "UPDATE tasks SET event_id = 0 WHERE event_id = ?");
    t.bind(1, id).done();
    bump();
    return true;
}

std::optional<Event> Planner::event(std::int64_t id) {
    Stmt s(db_, (std::string("SELECT ") + kEventCols + " FROM events WHERE id = ?").c_str());
    s.bind(1, id);
    if (!s.row()) return std::nullopt;
    return read_event(s);
}

std::vector<Occurrence> Planner::occurrences(const year_month_day& from, const year_month_day& to) {
    std::vector<Occurrence> out;
    // One-off events in range, plus every repeating event (expanded here).
    Stmt s(db_, (std::string("SELECT ") + kEventCols + " FROM events WHERE rrule <> '' OR (substr(start, 1, 10) <= ? AND "
                 "(CASE WHEN end_ = '' THEN substr(start, 1, 10) ELSE substr(end_, 1, 10) END) >= ?) ORDER BY start").c_str());
    s.bind(1, format_date(to)).bind(2, format_date(from));
    while (s.row()) {
        const Event e = read_event(s);
        const auto start = parse_local(e.start);
        if (!start) continue;
        const auto end = parse_local(e.end);
        const long long dur = end ? minutes_between(*start, *end) : (start->has_time() ? 60 : 0);
        // Multi-day one-offs must show on days after their start.
        const year_month_day from_adj = e.rrule.empty() ? year_month_day{sys_days{from} - days{std::max(0LL, dur / 1440)}} : from;
        for (const LocalTime& t : expand_rrule(*start, e.rrule, from_adj, to)) {
            Occurrence o{e, t, t};
            o.end = add_minutes(t, dur);
            if (!t.has_time()) o.end.minute = -1;
            out.push_back(o);
        }
    }
    std::sort(out.begin(), out.end(), [](const Occurrence& a, const Occurrence& b) {
        return format_local(a.start) < format_local(b.start);
    });
    return out;
}

std::vector<Reminder> Planner::reminders(std::int64_t event_id) {
    std::vector<Reminder> out;
    Stmt s(db_, "SELECT id, event_id, offset_min, persistent FROM reminders WHERE event_id = ? ORDER BY offset_min DESC");
    s.bind(1, event_id);
    while (s.row()) out.push_back({s.i64(0), s.i64(1), static_cast<int>(s.i64(2)), s.i64(3) != 0});
    return out;
}

bool Planner::set_reminders(std::int64_t event_id, const std::vector<int>& offsets, bool persistent) {
    Stmt d(db_, "DELETE FROM reminders WHERE event_id = ?");
    d.bind(1, event_id).done();
    const std::string now = format_local(clock_());
    for (int off : offsets) {
        Stmt s(db_, "INSERT INTO reminders(event_id, offset_min, persistent, created) VALUES(?,?,?,?)");
        s.bind(1, event_id).bind(2, off).bind(3, persistent ? 1 : 0).bind(4, now).done();
    }
    bump();
    return true;
}

// ---------------------------------------------------------------- Alarms

std::vector<Alarm> Planner::due_alarms(const LocalTime& now) {
    std::vector<Alarm> out;
    const std::string now_s = format_local(now);
    struct Row {
        std::int64_t id, event_id;
        int offset;
        bool persistent;
        std::string created, last_occ, fired_at, snooze, acked;
    };
    std::vector<Row> rows;
    {
        Stmt s(db_, "SELECT id, event_id, offset_min, persistent, created, last_occ, fired_at, snooze_until, acked_occ FROM reminders");
        while (s.row())
            rows.push_back({s.i64(0), s.i64(1), static_cast<int>(s.i64(2)), s.i64(3) != 0, s.text(4), s.text(5), s.text(6),
                            s.text(7), s.text(8)});
    }
    for (const Row& r : rows) {
        const auto ev = event(r.event_id);
        if (!ev) continue;
        auto make = [&](const LocalTime& start, bool repeat) {
            Alarm a;
            a.reminder_id = r.id;
            a.event_id = ev->id;
            a.task_id = ev->task_id;
            a.title = ev->title;
            a.start = start;
            a.offset_min = r.offset;
            a.repeat = repeat;
            return a;
        };
        // 1. A snooze ran out.
        if (!r.snooze.empty() && r.snooze <= now_s) {
            if (auto occ = parse_local(r.last_occ)) out.push_back(make(*occ, true));
            Stmt u(db_, "UPDATE reminders SET snooze_until = '', fired_at = ? WHERE id = ?");
            u.bind(1, now_s).bind(2, r.id).done();
            continue;
        }
        // 2. A new occurrence reached its reminder time (missed ones up to 12 h old still count,
        //    but never ones that were already past when the reminder was created).
        const year_month_day from{sys_days{now.date} - days{1}};
        const year_month_day to{sys_days{now.date} + days{r.offset / 1440 + 2}};
        const auto start = parse_local(ev->start);
        if (!start) continue;
        std::optional<LocalTime> hit;
        for (const LocalTime& occ : expand_rrule(*start, ev->rrule, from, to)) {
            const std::string key = format_local(occ);
            if (!r.last_occ.empty() && key <= r.last_occ) continue;
            const LocalTime fire = add_minutes(alarm_base(occ), -r.offset);
            const std::string fire_s = format_local(fire);
            if (fire_s > now_s || minutes_between(fire, now) > 12 * 60) continue;
            if (!r.created.empty() && fire_s < r.created) continue;
            hit = occ;  // keep the latest due occurrence
        }
        if (hit) {
            out.push_back(make(*hit, false));
            Stmt u(db_, "UPDATE reminders SET last_occ = ?, fired_at = ?, snooze_until = '' WHERE id = ?");
            u.bind(1, format_local(*hit)).bind(2, now_s).bind(3, r.id).done();
            continue;
        }
        // 3. "Keep reminding until I acknowledge": every 2 minutes, for up to 12 hours.
        if (r.persistent && !r.last_occ.empty() && r.acked != r.last_occ && r.snooze.empty()) {
            const auto fired = parse_local(r.fired_at);
            const auto occ = parse_local(r.last_occ);
            if (fired && occ && minutes_between(*fired, now) >= 2 && minutes_between(alarm_base(*occ), now) <= 12 * 60) {
                out.push_back(make(*occ, true));
                Stmt u(db_, "UPDATE reminders SET fired_at = ? WHERE id = ?");
                u.bind(1, now_s).bind(2, r.id).done();
            }
        }
    }
    return out;
}

bool Planner::snooze(std::int64_t reminder_id, const LocalTime& until) {
    Stmt s(db_, "UPDATE reminders SET snooze_until = ? WHERE id = ?");
    return s.bind(1, format_local(until)).bind(2, reminder_id).done() && sqlite3_changes(db_) == 1;
}

bool Planner::acknowledge(std::int64_t reminder_id) {
    Stmt s(db_, "UPDATE reminders SET acked_occ = last_occ, snooze_until = '' WHERE id = ?");
    return s.bind(1, reminder_id).done() && sqlite3_changes(db_) == 1;
}

}  // namespace th::tasks
