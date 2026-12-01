// th_native_host.exe — the bridge between the Brave extension and TaskHearing (PLAN.md section 6).
//
// Brave starts this program itself and talks to it through stdin/stdout ("Native Messaging":
// each message is a 4-byte length + UTF-8 JSON). No network port is opened, not even on
// localhost. The helper reads and writes the same database as the desktop app; the app sees every
// change on its next refresh (it watches the database revision), so the two never talk directly.
//
//   th_native_host --install    register the helper for Brave (and Chrome) for this Windows user
//   th_native_host --uninstall  remove that registration
//   th_native_host --status     show what is registered
//   th_native_host --once [cmd] print one state message as plain JSON (for checks)
//
// Messages from the extension: {"cmd": "state" | "add_task" | "done" | "top3_add" | "start_focus"
//   | "extend_focus" | "stop_focus"
//   | "park" | "listen_tab" | "stop_listening" | "set_blocking", ...}
// Messages to the extension: {"type": "state", ...}, {"type": "alarm", ...}, {"type": "error", ...}

#include <fcntl.h>
#include <io.h>
#include <windows.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <ctime>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>

#include "focus/focus.h"
#include "laya/files.h"
#include "laya/sqlite.h"
#include "laya/store.h"
#include "tasks/dates.h"
#include "tasks/json.h"
#include "tasks/planner.h"

namespace fs = std::filesystem;
using namespace th::tasks;

namespace {

constexpr const char* kHostName = "com.taskhearing.bridge";
// The extension's ID is fixed by the "key" in extension/brave/manifest.json.
constexpr const char* kExtensionId = "pincfjknfphfadpelhffbfidkaofnkgc";

// ---------------------------------------------------------------- tiny JSON writer

std::string esc(const std::string& s) {
    std::string o = "\"";
    for (unsigned char c : s) {
        switch (c) {
            case '"': o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            default:
                if (c < 0x20) {
                    char b[8];
                    std::snprintf(b, sizeof b, "\\u%04x", c);
                    o += b;
                } else {
                    o += static_cast<char>(c);
                }
        }
    }
    return o + "\"";
}

struct Obj {
    std::string s = "{";
    Obj& add(const std::string& k, const std::string& raw) {
        if (s.size() > 1) s += ",";
        s += esc(k) + ":" + raw;
        return *this;
    }
    Obj& str(const std::string& k, const std::string& v) { return add(k, esc(v)); }
    Obj& num(const std::string& k, long long v) { return add(k, std::to_string(v)); }
    Obj& flag(const std::string& k, bool v) { return add(k, v ? "true" : "false"); }
    std::string done() const { return s + "}"; }
};

std::string arr(const std::vector<std::string>& items) {
    std::string o = "[";
    for (std::size_t i = 0; i < items.size(); ++i) o += (i ? "," : "") + items[i];
    return o + "]";
}

// "YYYY-MM-DD HH:MM[:SS]" local -> Unix ms.
long long epoch_ms(const std::string& local) {
    std::tm t{};
    std::istringstream in(local);
    in >> std::get_time(&t, "%Y-%m-%d %H:%M");
    if (in.fail()) return 0;
    if (local.size() >= 19) t.tm_sec = std::stoi(local.substr(17, 2));
    t.tm_isdst = -1;
    return static_cast<long long>(std::mktime(&t)) * 1000;
}

std::string hhmm(const LocalTime& t) {
    char b[8];
    std::snprintf(b, sizeof b, "%02d:%02d", t.minute / 60, t.minute % 60);
    return b;
}

std::string today_iso() { return format_date(now_local_time().date); }

bool app_running() {
    HANDLE h = OpenMutexW(SYNCHRONIZE, FALSE, L"Local\\TaskHearing.App.Single");
    if (!h) return false;
    CloseHandle(h);
    return true;
}

// ---------------------------------------------------------------- state

class Bridge {
public:
    bool open(std::string& err) {
        const fs::path db = th::laya::data_root() / "data" / "taskhearing.db";
        std::error_code ec;
        fs::create_directories(db.parent_path(), ec);  // first run: same tables the app makes
        if (!planner_.open(db, err)) return false;
        return focus_.init(err);
    }

    std::string state() {
        const LocalTime now = now_local_time();
        const std::string day = today_iso();
        Obj o;
        o.str("type", "state").flag("app", app_running()).num("rev", planner_.revision());

        // Now card + running block.
        Obj nowo;
        if (auto id = focus_.now_task(day))
            if (auto t = planner_.task(*id)) {
                nowo.num("id", t->id).str("title", t->title);
                for (const auto& st : focus_.steps(*id))
                    if (!st.done) {
                        nowo.str("step", st.title);
                        break;
                    }
                const auto plan = focus_.plan(*id);
                if (!plan.first_step.empty()) nowo.str("first_step", plan.first_step);
            }
        o.add("now", nowo.done());
        Obj fo;
        if (auto r = focus_.running()) {
            std::string title = r->kind == "break" ? "Break" : "Focus time";
            if (r->task_id)
                if (auto t = planner_.task(r->task_id)) title = t->title;
            const long long start = epoch_ms(r->start);
            fo.flag("running", true).str("kind", r->kind).num("task_id", r->task_id).str("title", title)
                .num("planned_min", r->planned_min).num("start_ms", start).num("end_ms", start + r->planned_min * 60000LL)
                .flag("flow", r->flow);
        } else {
            fo.flag("running", false);
        }
        o.add("focus", fo.done());

        // Top 3.
        std::vector<std::string> top;
        for (auto id : focus_.top3(day))
            if (auto t = planner_.task(id)) {
                const auto due = parse_local(t->due);
                top.push_back(Obj().num("id", id).str("title", t->title).flag("done", t->status == "done")
                                  .str("due", due ? friendly(*due, now) : "").done());
            }
        o.add("top3", arr(top));

        // Open tasks (for the "all tasks" list) and the badge count: due today or overdue.
        std::vector<std::string> open;
        int due_today = 0;
        for (const auto& t : planner_.tasks(false)) {
            const auto due = parse_local(t.due);
            const bool today = due && due->date <= now.date;
            if (today) ++due_today;
            if (open.size() < 30)
                open.push_back(Obj().num("id", t.id).str("title", t.title).str("due", due ? friendly(*due, now) : "")
                                   .flag("overdue", due && (due->has_time() ? format_local(*due) < format_local(now) : due->date < now.date))
                                   .flag("today", today).done());
        }
        o.add("tasks", arr(open)).num("due_today", due_today);

        // Today's calendar.
        std::vector<std::string> cal;
        for (const auto& oc : planner_.occurrences(now.date, now.date))
            cal.push_back(Obj().num("id", oc.event.id).str("title", oc.event.title)
                              .str("time", oc.start.has_time() ? hhmm(oc.start) + (oc.end.has_time() ? "-" + hhmm(oc.end) : "") : "All day")
                              .flag("past", oc.start.has_time() && format_local(oc.end.has_time() ? oc.end : oc.start) < format_local(now))
                              .flag("task", oc.event.task_id != 0).done());
        o.add("today", arr(cal));
        o.num("inbox", static_cast<long long>(planner_.suggestions().size()));

        // Site blocker settings (edited in the app's Settings).
        std::vector<std::string> sites;
        std::istringstream in(focus_.setting("block_sites"));
        for (std::string line; std::getline(in, line);) {
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
            while (!line.empty() && line.front() == ' ') line.erase(0, 1);
            if (!line.empty()) sites.push_back(esc(line));
        }
        o.add("block", Obj().flag("on", focus_.setting("block_on", "off") == "on").add("sites", arr(sites)).done());
        o.num("focus_min", std::stoi(focus_.setting("focus_min", "25")));
        o.flag("listening_request_pending", !focus_.setting("listen_request").empty());

        // Live: the app is listening, or a meeting is recording (the toolbar icon shows it).
        const bool app_on = app_running();
        o.flag("listening", app_on && focus_.setting("listening_now") == "1");
        const auto meeting = running_meeting();
        Obj mo;
        mo.flag("on", app_on && meeting.has_value());
        if (meeting) mo.str("title", meeting->first.empty() ? "Meeting" : meeting->first).str("started", meeting->second);
        o.add("meeting", mo.done());
        return o.done();
    }

    // The meeting being recorded: {title, started}, if there is one.
    std::optional<std::pair<std::string, std::string>> running_meeting() {
        th::laya::Stmt s(planner_.handle(),
                         "SELECT COALESCE(title, ''), COALESCE(started_at, session) FROM meetings "
                         "WHERE kind = 'meeting' AND COALESCE(ended_at, '') = '' ORDER BY session DESC LIMIT 1");
        if (!s.row()) return std::nullopt;
        return std::make_pair(s.text(0), s.text(1));
    }

    // Changes when listening starts or stops or a meeting starts, ends or is renamed.
    std::string live_key() {
        const auto m = running_meeting();
        return focus_.setting("listening_now") + "|" + (m ? m->first + "|" + m->second : std::string());
    }

    // New alarms the desktop app fired since this helper started (mirrored as Brave notifications).
    std::vector<std::string> new_alarms() {
        std::vector<std::string> out;
        th::laya::Stmt s(planner_.handle(),
                         "SELECT r.id, e.title, r.fired_at, e.id FROM reminders r JOIN events e ON e.id = r.event_id "
                         "WHERE r.fired_at <> '' AND r.fired_at >= ? ORDER BY r.fired_at");
        s.bind(1, started_);
        while (s.row()) {
            const std::string key = std::to_string(s.i64(0)) + "@" + s.text(2);
            if (!seen_.insert(key).second) continue;
            out.push_back(Obj().str("type", "alarm").num("reminder_id", s.i64(0)).num("event_id", s.i64(3))
                              .str("title", s.text(1)).str("at", s.text(2)).done());
        }
        return out;
    }

    std::int64_t revision() { return planner_.revision(); }
    std::int64_t focus_key() {  // changes when a block starts or ends
        auto r = focus_.running();
        return r ? r->id * 1000 + r->planned_min : 0;
    }

    std::string handle(const Json& m) {
        const std::string cmd = m.text("cmd");
        if (cmd == "state") return "";
        if (cmd == "add_task") {
            Task t;
            t.title = m.text("title");
            if (t.title.empty()) return err("A task needs a title");
            const std::string due = m.text("due");
            if (!due.empty()) {
                auto d = parse_local(due);
                if (!d) d = resolve_due(due, now_local_time());
                if (!d) return err("Couldn't read the date \"" + due + "\"");
                t.due = format_local(*d);
            }
            const auto id = planner_.add_task(t);
            if (!id) return err("Couldn't save the task");
            if (m["top3"].b) focus_.add_top3(today_iso(), id);
            return "";
        }
        if (cmd == "done") {
            planner_.set_done(static_cast<std::int64_t>(m["id"].num), !m["undo"].b);
            return "";
        }
        if (cmd == "top3_add") {
            if (!focus_.add_top3(today_iso(), static_cast<std::int64_t>(m["id"].num))) return err("That task is already on today's list");
            return "";
        }
        if (cmd == "start_focus") {
            const int minutes = m["minutes"].num > 0 ? static_cast<int>(m["minutes"].num) : std::stoi(focus_.setting("focus_min", "25"));
            focus_.start_session(static_cast<std::int64_t>(m["task_id"].num), m.text("kind") == "break" ? "break" : "focus",
                                 minutes, focus_.setting("flow", "off") == "on", th::laya::now_local());
            return "";
        }
        if (cmd == "extend_focus") {
            if (auto r = focus_.running()) focus_.extend_session(r->id, m["minutes"].num > 0 ? static_cast<int>(m["minutes"].num) : 5);
            return "";
        }
        if (cmd == "stop_focus") {
            if (auto r = focus_.running()) {
                const long long mins = (std::chrono::duration_cast<std::chrono::milliseconds>(
                                            std::chrono::system_clock::now().time_since_epoch()).count() - epoch_ms(r->start)) / 60000;
                focus_.end_session(r->id, th::laya::now_local(), static_cast<int>(std::max(0LL, mins)));
            }
            return "";
        }
        if (cmd == "park") {
            if (m.text("text").empty()) return err("Nothing to park");
            focus_.park(m.text("text"));
            return "";
        }
        if (cmd == "listen_tab") {  // the app starts listening to Brave's sound only
            if (!app_running()) return err("Open the TaskHearing app first");
            focus_.set_setting("listen_request", "start:brave.exe");
            return "";
        }
        if (cmd == "stop_listening") {
            focus_.set_setting("listen_request", "stop");
            return "";
        }
        if (cmd == "set_blocking") {
            focus_.set_setting("block_on", m["on"].b ? "on" : "off");
            return "";
        }
        return err("Unknown command: " + cmd);
    }

private:
    static std::string err(const std::string& e) { return Obj().str("type", "error").str("error", e).done(); }

    Planner planner_;
    th::focus::Focus focus_{planner_};
    std::string started_ = format_local(now_local_time());
    std::set<std::string> seen_;
};

// ---------------------------------------------------------------- native messaging framing

std::mutex out_mu;

void send(const std::string& json) {
    std::lock_guard lk(out_mu);
    const auto n = static_cast<std::uint32_t>(json.size());
    std::fwrite(&n, 4, 1, stdout);
    std::fwrite(json.data(), 1, json.size(), stdout);
    std::fflush(stdout);
}

bool receive(std::string& json) {
    std::uint32_t n = 0;
    if (std::fread(&n, 4, 1, stdin) != 1) return false;
    if (n > 1024 * 1024) return false;  // Brave sends at most 4 GB, the extension only small commands
    json.resize(n);
    return n == 0 || std::fread(json.data(), 1, n, stdin) == n;
}

int run_host() {
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
    Bridge b;
    std::string e;
    if (!b.open(e)) {
        send(Obj().str("type", "error").str("error", e).done());
        return 1;
    }

    std::mutex mu;
    std::condition_variable cv;
    std::deque<std::string> inbox;
    std::atomic<bool> closed{false};
    std::thread reader([&] {
        std::string m;
        while (receive(m)) {
            std::lock_guard lk(mu);
            inbox.push_back(m);
            cv.notify_one();
        }
        closed = true;
        cv.notify_one();
    });

    send(b.state());
    std::int64_t rev = b.revision(), fkey = b.focus_key();
    std::string live = b.live_key();
    std::string minute = th::laya::now_local().substr(0, 16);
    bool app = app_running();
    while (!closed) {
        std::deque<std::string> todo;
        {
            std::unique_lock lk(mu);
            cv.wait_for(lk, std::chrono::seconds(1), [&] { return !inbox.empty() || closed.load(); });
            todo.swap(inbox);
        }
        bool push = false;
        for (const auto& raw : todo) {
            Json m;
            if (!parse_json(raw, m)) {
                send(Obj().str("type", "error").str("error", "Bad message").done());
                continue;
            }
            const std::string reply = b.handle(m);
            if (!reply.empty()) send(reply);
            push = true;  // always answer with fresh state
        }
        // Something changed in the app (or here), the minute rolled over, or the app opened/closed.
        const std::string mnow = th::laya::now_local().substr(0, 16);
        const bool app_now = app_running();
        const std::string live_now = b.live_key();
        if (b.revision() != rev || b.focus_key() != fkey || mnow != minute || app_now != app || live_now != live) push = true;
        for (const auto& a : b.new_alarms()) send(a);
        if (push) {
            rev = b.revision();
            fkey = b.focus_key();
            live = live_now;
            minute = mnow;
            app = app_now;
            send(b.state());
        }
    }
    reader.join();
    return 0;
}

// ---------------------------------------------------------------- install / uninstall

const wchar_t* kRegRoots[] = {
    L"Software\\BraveSoftware\\Brave-Browser\\NativeMessagingHosts\\com.taskhearing.bridge",
    L"Software\\Google\\Chrome\\NativeMessagingHosts\\com.taskhearing.bridge",
};

fs::path self_path() {
    wchar_t b[MAX_PATH * 2];
    GetModuleFileNameW(nullptr, b, static_cast<DWORD>(std::size(b)));
    return fs::path(b);
}

// The manifest Brave reads lives in your data folder: an installed copy sits in Program Files,
// which a normal user cannot write to.
fs::path manifest_path() { return th::laya::data_root() / "bridge" / (std::string(kHostName) + ".json"); }

int install() {
    const fs::path exe = self_path();
    const fs::path manifest = manifest_path();
    std::error_code mk;
    fs::create_directories(manifest.parent_path(), mk);
    const auto u8 = exe.u8string();
    const std::string p(u8.begin(), u8.end());
    {
        std::ofstream f(manifest, std::ios::binary);
        f << Obj().str("name", kHostName).str("description", "TaskHearing bridge (no network: stdin/stdout only)")
                 .str("path", p).str("type", "stdio")
                 .add("allowed_origins", arr({esc(std::string("chrome-extension://") + kExtensionId + "/")})).done()
          << "\n";
        if (!f) {
            std::fprintf(stderr, "Couldn't write %s\n", manifest.string().c_str());
            return 1;
        }
    }
    const std::wstring value = manifest.wstring();
    for (const wchar_t* key : kRegRoots) {
        HKEY h;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, key, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &h, nullptr) != ERROR_SUCCESS) {
            std::fwprintf(stderr, L"Couldn't write HKCU\\%ls\n", key);
            return 1;
        }
        RegSetValueExW(h, nullptr, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                       static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
        RegCloseKey(h);
    }
    std::printf("Registered %s for Brave and Chrome (this Windows user only).\nManifest: %s\nExtension id: %s\n", kHostName,
                manifest.string().c_str(), kExtensionId);
    return 0;
}

int uninstall() {
    for (const wchar_t* key : kRegRoots) RegDeleteKeyW(HKEY_CURRENT_USER, key);
    std::error_code ec;
    fs::remove(manifest_path(), ec);
    fs::remove(self_path().parent_path() / (std::string(kHostName) + ".json"), ec);  // where older builds put it
    std::printf("Removed the %s registration.\n", kHostName);
    return 0;
}

int status() {
    for (const wchar_t* key : kRegRoots) {
        wchar_t buf[1024];
        DWORD n = sizeof(buf);
        const bool ok = RegGetValueW(HKEY_CURRENT_USER, key, nullptr, RRF_RT_REG_SZ, nullptr, buf, &n) == ERROR_SUCCESS;
        std::wprintf(L"HKCU\\%ls\n  -> %ls\n", key, ok ? buf : L"(not registered)");
    }
    std::printf("Desktop app running: %s\n", app_running() ? "yes" : "no");
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    const std::string a = argc > 1 ? argv[1] : "";
    if (a == "--install") return install();
    if (a == "--uninstall") return uninstall();
    if (a == "--status") return status();
    if (a == "--once") {  // one command (optional JSON) then the state, as text
        Bridge b;
        std::string e;
        if (!b.open(e)) {
            std::printf("%s\n", e.c_str());
            return 1;
        }
        if (argc > 2) {
            Json m;
            if (parse_json(argv[2], m)) {
                const std::string r = b.handle(m);
                if (!r.empty()) std::printf("%s\n", r.c_str());
            }
        }
        std::printf("%s\n", b.state().c_str());
        return 0;
    }
    // Brave passes the extension's origin (and on Windows a --parent-window=N) as arguments.
    return run_host();
}
