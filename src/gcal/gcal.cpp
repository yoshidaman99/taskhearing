#include "gcal/gcal.h"

#include <cctype>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <set>
#include <vector>

#include "laya/sqlite.h"
#include "tasks/dates.h"
#include "tasks/json.h"

namespace th::gcal {

using laya::Stmt;
using tasks::Event;
using tasks::Json;
using namespace std::chrono;

namespace {

const char* kSchema = R"(
CREATE TABLE IF NOT EXISTS gcal_kv(key TEXT PRIMARY KEY, value TEXT);
CREATE TABLE IF NOT EXISTS gcal_map(event_id INTEGER PRIMARY KEY, gid TEXT UNIQUE, hash TEXT);
)";

const char* kApi = "https://www.googleapis.com/calendar/v3";
const char* kTokenUrl = "https://oauth2.googleapis.com/token";
const char* kScope = "https://www.googleapis.com/auth/calendar.events";

std::string json_escape(const std::string& s) {
    std::string o = "\"";
    for (const char ch : s) {
        const auto c = static_cast<unsigned char>(ch);
        if (c == '"') o += "\\\"";
        else if (c == '\\') o += "\\\\";
        else if (c == '\n') o += "\\n";
        else if (c == '\r') o += "\\r";
        else if (c == '\t') o += "\\t";
        else if (c < 0x20) {
            char b[8];
            std::snprintf(b, sizeof(b), "\\u%04x", c);
            o += b;
        } else o += ch;
    }
    return o + "\"";
}

std::string form(const std::vector<std::pair<std::string, std::string>>& kv) {
    std::string o;
    for (const auto& [k, v] : kv) o += (o.empty() ? "" : "&") + k + "=" + url_encode(v);
    return o;
}

// "2026-11-27" + n days
std::string add_days(const std::string& date, int n) {
    const auto t = tasks::parse_local(date);
    if (!t) return date;
    return tasks::format_date(year_month_day{sys_days{t->date} + days{n}});
}

std::string today_plus(int n) {
    return tasks::format_date(year_month_day{sys_days{tasks::now_local_time().date} + days{n}});
}

// A Google event (JSON) as a local event. False if it can't be shown here.
bool to_local(const Json& g, Event& e, std::vector<int>& offsets) {
    const Json& st = g["start"];
    const Json& en = g["end"];
    e.title = g.text("summary");
    if (e.title.empty()) e.title = "(no title)";
    e.notes = g.text("description");
    e.rrule.clear();
    for (const Json& r : g["recurrence"].arr)
        if (r.str.rfind("RRULE:", 0) == 0) e.rrule = r.str.substr(6);
    if (!st.text("date").empty()) {
        e.start = st.text("date");
        const std::string last_day = add_days(en.text("date").empty() ? e.start : en.text("date"), -1);  // end is exclusive
        e.end = last_day > e.start ? last_day : "";
    } else if (!st.text("dateTime").empty()) {
        e.start = Sync::from_rfc3339(st.text("dateTime"));
        e.end = en.text("dateTime").empty() ? "" : Sync::from_rfc3339(en.text("dateTime"));
        if (e.start.empty()) return false;
    } else {
        return false;
    }
    offsets.clear();
    const Json& rem = g["reminders"];
    if (rem["useDefault"].b || rem.is_null()) {
        offsets = tasks::default_offsets(e.all_day());
    } else {
        for (const Json& o : rem["overrides"].arr)
            if (o.text("method") == "popup" || o.text("method").empty())
                offsets.push_back(static_cast<int>(o["minutes"].num) + (e.all_day() ? 9 * 60 : 0));
    }
    return true;
}

}  // namespace

std::string url_encode(const std::string& s) {
    std::string o;
    for (const char ch : s) {
        const auto c = static_cast<unsigned char>(ch);
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') o += ch;
        else {
            char b[4];
            std::snprintf(b, sizeof(b), "%%%02X", c);
            o += b;
        }
    }
    return o;
}

std::string SyncResult::summary() const {
    if (!ok) return "Google Calendar: " + error;
    const int in = pulled_added + pulled_updated + pulled_deleted, out = pushed_added + pushed_updated + pushed_deleted;
    if (!in && !out) return "Google Calendar: up to date";
    std::string s = "Google Calendar:";
    if (in) s += " " + std::to_string(in) + " change" + (in == 1 ? "" : "s") + " from Google";
    if (in && out) s += ",";
    if (out) s += " " + std::to_string(out) + " sent to Google";
    return s;
}

Sync::Sync(tasks::Planner& planner, Http http) : planner_(planner), http_(std::move(http)) {}

bool Sync::init(std::string& error) {
    if (sqlite3_exec(planner_.handle(), kSchema, nullptr, nullptr, nullptr) != SQLITE_OK) {
        error = sqlite3_errmsg(planner_.handle());
        return false;
    }
    return true;
}

std::string Sync::get(const std::string& key) {
    Stmt s(planner_.handle(), "SELECT value FROM gcal_kv WHERE key = ?");
    s.bind(1, key);
    return s.row() ? s.text(0) : std::string();
}

void Sync::set(const std::string& key, const std::string& value) {
    Stmt s(planner_.handle(), "INSERT INTO gcal_kv(key, value) VALUES(?, ?) ON CONFLICT(key) DO UPDATE SET value = excluded.value");
    s.bind(1, key).bind(2, value).done();
}

bool Sync::connected() { return !get("refresh_token").empty(); }

std::string Sync::fingerprint(const Event& e) {
    std::uint64_t h = 1469598103934665603ull;  // FNV-1a
    for (const std::string* f : {&e.title, &e.notes, &e.start, &e.end, &e.rrule}) {
        for (const char c : *f) h = (h ^ static_cast<unsigned char>(c)) * 1099511628211ull;
        h = (h ^ 0x1f) * 1099511628211ull;
    }
    char b[24];
    std::snprintf(b, sizeof(b), "%016llx", static_cast<unsigned long long>(h));
    return b;
}

std::string Sync::to_rfc3339_utc(const std::string& local) {
    const auto t = tasks::parse_local(local);
    if (!t || !t->has_time()) return {};
    std::tm tm{};
    tm.tm_year = static_cast<int>(t->date.year()) - 1900;
    tm.tm_mon = static_cast<int>(static_cast<unsigned>(t->date.month())) - 1;
    tm.tm_mday = static_cast<int>(static_cast<unsigned>(t->date.day()));
    tm.tm_hour = t->minute / 60;
    tm.tm_min = t->minute % 60;
    tm.tm_isdst = -1;
    const std::time_t tt = std::mktime(&tm);
    std::tm u{};
    gmtime_s(&u, &tt);
    char b[32];
    std::strftime(b, sizeof(b), "%Y-%m-%dT%H:%M:%SZ", &u);
    return b;
}

std::string Sync::from_rfc3339(const std::string& t) {
    int Y = 0, M = 0, D = 0, h = 0, m = 0, s = 0;
    if (sscanf_s(t.c_str(), "%d-%d-%dT%d:%d:%d", &Y, &M, &D, &h, &m, &s) < 5) return {};
    long offset = 0;  // seconds east of UTC
    const auto tpos = t.find('T');
    const auto zpos = t.find_first_of("Z+-", tpos == std::string::npos ? 0 : tpos);
    if (zpos != std::string::npos && t[zpos] != 'Z') {
        int oh = 0, om = 0;
        sscanf_s(t.c_str() + zpos + 1, "%d:%d", &oh, &om);
        offset = (oh * 3600L + om * 60L) * (t[zpos] == '-' ? -1 : 1);
    }
    std::tm tm{};
    tm.tm_year = Y - 1900;
    tm.tm_mon = M - 1;
    tm.tm_mday = D;
    tm.tm_hour = h;
    tm.tm_min = m;
    tm.tm_sec = s;
    const std::time_t utc = _mkgmtime(&tm) - offset;
    std::tm l{};
    localtime_s(&l, &utc);
    char b[24];
    std::strftime(b, sizeof(b), "%Y-%m-%d %H:%M", &l);
    return b;
}

std::string Sync::auth_url(const std::string& redirect, const std::string& challenge, const std::string& state) {
    return "https://accounts.google.com/o/oauth2/v2/auth?" +
           form({{"client_id", get("client_id")}, {"redirect_uri", redirect}, {"response_type", "code"}, {"scope", kScope},
                 {"code_challenge", challenge}, {"code_challenge_method", "S256"}, {"access_type", "offline"},
                 {"prompt", "consent"}, {"state", state}});
}

bool Sync::finish_auth(const std::string& code, const std::string& verifier, const std::string& redirect, std::string& error) {
    const auto r = http_("POST", kTokenUrl, "Content-Type: application/x-www-form-urlencoded\r\n",
                         form({{"client_id", get("client_id")}, {"client_secret", get("client_secret")}, {"code", code},
                               {"code_verifier", verifier}, {"redirect_uri", redirect}, {"grant_type", "authorization_code"}}));
    Json j;
    if (r.status != 200 || !tasks::parse_json(r.body, j) || j.text("refresh_token").empty()) {
        error = r.status == 0 ? "couldn't reach Google" : "Google refused the sign-in (" + std::to_string(r.status) + "): " +
                                                                (tasks::parse_json(r.body, j) ? j.text("error_description") + " " + j.text("error") : r.body);
        return false;
    }
    set("refresh_token", j.text("refresh_token"));
    token_ = j.text("access_token");
    set("sync_token", "");
    return true;
}

void Sync::disconnect() {
    const std::string rt = get("refresh_token");
    if (!rt.empty()) http_("POST", "https://oauth2.googleapis.com/revoke", "Content-Type: application/x-www-form-urlencoded\r\n", form({{"token", rt}}));
    for (const char* k : {"refresh_token", "sync_token", "account", "time_zone", "last_sync", "last_result"}) set(k, "");
    sqlite3_exec(planner_.handle(), "DELETE FROM gcal_map", nullptr, nullptr, nullptr);
    token_.clear();
}

bool Sync::access_token(std::string& error) {
    if (!token_.empty()) return true;
    const auto r = http_("POST", kTokenUrl, "Content-Type: application/x-www-form-urlencoded\r\n",
                         form({{"client_id", get("client_id")}, {"client_secret", get("client_secret")},
                               {"refresh_token", get("refresh_token")}, {"grant_type", "refresh_token"}}));
    Json j;
    if (r.status == 200 && tasks::parse_json(r.body, j) && !j.text("access_token").empty()) {
        token_ = j.text("access_token");
        return true;
    }
    if (r.status == 0) error = "couldn't reach Google (no internet?)";
    else if (r.body.find("invalid_grant") != std::string::npos) {
        set("refresh_token", "");
        error = "Google sign-in expired or was removed. Connect again in Settings.";
    } else error = "Google refused the token (" + std::to_string(r.status) + ")";
    return false;
}

HttpResponse Sync::api(const std::string& method, const std::string& path, const std::string& body) {
    std::string headers = "Authorization: Bearer " + token_ + "\r\n";
    if (!body.empty()) headers += "Content-Type: application/json; charset=utf-8\r\n";
    return http_(method, kApi + path, headers, body);
}

std::string Sync::event_json(const Event& e) {
    std::string o = "{\"summary\":" + json_escape(e.title) + ",\"description\":" + json_escape(e.notes);
    if (e.all_day()) {
        const std::string last_day = e.end.size() == 10 && e.end > e.start ? e.end : e.start;
        o += ",\"start\":{\"date\":\"" + e.start + "\",\"dateTime\":null},\"end\":{\"date\":\"" + add_days(last_day, 1) + "\",\"dateTime\":null}";
    } else {
        std::string end = e.end;
        if (end.size() != 16 || end <= e.start) {
            const auto s = tasks::parse_local(e.start);
            end = s ? tasks::format_local(tasks::add_minutes(*s, 30)) : e.start;
        }
        const std::string tz = get("time_zone");
        const std::string tzj = tz.empty() ? "" : ",\"timeZone\":" + json_escape(tz);
        o += ",\"start\":{\"dateTime\":\"" + to_rfc3339_utc(e.start) + "\",\"date\":null" + tzj + "}";
        o += ",\"end\":{\"dateTime\":\"" + to_rfc3339_utc(end) + "\",\"date\":null" + tzj + "}";
    }
    o += ",\"recurrence\":[";
    if (!e.rrule.empty()) o += json_escape("RRULE:" + e.rrule);
    o += "]}";
    return o;
}

bool Sync::pull(SyncResult& r) {
    sqlite3* db = planner_.handle();
    std::string sync_token = get("sync_token");
    const bool full = sync_token.empty();
    const std::string cutoff = today_plus(-30);
    std::string page, next_sync;
    for (int guard = 0; guard < 200; ++guard) {
        std::string path = "/calendars/primary/events?maxResults=250&singleEvents=false";
        if (!sync_token.empty()) path += "&syncToken=" + url_encode(sync_token);
        if (!page.empty()) path += "&pageToken=" + url_encode(page);
        const auto resp = api("GET", path);
        if (resp.status == 410 && !sync_token.empty()) {  // token too old: start over with a full sync
            set("sync_token", "");
            return pull(r);
        }
        Json j;
        if (resp.status != 200 || !tasks::parse_json(resp.body, j)) {
            r.error = resp.status == 0 ? "couldn't reach Google" : "Google said " + std::to_string(resp.status) + " when reading events";
            return false;
        }
        if (!j.text("timeZone").empty()) set("time_zone", j.text("timeZone"));
        if (!j.text("summary").empty()) set("account", j.text("summary"));
        for (const Json& g : j["items"].arr) {
            const std::string gid = g.text("id");
            if (gid.empty()) continue;
            if (!g.text("recurringEventId").empty()) {  // one changed instance of a series
                ++r.skipped;
                continue;
            }
            std::int64_t local_id = 0;
            std::string stored;
            {
                Stmt s(db, "SELECT event_id, hash FROM gcal_map WHERE gid = ?");
                s.bind(1, gid);
                if (s.row()) local_id = s.i64(0), stored = s.text(1);
            }
            const auto local = local_id ? planner_.event(local_id) : std::nullopt;
            if (g.text("status") == "cancelled") {
                if (local) {
                    planner_.delete_event(local_id);
                    ++r.pulled_deleted;
                }
                if (local_id) {
                    Stmt d(db, "DELETE FROM gcal_map WHERE event_id = ?");
                    d.bind(1, local_id).done();
                }
                continue;
            }
            Event e;
            std::vector<int> offsets;
            if (!to_local(g, e, offsets)) {
                ++r.skipped;
                continue;
            }
            if (local_id && !local) continue;  // deleted here since the last sync: push deletes it there
            if (local) {
                e.id = local->id;
                e.uid = local->uid;
                e.task_id = local->task_id;
                // A timed event with no end here goes to Google as 30 minutes: that is not a change.
                if (local->end.empty() && !e.all_day()) {
                    const auto s0 = tasks::parse_local(e.start);
                    if (s0 && e.end == tasks::format_local(tasks::add_minutes(*s0, 30))) e.end.clear();
                }
                const std::string lf = fingerprint(*local), gf = fingerprint(e);
                if (lf != gf) {
                    if (lf != stored) continue;  // you changed it here too: yours wins, push sends it
                    planner_.update_event(e);
                    ++r.pulled_updated;
                }
                Stmt u(db, "UPDATE gcal_map SET hash = ? WHERE event_id = ?");
                u.bind(1, gf).bind(2, local_id).done();
                continue;
            }
            // New to TaskHearing. The first sync leaves out what ended over 30 days ago.
            if (full && e.rrule.empty() && (e.end.empty() ? e.start : e.end).substr(0, 10) < cutoff) continue;
            std::int64_t id = 0;
            const std::string ical = g.text("iCalUID");
            if (!ical.empty()) {  // imported here before from an .ics export of this calendar
                Stmt s(db, "SELECT id FROM events WHERE uid = ? AND id NOT IN (SELECT event_id FROM gcal_map)");
                s.bind(1, ical);
                if (s.row()) id = s.i64(0);
            }
            if (id) {
                const auto have = planner_.event(id);
                e.id = id;
                e.uid = have->uid;
                e.task_id = have->task_id;
                if (fingerprint(*have) != fingerprint(e)) {
                    planner_.update_event(e);
                    ++r.pulled_updated;
                }
            } else {
                e.uid = ical;
                id = planner_.add_event(e, offsets);
                if (!id) {
                    ++r.skipped;
                    continue;
                }
                ++r.pulled_added;
            }
            Stmt m(db, "INSERT OR REPLACE INTO gcal_map(event_id, gid, hash) VALUES(?, ?, ?)");
            m.bind(1, id).bind(2, gid).bind(3, fingerprint(e)).done();
        }
        page = j.text("nextPageToken");
        if (!j.text("nextSyncToken").empty()) next_sync = j.text("nextSyncToken");
        if (page.empty()) break;
    }
    if (!next_sync.empty()) set("sync_token", next_sync);
    return true;
}

bool Sync::push(SyncResult& r) {
    sqlite3* db = planner_.handle();
    std::vector<std::int64_t> ids;
    {
        Stmt s(db, "SELECT id FROM events ORDER BY id");
        while (s.row()) ids.push_back(s.i64(0));
    }
    std::set<std::int64_t> live(ids.begin(), ids.end());
    auto insert = [&](const Event& e, const std::string& fp) {
        const auto resp = api("POST", "/calendars/primary/events", event_json(e));
        Json j;
        if (resp.status != 200 || !tasks::parse_json(resp.body, j) || j.text("id").empty()) {
            r.error = "Google said " + std::to_string(resp.status) + " when adding \"" + e.title + "\"";
            return false;
        }
        Stmt m(db, "INSERT OR REPLACE INTO gcal_map(event_id, gid, hash) VALUES(?, ?, ?)");
        m.bind(1, e.id).bind(2, j.text("id")).bind(3, fp).done();
        ++r.pushed_added;
        return true;
    };
    for (const std::int64_t id : ids) {
        const auto e = planner_.event(id);
        if (!e) continue;
        const std::string fp = fingerprint(*e);
        std::string gid, stored;
        {
            Stmt s(db, "SELECT gid, hash FROM gcal_map WHERE event_id = ?");
            s.bind(1, id);
            if (s.row()) gid = s.text(0), stored = s.text(1);
        }
        if (gid.empty()) {
            if (!insert(*e, fp)) return false;
            continue;
        }
        if (fp == stored) continue;
        const auto resp = api("PATCH", "/calendars/primary/events/" + url_encode(gid), event_json(*e));
        if (resp.status == 404 || resp.status == 410) {  // deleted on Google meanwhile: add it again
            if (!insert(*e, fp)) return false;
            continue;
        }
        if (resp.status != 200) {
            r.error = "Google said " + std::to_string(resp.status) + " when updating \"" + e->title + "\"";
            return false;
        }
        Stmt u(db, "UPDATE gcal_map SET hash = ? WHERE event_id = ?");
        u.bind(1, fp).bind(2, id).done();
        ++r.pushed_updated;
    }
    std::vector<std::pair<std::int64_t, std::string>> gone;
    {
        Stmt s(db, "SELECT event_id, gid FROM gcal_map");
        while (s.row())
            if (!live.count(s.i64(0))) gone.emplace_back(s.i64(0), s.text(1));
    }
    for (const auto& [id, gid] : gone) {
        const auto resp = api("DELETE", "/calendars/primary/events/" + url_encode(gid));
        if (resp.status != 200 && resp.status != 204 && resp.status != 404 && resp.status != 410) {
            r.error = "Google said " + std::to_string(resp.status) + " when deleting an event";
            return false;
        }
        Stmt d(db, "DELETE FROM gcal_map WHERE event_id = ?");
        d.bind(1, id).done();
        ++r.pushed_deleted;
    }
    return true;
}

SyncResult Sync::run() {
    SyncResult r;
    if (!connected()) {
        r.error = "not connected";
    } else if (access_token(r.error) && pull(r) && push(r)) {
        r.ok = true;
    }
    set("last_sync", tasks::format_local(tasks::now_local_time()));
    set("last_result", r.summary());
    return r;
}

}  // namespace th::gcal
