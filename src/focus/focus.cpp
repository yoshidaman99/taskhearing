#include "focus/focus.h"

#include <algorithm>
#include <chrono>
#include <set>

#include "laya/sqlite.h"
#include "laya/store.h"

namespace th::focus {

using laya::Stmt;
using namespace std::chrono;

namespace {

const char* kSchema = R"(
CREATE TABLE IF NOT EXISTS top3(day TEXT NOT NULL, slot INTEGER NOT NULL, task_id INTEGER NOT NULL, PRIMARY KEY(day, task_id));
CREATE TABLE IF NOT EXISTS task_plan(task_id INTEGER PRIMARY KEY, estimate_min INTEGER DEFAULT 0, first_step TEXT DEFAULT '');
CREATE TABLE IF NOT EXISTS steps(
  id INTEGER PRIMARY KEY, task_id INTEGER NOT NULL, ord INTEGER DEFAULT 0, title TEXT NOT NULL,
  minutes INTEGER DEFAULT 10, done INTEGER DEFAULT 0);
CREATE INDEX IF NOT EXISTS steps_task ON steps(task_id, ord);
CREATE TABLE IF NOT EXISTS sessions(
  id INTEGER PRIMARY KEY, task_id INTEGER DEFAULT 0, kind TEXT DEFAULT 'focus', start TEXT NOT NULL, end_ TEXT DEFAULT '',
  planned_min INTEGER DEFAULT 25, actual_min INTEGER DEFAULT 0, flow INTEGER DEFAULT 0);
CREATE TABLE IF NOT EXISTS parking(id INTEGER PRIMARY KEY, created TEXT, text TEXT NOT NULL, status TEXT DEFAULT 'open');
CREATE TABLE IF NOT EXISTS once_log(key TEXT PRIMARY KEY, at TEXT);
CREATE TABLE IF NOT EXISTS settings(key TEXT PRIMARY KEY, value TEXT);
)";

std::optional<year_month_day> day_of(const std::string& s) {
    const auto t = tasks::parse_local(s.substr(0, std::min<std::size_t>(10, s.size())));
    if (!t) return std::nullopt;
    return t->date;
}

Session read_session(Stmt& s) {
    Session x;
    x.id = s.i64(0);
    x.task_id = s.i64(1);
    x.kind = s.text(2);
    x.start = s.text(3);
    x.end = s.text(4);
    x.planned_min = static_cast<int>(s.i64(5));
    x.actual_min = static_cast<int>(s.i64(6));
    x.flow = s.i64(7) != 0;
    return x;
}

constexpr const char* kSessionCols = "id, task_id, kind, start, end_, planned_min, actual_min, flow";

}  // namespace

bool Focus::init(std::string& error) {
    char* msg = nullptr;
    if (sqlite3_exec(p_.handle(), kSchema, nullptr, nullptr, &msg) != SQLITE_OK) {
        error = std::string("focus tables: ") + (msg ? msg : "?");
        sqlite3_free(msg);
        return false;
    }
    return true;
}

// ---------------------------------------------------------------- Top 3

std::vector<std::int64_t> Focus::top3(const std::string& date) {
    std::vector<std::int64_t> out;
    // Tasks deleted since are dropped from the list.
    Stmt s(p_.handle(), "SELECT t.task_id FROM top3 t JOIN tasks k ON k.id = t.task_id WHERE t.day = ? ORDER BY t.slot");
    s.bind(1, date);
    while (s.row()) out.push_back(s.i64(0));
    return out;
}

bool Focus::add_top3(const std::string& date, std::int64_t task_id) {
    const auto now = top3(date);
    // As many as you want; only the same task twice is refused.
    if (std::find(now.begin(), now.end(), task_id) != now.end()) return false;
    Stmt s(p_.handle(), "INSERT INTO top3(day, slot, task_id) VALUES(?,?,?)");
    const bool ok = s.bind(1, date).bind(2, static_cast<int>(now.size())).bind(3, task_id).done();
    if (ok) p_.touch();
    return ok;
}

bool Focus::remove_top3(const std::string& date, std::int64_t task_id) {
    auto now = top3(date);
    now.erase(std::remove(now.begin(), now.end(), task_id), now.end());
    Stmt d(p_.handle(), "DELETE FROM top3 WHERE day = ?");
    d.bind(1, date).done();
    for (std::size_t i = 0; i < now.size(); ++i) {
        Stmt s(p_.handle(), "INSERT INTO top3(day, slot, task_id) VALUES(?,?,?)");
        s.bind(1, date).bind(2, static_cast<int>(i)).bind(3, now[i]).done();
    }
    p_.touch();
    return true;
}

bool Focus::move_top3(const std::string& date, std::int64_t task_id, int new_index) {
    auto now = top3(date);
    auto it = std::find(now.begin(), now.end(), task_id);
    if (it == now.end()) return false;
    now.erase(it);
    new_index = std::clamp(new_index, 0, static_cast<int>(now.size()));
    now.insert(now.begin() + new_index, task_id);
    Stmt d(p_.handle(), "DELETE FROM top3 WHERE day = ?");
    d.bind(1, date).done();
    for (std::size_t i = 0; i < now.size(); ++i) {
        Stmt s(p_.handle(), "INSERT INTO top3(day, slot, task_id) VALUES(?,?,?)");
        s.bind(1, date).bind(2, static_cast<int>(i)).bind(3, now[i]).done();
    }
    p_.touch();
    return true;
}

// ---------------------------------------------------------------- plan and steps

TaskPlan Focus::plan(std::int64_t task_id) {
    TaskPlan t;
    Stmt s(p_.handle(), "SELECT estimate_min, first_step FROM task_plan WHERE task_id = ?");
    s.bind(1, task_id);
    if (s.row()) {
        t.estimate_min = static_cast<int>(s.i64(0));
        t.first_step = s.text(1);
    }
    return t;
}

bool Focus::set_plan(std::int64_t task_id, const TaskPlan& t) {
    Stmt s(p_.handle(), "INSERT INTO task_plan(task_id, estimate_min, first_step) VALUES(?,?,?) "
                        "ON CONFLICT(task_id) DO UPDATE SET estimate_min = excluded.estimate_min, first_step = excluded.first_step");
    const bool ok = s.bind(1, task_id).bind(2, std::max(0, t.estimate_min)).bind(3, t.first_step).done();
    if (ok) p_.touch();
    return ok;
}

std::vector<Step> Focus::steps(std::int64_t task_id) {
    std::vector<Step> out;
    Stmt s(p_.handle(), "SELECT id, task_id, ord, title, minutes, done FROM steps WHERE task_id = ? ORDER BY ord, id");
    s.bind(1, task_id);
    while (s.row())
        out.push_back({s.i64(0), s.i64(1), static_cast<int>(s.i64(2)), s.text(3), static_cast<int>(s.i64(4)), s.i64(5) != 0});
    return out;
}

bool Focus::set_steps(std::int64_t task_id, const std::vector<Step>& steps) {
    sqlite3_exec(p_.handle(), "BEGIN", nullptr, nullptr, nullptr);
    Stmt d(p_.handle(), "DELETE FROM steps WHERE task_id = ?");
    d.bind(1, task_id).done();
    int ord = 0;
    for (const Step& x : steps) {
        if (x.title.empty()) continue;
        Stmt s(p_.handle(), "INSERT INTO steps(task_id, ord, title, minutes, done) VALUES(?,?,?,?,?)");
        s.bind(1, task_id).bind(2, ord++).bind(3, x.title).bind(4, std::clamp(x.minutes, 1, 240)).bind(5, x.done ? 1 : 0).done();
    }
    sqlite3_exec(p_.handle(), "COMMIT", nullptr, nullptr, nullptr);
    p_.touch();
    return true;
}

std::int64_t Focus::add_step(std::int64_t task_id, const std::string& title, int minutes) {
    if (title.empty()) return 0;
    Stmt s(p_.handle(), "INSERT INTO steps(task_id, ord, title, minutes) "
                        "VALUES(?, (SELECT COALESCE(MAX(ord), -1) + 1 FROM steps WHERE task_id = ?), ?, ?)");
    if (!s.bind(1, task_id).bind(2, task_id).bind(3, title).bind(4, std::clamp(minutes, 1, 240)).done()) return 0;
    p_.touch();
    return sqlite3_last_insert_rowid(p_.handle());
}

bool Focus::set_step_done(std::int64_t step_id, bool done) {
    Stmt s(p_.handle(), "UPDATE steps SET done = ? WHERE id = ?");
    const bool ok = s.bind(1, done ? 1 : 0).bind(2, step_id).done();
    p_.touch();
    return ok;
}

bool Focus::delete_step(std::int64_t step_id) {
    Stmt s(p_.handle(), "DELETE FROM steps WHERE id = ?");
    const bool ok = s.bind(1, step_id).done();
    p_.touch();
    return ok;
}

// ---------------------------------------------------------------- sessions

std::int64_t Focus::start_session(std::int64_t task_id, const std::string& kind, int planned_min, bool flow, const std::string& start) {
    if (auto r = running()) {
        const auto a = tasks::parse_local(r->start.substr(0, 16)), b = tasks::parse_local(start.substr(0, 16));
        end_session(r->id, start, a && b ? static_cast<int>(std::max(0LL, tasks::minutes_between(*a, *b))) : 0);
    }
    Stmt s(p_.handle(), "INSERT INTO sessions(task_id, kind, start, planned_min, flow) VALUES(?,?,?,?,?)");
    if (!s.bind(1, task_id).bind(2, kind).bind(3, start).bind(4, planned_min).bind(5, flow ? 1 : 0).done()) return 0;
    p_.touch();
    return sqlite3_last_insert_rowid(p_.handle());
}

bool Focus::end_session(std::int64_t id, const std::string& end, int actual_min) {
    Stmt s(p_.handle(), "UPDATE sessions SET end_ = ?, actual_min = ? WHERE id = ? AND end_ = ''");
    const bool ok = s.bind(1, end.empty() ? laya::now_local() : end).bind(2, std::max(0, actual_min)).bind(3, id).done();
    p_.touch();
    return ok;
}

bool Focus::extend_session(std::int64_t id, int more_min) {
    Stmt s(p_.handle(), "UPDATE sessions SET planned_min = planned_min + ? WHERE id = ? AND end_ = ''");
    const bool ok = s.bind(1, more_min).bind(2, id).done();
    p_.touch();
    return ok;
}

bool Focus::delete_session(std::int64_t id) {
    Stmt s(p_.handle(), "DELETE FROM sessions WHERE id = ?");
    const bool ok = s.bind(1, id).done();
    p_.touch();
    return ok;
}

std::optional<Session> Focus::running() {
    Stmt s(p_.handle(), (std::string("SELECT ") + kSessionCols + " FROM sessions WHERE end_ = '' ORDER BY id DESC LIMIT 1").c_str());
    if (!s.row()) return std::nullopt;
    return read_session(s);
}

std::vector<Session> Focus::sessions(const std::string& from_date, const std::string& to_date) {
    std::vector<Session> out;
    Stmt s(p_.handle(), (std::string("SELECT ") + kSessionCols +
                         " FROM sessions WHERE substr(start, 1, 10) >= ? AND substr(start, 1, 10) <= ? ORDER BY start").c_str());
    s.bind(1, from_date).bind(2, to_date);
    while (s.row()) out.push_back(read_session(s));
    return out;
}

int Focus::minutes_spent(std::int64_t task_id) {
    Stmt s(p_.handle(), "SELECT COALESCE(SUM(actual_min), 0) FROM sessions WHERE task_id = ? AND kind = 'focus'");
    s.bind(1, task_id);
    return s.row() ? static_cast<int>(s.i64(0)) : 0;
}

EstimateHint Focus::estimate_hint() {
    // Finished tasks that had an estimate and at least some tracked focus time.
    std::vector<double> r;
    Stmt s(p_.handle(), "SELECT p.estimate_min, SUM(x.actual_min) FROM task_plan p JOIN tasks t ON t.id = p.task_id "
                        "JOIN sessions x ON x.task_id = p.task_id AND x.kind = 'focus' "
                        "WHERE t.status = 'done' AND p.estimate_min > 0 GROUP BY p.task_id HAVING SUM(x.actual_min) > 0");
    while (s.row()) r.push_back(static_cast<double>(s.i64(1)) / static_cast<double>(s.i64(0)));
    EstimateHint h;
    h.samples = static_cast<int>(r.size());
    if (!r.empty()) {
        std::sort(r.begin(), r.end());
        h.ratio = r.size() % 2 ? r[r.size() / 2] : (r[r.size() / 2 - 1] + r[r.size() / 2]) / 2;
    }
    return h;
}

std::optional<std::int64_t> Focus::now_task(const std::string& date) {
    if (auto r = running(); r && r->kind == "focus" && r->task_id) {
        if (auto t = p_.task(r->task_id); t && t->status != "done") return r->task_id;
    }
    for (auto id : top3(date))
        if (auto t = p_.task(id); t && t->status != "done") return id;
    return std::nullopt;
}

// ---------------------------------------------------------------- parking lot

std::int64_t Focus::park(const std::string& text) {
    if (text.empty()) return 0;
    Stmt s(p_.handle(), "INSERT INTO parking(created, text) VALUES(?,?)");
    if (!s.bind(1, laya::now_local()).bind(2, text).done()) return 0;
    p_.touch();
    return sqlite3_last_insert_rowid(p_.handle());
}

std::vector<Parked> Focus::parked(bool open_only) {
    std::vector<Parked> out;
    Stmt s(p_.handle(), open_only ? "SELECT id, created, text, status FROM parking WHERE status = 'open' ORDER BY id DESC"
                                  : "SELECT id, created, text, status FROM parking ORDER BY id DESC");
    while (s.row()) out.push_back({s.i64(0), s.text(1), s.text(2), s.text(3)});
    return out;
}

bool Focus::set_parked(std::int64_t id, const std::string& status) {
    Stmt s(p_.handle(), "UPDATE parking SET status = ? WHERE id = ?");
    const bool ok = s.bind(1, status).bind(2, id).done();
    p_.touch();
    return ok;
}

// ---------------------------------------------------------------- streak

Streak Focus::streak(const std::string& today_s) {
    Streak out;
    const auto today = day_of(today_s);
    if (!today) return out;
    // Active days: a task finished, or 5+ minutes of focus.
    std::set<sys_days> active;
    {
        Stmt s(p_.handle(), "SELECT DISTINCT substr(done_at, 1, 10) FROM tasks WHERE status = 'done' AND done_at <> ''");
        while (s.row())
            if (auto d = day_of(s.text(0))) active.insert(sys_days{*d});
    }
    {
        Stmt s(p_.handle(), "SELECT substr(start, 1, 10), SUM(actual_min) FROM sessions WHERE kind = 'focus' GROUP BY 1 HAVING SUM(actual_min) >= 5");
        while (s.row())
            if (auto d = day_of(s.text(0))) active.insert(sys_days{*d});
    }
    const sys_days t{*today};
    out.today = active.count(t) > 0;
    for (int i = 0; i < 7; ++i) out.this_week += active.count(t - days{i}) ? 1 : 0;
    if (active.empty()) return out;

    // Runs: active days where gaps of up to 2 missed days are pauses, 3+ start a new run.
    constexpr int kGrace = 2;
    int run = 0;
    sys_days prev{};
    bool first = true;
    for (const sys_days d : active) {
        if (d > t) break;
        if (!first && (d - prev).count() - 1 > kGrace) run = 0;
        ++run;
        out.best = std::max(out.best, run);
        prev = d;
        first = false;
    }
    // The run is still alive if the last active day is within the grace window (today not over yet).
    const long long since = (t - prev).count();
    if (since - 1 <= kGrace || since == 0) {
        out.current = run;
        out.paused = since >= 2;  // yesterday (or more) missed, but not 3 days yet
    }
    return out;
}

bool Focus::once(const std::string& key) {
    Stmt s(p_.handle(), "INSERT OR IGNORE INTO once_log(key, at) VALUES(?,?)");
    s.bind(1, key).bind(2, laya::now_local()).done();
    return sqlite3_changes(p_.handle()) > 0;
}

std::string Focus::setting(const std::string& key, const std::string& fallback) {
    Stmt s(p_.handle(), "SELECT value FROM settings WHERE key = ?");
    s.bind(1, key);
    return s.row() ? s.text(0) : fallback;
}

bool Focus::set_setting(const std::string& key, const std::string& value) {
    Stmt s(p_.handle(), "INSERT INTO settings(key, value) VALUES(?,?) ON CONFLICT(key) DO UPDATE SET value = excluded.value");
    const bool ok = s.bind(1, key).bind(2, value).done();
    p_.touch();
    return ok;
}

}  // namespace th::focus
