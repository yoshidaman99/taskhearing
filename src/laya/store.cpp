#include "laya/store.h"

#include "laya/files.h"

#include <windows.h>
#include <sqlite3.h>

#include <algorithm>

#include "laya/db.h"

#include "laya/sqlite.h"
#include "laya/text.h"

#include <cstdio>
#include <ctime>

namespace th::laya {

namespace {

const char* kSchema = R"(
CREATE TABLE IF NOT EXISTS lines(
  id INTEGER PRIMARY KEY, at TEXT NOT NULL, source TEXT, session TEXT, start_s REAL,
  raw TEXT NOT NULL, clean TEXT DEFAULT '', was_correct INTEGER DEFAULT 0,
  status TEXT DEFAULT 'auto', fixed TEXT DEFAULT '', note TEXT DEFAULT '', adapter TEXT DEFAULT '');
CREATE INDEX IF NOT EXISTS lines_status ON lines(status);
CREATE INDEX IF NOT EXISTS lines_session ON lines(session);
CREATE TABLE IF NOT EXISTS meetings(
  session TEXT PRIMARY KEY, title TEXT DEFAULT '', summary TEXT DEFAULT '', points TEXT DEFAULT '',
  notes TEXT DEFAULT '', updated TEXT DEFAULT '', people TEXT DEFAULT '');
CREATE TABLE IF NOT EXISTS summary_lessons(
  id INTEGER PRIMARY KEY, session TEXT, before TEXT NOT NULL, after TEXT NOT NULL, created TEXT);
CREATE TABLE IF NOT EXISTS rules(
  id INTEGER PRIMARY KEY, kind TEXT NOT NULL, wrong TEXT NOT NULL, right TEXT NOT NULL,
  mode TEXT NOT NULL, sends INTEGER DEFAULT 1, hits INTEGER DEFAULT 0, from_line INTEGER DEFAULT 0,
  created TEXT, UNIQUE(kind, wrong, right));
CREATE TABLE IF NOT EXISTS vocab(word TEXT PRIMARY KEY COLLATE NOCASE, origin TEXT, added TEXT);
CREATE TABLE IF NOT EXISTS noise(
  phrase TEXT PRIMARY KEY, example TEXT, note TEXT DEFAULT '', from_line INTEGER DEFAULT 0,
  hits INTEGER DEFAULT 0, added TEXT);
CREATE TABLE IF NOT EXISTS meta(key TEXT PRIMARY KEY, value TEXT);
INSERT OR IGNORE INTO meta VALUES('schema', '1');
INSERT OR IGNORE INTO meta VALUES('rev', '0');
)";

const char* kLineCols = "id, at, source, session, start_s, raw, clean, was_correct, status, fixed, note, adapter, person_id, voice_tag";

Line read_line(const Stmt& s) {
    Line l;
    l.id = s.i64(0);
    l.at = s.text(1);
    l.source = s.text(2);
    l.session = s.text(3);
    l.start_s = s.dbl(4);
    l.raw = s.text(5);
    l.clean = s.text(6);
    l.was_correct = s.i64(7) != 0;
    l.status = s.text(8);
    l.fixed = s.text(9);
    l.note = s.text(10);
    l.adapter = s.text(11);
    l.person_id = s.i64(12);
    l.voice_tag = s.text(13);
    return l;
}

Rule read_rule(const Stmt& s) {
    Rule r;
    r.id = s.i64(0);
    r.kind = s.text(1);
    r.wrong = s.text(2);
    r.right = s.text(3);
    r.mode = s.text(4);
    r.sends = static_cast<int>(s.i64(5));
    r.hits = static_cast<int>(s.i64(6));
    r.from_line = s.i64(7);
    return r;
}

std::string json_str(const std::string& v) {
    std::string o = "\"";
    for (unsigned char c : v) {
        if (c == '"' || c == '\\') {
            o += '\\';
            o += static_cast<char>(c);
        } else if (c < 0x20) {
            char b[8];
            std::snprintf(b, sizeof(b), "\\u%04x", c);
            o += b;
        } else {
            o += static_cast<char>(c);
        }
    }
    return o + "\"";
}

}  // namespace

std::string now_local() {
    std::time_t t = std::time(nullptr);
    std::tm tm{};
    localtime_s(&tm, &t);
    char b[32];
    std::strftime(b, sizeof(b), "%Y-%m-%d %H:%M:%S", &tm);
    return b;
}

Store::~Store() {
    if (db_) sqlite3_close(db_);
}

bool Store::exec(const char* sql) { return sqlite3_exec(db_, sql, nullptr, nullptr, nullptr) == SQLITE_OK; }

std::string Store::last_error() const { return db_ ? sqlite3_errmsg(db_) : "database not open"; }

bool Store::open(const std::filesystem::path& file, std::string& error) {
    db_ = open_database(file, error);
    if (!db_) return false;
    sqlite3_busy_timeout(db_, 5000);
    exec("PRAGMA journal_mode=WAL; PRAGMA synchronous=NORMAL; PRAGMA foreign_keys=ON;");
    if (!exec(kSchema)) {
        error = "couldn't create tables: " + last_error();
        return false;
    }
    exec("ALTER TABLE meetings ADD COLUMN people TEXT DEFAULT ''");   // early test builds; fails harmlessly once there
    // 0.9.6: people and voices.
    exec("CREATE TABLE IF NOT EXISTS people(id INTEGER PRIMARY KEY, name TEXT UNIQUE NOT NULL COLLATE NOCASE, "
         "voice BLOB, samples INTEGER DEFAULT 0, created TEXT)");
    exec("ALTER TABLE lines ADD COLUMN person_id INTEGER DEFAULT 0");
    exec("ALTER TABLE lines ADD COLUMN voice_tag TEXT DEFAULT ''");
    exec("ALTER TABLE lines ADD COLUMN voice BLOB");
    // 0.9.6: meetings are ones you start. Every meeting saved before (notes, a summary, a title)
    // stays a meeting; plain listening runs move to Live only.
    if (exec("ALTER TABLE meetings ADD COLUMN kind TEXT DEFAULT ''")) {
        exec("ALTER TABLE meetings ADD COLUMN started_at TEXT DEFAULT ''");
        exec("ALTER TABLE meetings ADD COLUMN ended_at TEXT DEFAULT ''");
        exec("UPDATE meetings SET kind = 'meeting', started_at = "
             "COALESCE((SELECT MIN(at) FROM lines WHERE lines.session = meetings.session), session), "
             "ended_at = COALESCE((SELECT MAX(at) FROM lines WHERE lines.session = meetings.session), session)");
    }
    return true;
}

void Store::bump_revision() { exec("UPDATE meta SET value = CAST(value AS INTEGER) + 1 WHERE key = 'rev'"); }

std::int64_t Store::revision() {
    Stmt s(db_, "SELECT CAST(value AS INTEGER) FROM meta WHERE key = 'rev'");
    return s.row() ? s.i64(0) : 0;
}

std::int64_t Store::add_line(const Line& l) {
    Stmt s(db_,
           "INSERT INTO lines(at, source, session, start_s, raw, clean, was_correct, status, fixed, note, adapter) "
           "VALUES(?,?,?,?,?,?,?,?,?,?,?)");
    s.bind(1, l.at.empty() ? now_local() : l.at).bind(2, l.source).bind(3, l.session).bind(4, l.start_s);
    s.bind(5, l.raw).bind(6, l.clean).bind(7, l.was_correct ? 1 : 0).bind(8, l.status).bind(9, l.fixed);
    s.bind(10, l.note).bind(11, l.adapter);
    if (!s.done()) return 0;
    if (l.status == "fixed") bump_revision();
    return sqlite3_last_insert_rowid(db_);
}

bool Store::set_clean(std::int64_t id, const std::string& clean, bool was_correct, const std::string& adapter) {
    Stmt s(db_, "UPDATE lines SET clean = ?, was_correct = ?, adapter = ? WHERE id = ?");
    return s.bind(1, clean).bind(2, was_correct ? 1 : 0).bind(3, adapter).bind(4, id).done();
}

bool Store::set_ok(std::int64_t id) {
    Stmt s(db_, "UPDATE lines SET status = 'ok' WHERE id = ? AND status <> 'fixed'");
    return s.bind(1, id).done() && sqlite3_changes(db_) == 1;
}

bool Store::set_fixed(std::int64_t id, const std::string& fixed, const std::string& note) {
    Stmt s(db_, "UPDATE lines SET status = 'fixed', fixed = ?, note = ? WHERE id = ?");
    if (!s.bind(1, fixed).bind(2, note).bind(3, id).done() || sqlite3_changes(db_) != 1) return false;
    bump_revision();
    return true;
}

std::optional<Line> Store::line(std::int64_t id) {
    Stmt s(db_, (std::string("SELECT ") + kLineCols + " FROM lines WHERE id = ?").c_str());
    s.bind(1, id);
    if (!s.row()) return std::nullopt;
    return read_line(s);
}

bool Store::set_noise(std::int64_t id, const std::string& note) {
    const auto l = line(id);
    if (!l) return false;
    const std::string phrase = join(norm_words(l->raw));
    if (phrase.empty()) return false;
    {
        Stmt s(db_,
               "INSERT INTO noise(phrase, example, note, from_line, hits, added) VALUES(?,?,?,?,0,?) "
               "ON CONFLICT(phrase) DO UPDATE SET note = CASE WHEN excluded.note <> '' THEN excluded.note ELSE note END");
        if (!s.bind(1, phrase).bind(2, l->raw).bind(3, note).bind(4, id).bind(5, now_local()).done()) return false;
    }
    // Every line with exactly these words is noise, the ones already heard too.
    std::vector<std::int64_t> same;
    {
        Stmt q(db_, "SELECT id, raw FROM lines WHERE status <> 'noise'");
        while (q.row())
            if (join(norm_words(q.text(1))) == phrase) same.push_back(q.i64(0));
    }
    for (const auto other : same) {
        Stmt u(db_, "UPDATE lines SET status = 'noise', note = ? WHERE id = ?");
        u.bind(1, note).bind(2, other).done();
    }
    bump_revision();
    return true;
}

std::vector<NoisePhrase> Store::noise() {
    std::vector<NoisePhrase> out;
    Stmt s(db_, "SELECT phrase, example, note, hits, added FROM noise ORDER BY added");
    while (s.row()) out.push_back({s.text(0), s.text(1), s.text(2), static_cast<int>(s.i64(3)), s.text(4)});
    return out;
}

bool Store::remove_noise(const std::string& phrase) {
    Stmt s(db_, "DELETE FROM noise WHERE phrase = ?");
    if (!s.bind(1, phrase).done() || sqlite3_changes(db_) != 1) return false;
    bump_revision();
    return true;
}

bool Store::add_noise_hit(const std::string& phrase) {
    Stmt s(db_, "UPDATE noise SET hits = hits + 1 WHERE phrase = ?");  // usage count only: no revision bump
    return s.bind(1, phrase).done();
}

std::vector<Line> Store::recent(int n) {
    std::vector<Line> out;
    Stmt s(db_, (std::string("SELECT ") + kLineCols + " FROM lines WHERE status <> 'noise' ORDER BY id DESC LIMIT ?").c_str());
    s.bind(1, n);
    while (s.row()) out.push_back(read_line(s));
    return {out.rbegin(), out.rend()};
}

std::vector<Line> Store::corrections() {
    std::vector<Line> out;
    Stmt s(db_, (std::string("SELECT ") + kLineCols + " FROM lines WHERE status = 'fixed' ORDER BY id").c_str());
    while (s.row()) out.push_back(read_line(s));
    return out;
}

std::vector<Rule> Store::rules() {
    std::vector<Rule> out;
    Stmt s(db_, "SELECT id, kind, wrong, right, mode, sends, hits, from_line FROM rules ORDER BY id");
    while (s.row()) out.push_back(read_rule(s));
    return out;
}

Rule Store::add_rule(const Rule& r) {
    {
        Stmt s(db_,
               "INSERT INTO rules(kind, wrong, right, mode, sends, hits, from_line, created) VALUES(?,?,?,?,1,0,?,?) "
               "ON CONFLICT(kind, wrong, right) DO UPDATE SET sends = sends + 1");
        s.bind(1, r.kind).bind(2, r.wrong).bind(3, r.right).bind(4, r.mode).bind(5, r.from_line).bind(6, now_local());
        s.done();
    }
    bump_revision();
    Stmt q(db_, "SELECT id, kind, wrong, right, mode, sends, hits, from_line FROM rules WHERE kind = ? AND wrong = ? AND right = ?");
    q.bind(1, r.kind).bind(2, r.wrong).bind(3, r.right);
    return q.row() ? read_rule(q) : r;
}

bool Store::set_rule_mode(std::int64_t id, const std::string& mode) {
    Stmt s(db_, "UPDATE rules SET mode = ? WHERE id = ?");
    if (!s.bind(1, mode).bind(2, id).done() || sqlite3_changes(db_) != 1) return false;
    bump_revision();
    return true;
}

bool Store::add_rule_hits(std::int64_t id, int n) {
    Stmt s(db_, "UPDATE rules SET hits = hits + ? WHERE id = ?");  // usage count only: no revision bump
    return s.bind(1, n).bind(2, id).done();
}

std::vector<VocabWord> Store::vocab() {
    std::vector<VocabWord> out;
    Stmt s(db_, "SELECT word, origin FROM vocab ORDER BY origin = 'fix', added");  // yours first
    while (s.row()) out.push_back({s.text(0), s.text(1)});
    return out;
}

bool Store::add_vocab(const std::string& word, const std::string& origin) {
    Stmt s(db_, "INSERT OR IGNORE INTO vocab(word, origin, added) VALUES(?,?,?)");
    if (!s.bind(1, word).bind(2, origin).bind(3, now_local()).done() || sqlite3_changes(db_) != 1) return false;
    bump_revision();
    return true;
}

bool Store::remove_vocab(const std::string& word) {
    Stmt s(db_, "DELETE FROM vocab WHERE word = ?");
    if (!s.bind(1, word).done() || sqlite3_changes(db_) != 1) return false;
    bump_revision();
    return true;
}

int Store::export_training(const std::filesystem::path& file) {
    std::FILE* f = nullptr;
    if (_wfopen_s(&f, file.c_str(), L"wb") != 0 || !f) return -1;
    int n = 0;
    Stmt s(db_, (std::string("SELECT ") + kLineCols + " FROM lines WHERE (clean <> '' OR status = 'fixed') AND status <> 'noise' ORDER BY id").c_str());
    while (s.row()) {
        const Line l = read_line(s);
        const bool fixed = l.status == "fixed";
        const std::string target = fixed ? l.fixed : l.clean;
        std::fprintf(f, "{\"id\":%lld,\"raw\":%s,\"target\":%s,\"note\":%s,\"status\":%s,\"weight\":%d}\n",
                     static_cast<long long>(l.id), json_str(l.raw).c_str(), json_str(target).c_str(),
                     json_str(l.note).c_str(), json_str(l.status).c_str(), fixed ? 10 : 1);
        ++n;
    }
    std::fclose(f);
    return n;
}

// ---------------------------------------------------------------- people and voices

std::vector<Person> Store::people() {
    std::vector<Person> out;
    Stmt s(db_, "SELECT p.id, p.name, p.voice, p.samples, (SELECT COUNT(*) FROM lines l WHERE l.person_id = p.id) "
                "FROM people p ORDER BY p.name COLLATE NOCASE");
    while (s.row()) {
        Person p;
        p.id = s.i64(0);
        p.name = s.text(1);
        p.voice = s.floats(2);
        p.samples = static_cast<int>(s.i64(3));
        p.lines = static_cast<int>(s.i64(4));
        out.push_back(std::move(p));
    }
    return out;
}

std::int64_t Store::person_id(const std::string& name, bool create) {
    if (name.empty()) return 0;
    {
        Stmt s(db_, "SELECT id FROM people WHERE name = ?");
        s.bind(1, name);
        if (s.row()) return s.i64(0);
    }
    if (!create) return 0;
    Stmt s(db_, "INSERT INTO people(name, samples, created) VALUES(?, 0, ?)");
    if (!s.bind(1, name).bind(2, now_local()).done()) return 0;
    return sqlite3_last_insert_rowid(db_);
}

bool Store::rename_person(std::int64_t id, const std::string& name) {
    if (name.empty()) return false;
    Stmt s(db_, "UPDATE people SET name = ? WHERE id = ?");
    return s.bind(1, name).bind(2, id).done() && sqlite3_changes(db_) > 0;
}

bool Store::delete_person(std::int64_t id) {
    Stmt a(db_, "UPDATE lines SET person_id = 0 WHERE person_id = ?");
    Stmt b(db_, "DELETE FROM people WHERE id = ?");
    return a.bind(1, id).done() && b.bind(1, id).done();
}

bool Store::forget_voice(std::int64_t id) {
    Stmt s(db_, "UPDATE people SET voice = NULL, samples = 0 WHERE id = ?");
    return s.bind(1, id).done();
}

bool Store::add_voice(std::int64_t id, const std::vector<float>& e) {
    if (e.empty()) return false;
    std::vector<float> sum;
    int n = 0;
    {
        Stmt s(db_, "SELECT voice, samples FROM people WHERE id = ?");
        s.bind(1, id);
        if (!s.row()) return false;
        sum = s.floats(0);
        n = static_cast<int>(s.i64(1));
    }
    if (sum.size() != e.size()) {
        sum.assign(e.size(), 0.0f);
        n = 0;
    }
    for (std::size_t i = 0; i < e.size(); ++i) sum[i] += e[i];
    Stmt s(db_, "UPDATE people SET voice = ?, samples = ? WHERE id = ?");
    return s.bind(1, sum).bind(2, n + 1).bind(3, id).done();
}

bool Store::set_line_voice(std::int64_t line_id, const std::vector<float>& e, const std::string& tag, std::int64_t person) {
    Stmt s(db_, "UPDATE lines SET voice = ?, voice_tag = ?, person_id = ? WHERE id = ?");
    return s.bind(1, e).bind(2, tag).bind(3, person).bind(4, line_id).done();
}

std::vector<float> Store::line_voice(std::int64_t line_id) {
    Stmt s(db_, "SELECT voice FROM lines WHERE id = ?");
    s.bind(1, line_id);
    return s.row() ? s.floats(0) : std::vector<float>();
}

bool Store::set_line_person(std::int64_t line_id, std::int64_t person) {
    Stmt s(db_, "UPDATE lines SET person_id = ? WHERE id = ?");
    return s.bind(1, person).bind(2, line_id).done();
}

std::vector<std::int64_t> Store::run_lines(const std::string& session, const std::string& tag) {
    std::vector<std::int64_t> out;
    if (session.empty()) return out;
    Stmt s(db_, tag.empty() ? "SELECT id FROM lines WHERE session = ? AND source = 'them' AND status <> 'noise'"
                            : "SELECT id FROM lines WHERE session = ? AND source = 'them' AND status <> 'noise' AND voice_tag = ?");
    s.bind(1, session);
    if (!tag.empty()) s.bind(2, tag);
    while (s.row()) out.push_back(s.i64(0));
    return out;
}

std::vector<Found> Store::search_lines(const std::string& words, std::int64_t person, int limit) {
    std::vector<Found> out;
    std::string sql = std::string("SELECT ") + kLineCols +
                      ", COALESCE((SELECT name FROM people p WHERE p.id = lines.person_id), '') FROM lines "
                      "WHERE status <> 'noise' AND source IN ('me', 'them')";
    if (!words.empty())
        sql += " AND (CASE WHEN status = 'fixed' THEN fixed WHEN clean <> '' THEN clean ELSE raw END) LIKE ? ESCAPE '\\'";
    if (person == 0) sql += " AND source = 'me'";
    else if (person > 0) sql += " AND person_id = ?";
    sql += " ORDER BY at DESC, id DESC LIMIT ?";
    Stmt s(db_, sql.c_str());
    int i = 1;
    if (!words.empty()) {
        std::string like = "%";
        for (char c : words) {
            if (c == '%' || c == '_' || c == '\\') like += '\\';
            like += c;
        }
        s.bind(i++, like + "%");
    }
    if (person > 0) s.bind(i++, person);
    s.bind(i, limit);
    while (s.row()) out.push_back(Found{read_line(s), s.text(14)});
    return out;
}

Store::DayHeard Store::day_heard(const std::string& date) {
    DayHeard d;
    Stmt s(db_, "SELECT COUNT(*), MAX(start_s) - MIN(start_s) FROM lines WHERE substr(at, 1, 10) = ? AND status <> 'noise' "
                "AND source IN ('me', 'them') GROUP BY session");
    s.bind(1, date);
    while (s.row()) {
        d.lines += static_cast<int>(s.i64(0));
        d.seconds += s.dbl(1);
    }
    return d;
}

std::vector<Line> Store::lines_around(std::int64_t line_id, int before, int after) {
    std::vector<Line> out;
    const auto mid = line(line_id);
    if (!mid) return out;
    {
        Stmt s(db_, (std::string("SELECT ") + kLineCols +
                     " FROM lines WHERE session = ? AND status <> 'noise' AND id < ? ORDER BY id DESC LIMIT ?").c_str());
        s.bind(1, mid->session).bind(2, line_id).bind(3, before);
        while (s.row()) out.push_back(read_line(s));
    }
    std::reverse(out.begin(), out.end());
    out.push_back(*mid);
    Stmt s(db_, (std::string("SELECT ") + kLineCols +
                 " FROM lines WHERE session = ? AND status <> 'noise' AND id > ? ORDER BY id LIMIT ?").c_str());
    s.bind(1, mid->session).bind(2, line_id).bind(3, after);
    while (s.row()) out.push_back(read_line(s));
    return out;
}

// ---------------------------------------------------------------- meetings

namespace {
#define TH_MSTART "COALESCE(NULLIF(m.started_at, ''), MIN(l.at), m.session)"
const char* kMeetingSelect =
    "SELECT m.session, " TH_MSTART ", COALESCE(m.ended_at, ''), COUNT(l.id), "
    "COALESCE(SUM(l.source = 'me'), 0), COALESCE(SUM(l.source = 'them'), 0), "
    "CASE WHEN COALESCE(m.ended_at, '') <> '' THEN MAX(0, (julianday(m.ended_at) - julianday(" TH_MSTART ")) * 86400) "
    "ELSE COALESCE(MAX(l.start_s), 0) END, "
    "COALESCE(m.title, ''), COALESCE(m.summary, ''), COALESCE(m.points, ''), "
    "COALESCE(m.notes, ''), COALESCE(m.updated, ''), COALESCE(m.people, '') "
    "FROM meetings m LEFT JOIN lines l ON l.session = m.session AND l.status <> 'noise' "
    "WHERE m.kind = 'meeting' ";
#undef TH_MSTART

Meeting read_meeting(const Stmt& s) {
    Meeting m;
    m.session = s.text(0);
    m.started = s.text(1);
    m.ended = s.text(2);
    m.lines = static_cast<int>(s.i64(3));
    m.me = static_cast<int>(s.i64(4));
    m.them = static_cast<int>(s.i64(5));
    m.seconds = s.dbl(6);
    m.title = s.text(7);
    m.summary = s.text(8);
    m.points = s.text(9);
    m.notes = s.text(10);
    m.updated = s.text(11);
    m.people = s.text(12);
    m.running = m.ended.empty();
    return m;
}
}  // namespace

std::vector<Meeting> Store::meetings(int limit) {
    std::vector<Meeting> out;
    Stmt s(db_, (std::string(kMeetingSelect) + "GROUP BY m.session ORDER BY m.session DESC LIMIT ?").c_str());
    s.bind(1, limit);
    while (s.row()) out.push_back(read_meeting(s));
    return out;
}

std::optional<Meeting> Store::meeting(const std::string& session) {
    Stmt s(db_, (std::string(kMeetingSelect) + "AND m.session = ? GROUP BY m.session").c_str());
    s.bind(1, session);
    if (!s.row()) return std::nullopt;
    return read_meeting(s);
}

bool Store::start_meeting(const std::string& session, const std::string& title) {
    if (session.empty()) return false;
    Stmt s(db_, "INSERT INTO meetings(session, title, updated, kind, started_at, ended_at) VALUES(?,?,?,'meeting',?,'') "
                "ON CONFLICT(session) DO UPDATE SET kind = 'meeting', ended_at = ''");
    return s.bind(1, session).bind(2, title).bind(3, now_local()).bind(4, session).done();
}

bool Store::end_meeting(const std::string& session, const std::string& ended) {
    Stmt s(db_, "UPDATE meetings SET ended_at = ? WHERE session = ? AND kind = 'meeting'");
    return s.bind(1, ended).bind(2, session).done() && sqlite3_changes(db_) > 0;
}

std::optional<Meeting> Store::running_meeting() {
    Stmt s(db_, (std::string(kMeetingSelect) + "AND COALESCE(m.ended_at, '') = '' GROUP BY m.session ORDER BY m.session DESC LIMIT 1").c_str());
    if (!s.row()) return std::nullopt;
    return read_meeting(s);
}

bool Store::set_meeting_times(const std::string& session, const std::string& started, const std::string& ended) {
    Stmt s(db_, "UPDATE meetings SET started_at = ?, ended_at = ? WHERE session = ? AND kind = 'meeting'");
    return s.bind(1, started).bind(2, ended).bind(3, session).done();
}

std::vector<Line> Store::session_lines(const std::string& session) {
    std::vector<Line> out;
    Stmt s(db_, (std::string("SELECT ") + kLineCols +
                 " FROM lines WHERE session = ? AND status <> 'noise' ORDER BY start_s, id").c_str());
    s.bind(1, session);
    while (s.row()) out.push_back(read_line(s));
    return out;
}

bool Store::save_meeting(const Meeting& m) {
    Stmt s(db_,
           "INSERT INTO meetings(session, title, summary, points, notes, updated, people, kind, started_at) "
           "VALUES(?,?,?,?,?,?,?,'meeting',?) "
           "ON CONFLICT(session) DO UPDATE SET title = excluded.title, summary = excluded.summary, "
           "points = excluded.points, notes = excluded.notes, updated = excluded.updated, people = excluded.people");
    s.bind(1, m.session).bind(2, m.title).bind(3, m.summary).bind(4, m.points).bind(5, m.notes).bind(6, now_local());
    s.bind(7, m.people).bind(8, m.started.empty() ? m.session : m.started);
    return s.done();
}

bool Store::add_summary_lesson(const std::string& session, const std::string& before, const std::string& after) {
    Stmt s(db_, "INSERT INTO summary_lessons(session, before, after, created) VALUES(?,?,?,?)");
    return s.bind(1, session).bind(2, before).bind(3, after).bind(4, now_local()).done();
}

std::vector<std::pair<std::string, std::string>> Store::summary_lessons(int n) {
    std::vector<std::pair<std::string, std::string>> out;
    Stmt s(db_, "SELECT before, after FROM summary_lessons ORDER BY id DESC LIMIT ?");
    s.bind(1, n);
    while (s.row()) out.emplace_back(s.text(0), s.text(1));
    return out;
}

int Store::summary_lesson_count() {
    Stmt s(db_, "SELECT COUNT(*) FROM summary_lessons");
    return s.row() ? static_cast<int>(s.i64(0)) : 0;
}

bool Store::delete_meeting(const std::string& session) {
    if (session.empty()) return false;
    Stmt a(db_, "DELETE FROM meetings WHERE session = ?");
    Stmt b(db_, "DELETE FROM lines WHERE session = ? AND status NOT IN ('fixed', 'ok')");
    const bool ok = a.bind(1, session).done() && b.bind(1, session).done();
    // Lines you reviewed or corrected stay: they teach Laya. They just lose their meeting.
    Stmt c(db_, "UPDATE lines SET session = '' WHERE session = ?");
    return ok && c.bind(1, session).done();
}

}  // namespace th::laya
