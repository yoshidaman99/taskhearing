// th_tasks: Phase 4 console tool for the task organizer and calendar (the app has the real UI).
//
//   th_tasks eval [CASES.jsonl]     task extraction vs the Phase 0 answer key (precision/recall, due dates)
//   th_tasks inbox | tasks | cal [DAYS]   what is waiting, your list, the next DAYS of calendar
//   th_tasks import FILE.ics | export FILE.ics
//   th_tasks echo THEM.wav ME.wav [--no-guard]   Phase 9: is the speakers' sound kept out of "me"?
//   --data DIR    another data folder (default %LOCALAPPDATA%\TaskHearing)

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#include "laya/app_setup.h"
#include "laya/files.h"
#include "laya/text.h"
#include "notify/toast.h"
#include "pipeline/listener.h"
#include "tasks/extractor.h"
#include "tasks/json.h"
#include "tasks/planner.h"
#include "focus/breakdown.h"

namespace fs = std::filesystem;
using namespace th::tasks;
using namespace std::chrono;

namespace {

std::string utf8(const std::wstring& w) { return th::laya::path_utf8(fs::path(w)); }

int eval(const th::laya::AppPaths& paths, const fs::path& file) {
    std::vector<Json> cases;
    std::ifstream in(file);
    for (std::string line; std::getline(in, line);) {
        if (line.size() >= 3 && static_cast<unsigned char>(line[0]) == 0xEF) line.erase(0, 3);
        Json j;
        if (line.find('{') != std::string::npos && parse_json(line, j)) cases.push_back(j);
    }
    if (cases.empty()) {
        std::fprintf(stderr, "No cases in %s\n", file.string().c_str());
        return 1;
    }
    auto log = [](const std::string& s) { std::printf("%s\n", s.c_str()); };
    th::engine::EngineConfig cfg = th::laya::make_engine_config(paths, log, nullptr);
    cfg.load_whisper = false;
    th::engine::Engine engine;
    std::string err;
    if (!engine.start(cfg, log, err) || !engine.llm()) {
        std::fprintf(stderr, "Couldn't load the language model: %s\n", err.c_str());
        return 1;
    }
    Extractor ex(*engine.llm());
    const LocalTime now = *parse_local("2026-11-26 10:00");  // the answer key's "today" (a Thursday)
    int tp = 0, fp = 0, fn = 0, due_ok = 0, due_total = 0, owner_ok = 0;
    std::vector<double> ms;
    std::printf("\n");
    for (const Json& c : cases) {
        const std::vector<SpokenLine> lines = {{1, "me", c.text("clean_ref")}};
        const ExtractResult r = ex.extract(lines, now);
        ms.push_back(r.ms);
        std::vector<bool> used(r.tasks.size(), false);
        std::string verdict;
        for (const Json& g : c["tasks"].arr) {
            int hit = -1;
            for (std::size_t i = 0; i < r.tasks.size() && hit < 0; ++i) {
                if (used[i]) continue;
                const std::string title = th::laya::join(th::laya::norm_words(r.tasks[i].title));
                bool all = true;
                for (const Json& k : g["keywords"].arr) all = all && (" " + title + " ").find(th::laya::join(th::laya::norm_words(k.str))) != std::string::npos;
                if (all) hit = static_cast<int>(i);
            }
            if (hit < 0) {
                ++fn;
                verdict += " MISSED";
                continue;
            }
            used[static_cast<std::size_t>(hit)] = true;
            ++tp;
            const auto& t = r.tasks[static_cast<std::size_t>(hit)];
            owner_ok += t.owner == g.text("owner") || (g.text("owner") == "other" && t.owner == "other");
            if (!g["due"].is_null()) {
                ++due_total;
                const auto due = resolve_due(t.when, now);
                const bool ok = due && format_date(due->date) == g.text("due");
                due_ok += ok;
                if (!ok) verdict += " DUE(" + t.when + ")";
            }
        }
        for (bool u : used) fp += !u;
        std::printf("%s %-4s %s\n", verdict.empty() ? "ok " : "BAD", c.text("id").c_str(), c.text("clean_ref").c_str());
        for (const auto& t : r.tasks)
            std::printf("       -> %s | when: %s | %s | %s\n", t.title.c_str(), t.when.empty() ? "-" : t.when.c_str(), t.owner.c_str(),
                        t.priority.c_str());
        if (!verdict.empty()) std::printf("      %s\n", verdict.c_str());
        if (!r.ok) std::printf("      error: %s\n", r.error.c_str());
    }
    const double p = tp + fp ? 100.0 * tp / (tp + fp) : 100, rc = tp + fn ? 100.0 * tp / (tp + fn) : 100;
    std::sort(ms.begin(), ms.end());
    std::printf("\n--- summary (%zu cases) ---\nprecision %.1f%%  recall %.1f%%  F1 %.1f   (Phase 0: F1 87.5)\n", cases.size(), p, rc,
                p + rc > 0 ? 2 * p * rc / (p + rc) : 0.0);
    std::printf("due dates right: %d/%d   owner right: %d/%d   median %.0f ms per call\n", due_ok, due_total, owner_ok, tp,
                ms[ms.size() / 2]);
    return 0;
}

// Phase 4 "done when": meeting -> suggested tasks -> accepted -> on the calendar -> alarm rings.
// Plays the WAV through the app's real pipeline (VAD, noise filter, Whisper, Laya, task organizer).
// Phase 9: THEM.wav is the other side (computer audio), ME.wav the microphone, in step. Prints
// every heard line with its source and how many mic segments the echo guard dropped.
int echo(const fs::path& them, const fs::path& me, bool guard) {
    std::mutex mu;
    th::pipeline::ListenerCallbacks cb;
    cb.heard = [&](const th::pipeline::HeardLine& l) {
        std::lock_guard lk(mu);
        std::printf("  %-4s %6.1f s  %s\n", l.source.c_str(), l.start_s, l.raw.c_str());
    };
    th::pipeline::Listener listener(cb);
    std::string err;
    if (!listener.preload(err)) {
        std::fprintf(stderr, "preload failed: %s\n", err.c_str());
        return 1;
    }
    listener.task_interval_s = 1000000;  // no task checks: only the transcript matters here
    th::pipeline::ListenOptions o;
    o.wav = them.wstring();
    o.wav_me = me.wstring();
    o.wav_realtime = false;
    o.echo_guard = guard;
    if (!listener.start(o, err)) {
        std::fprintf(stderr, "start failed: %s\n", err.c_str());
        return 1;
    }
    listener.wait_idle();
    std::printf("ECHO_DROPPED %d\n", listener.echoes_dropped());
    return 0;
}

int e2e(const fs::path& wav, int leave) {
    std::mutex mu;
    auto say = [&](const std::string& s) {
        std::lock_guard lk(mu);
        std::printf("%s\n", s.c_str());
    };
    th::pipeline::ListenerCallbacks cb;
    cb.status = [&](const std::string& s) { say("[status] " + s); };
    cb.heard = [&](const th::pipeline::HeardLine& l) { say("  heard #" + std::to_string(l.id) + "  " + l.raw); };
    cb.cleaned = [&](const th::pipeline::CleanLine& l) {
        say("  laya  #" + std::to_string(l.id) + "  " + (l.was_correct ? "(ok) " : "(fix) ") + l.clean);
    };
    cb.tasks_found = [&](int n, const std::string& e) { say("[tasks] " + std::to_string(n) + " new suggestion(s) " + e); };
    th::pipeline::Listener listener(cb);
    std::string err;
    if (!listener.preload(err)) {
        std::fprintf(stderr, "preload failed: %s\n", err.c_str());
        return 1;
    }
    th::pipeline::ListenOptions o;
    o.wav = wav.wstring();
    o.wav_realtime = false;
    const auto t0 = steady_clock::now();
    if (!listener.start(o, err)) {
        std::fprintf(stderr, "start failed: %s\n", err.c_str());
        return 1;
    }
    listener.wait_idle();
    std::printf("\nPipeline done in %.1f s\n", duration<double>(steady_clock::now() - t0).count());

    Planner& p = listener.planner();
    const auto sugg = p.suggestions();
    std::printf("\nTask Inbox (%zu):\n", sugg.size());
    for (const auto& s : sugg)
        std::printf("  #%lld %-45s due %-18s %s  \"%s\"\n", static_cast<long long>(s.id), s.title.c_str(), s.due.empty() ? "-" : s.due.c_str(),
                    s.owner.c_str(), s.quote.c_str());
    int accepted = 0;
    for (std::size_t i = 0; i + static_cast<std::size_t>(leave) < sugg.size(); ++i) accepted += p.accept(sugg[i].id) != 0;
    std::printf("\nAccepted %d. Calendar, next 14 days:\n", accepted);
    const LocalTime now = now_local_time();
    std::optional<Occurrence> timed;
    for (const auto& o2 : p.occurrences(now.date, year_month_day{sys_days{now.date} + days{14}})) {
        std::string rem;
        for (const auto& r : p.reminders(o2.event.id)) rem += (rem.empty() ? "" : ", ") + std::to_string(r.offset_min) + " min";
        std::printf("  %-18s %-40s reminders: %s\n", format_local(o2.start).c_str(), o2.event.title.c_str(), rem.c_str());
        if (!timed && o2.start.has_time() && minutes_between(now, o2.start) > 30) timed = o2;
    }
    if (!timed) {
        std::printf("\nFAIL: no timed event on the calendar\n");
        return 1;
    }
    // Jump the clock to 10 minutes before it: the 10-minute alarm must ring, once.
    const LocalTime ring = add_minutes(timed->start, -10);
    bool rang = false;
    std::int64_t rid = 0;
    for (const auto& a : p.due_alarms(ring)) {
        std::printf("\nAt %s the alarm rings: \"%s\" (%d min before)\n", format_local(ring).c_str(), a.title.c_str(), a.offset_min);
        if (a.event_id == timed->event.id && a.offset_min == 10) rang = true, rid = a.reminder_id;
    }
    const bool once = p.due_alarms(add_minutes(ring, 1)).empty();
    p.snooze(rid, add_minutes(ring, 5));
    bool snoozed = false;
    for (const auto& a : p.due_alarms(add_minutes(ring, 5))) snoozed = snoozed || (a.reminder_id == rid && a.repeat);
    std::printf("10-minute alarm rang: %s · not repeated a minute later: %s · snooze 5 min rang again: %s\n", rang ? "yes" : "NO",
                once ? "yes" : "NO", snoozed ? "yes" : "NO");
    const bool ok = sugg.size() >= 3 && accepted >= 1 && rang && once && snoozed;
    std::printf("\n%s\n", ok ? "PASS: meeting -> suggested tasks -> accepted -> calendar -> alarm" : "FAIL");
    return ok ? 0 : 1;
}

// "Break it down" on one task, or on a built-in set of everyday tasks when none is given.
int breakdown(const th::laya::AppPaths& paths, std::vector<std::string> titles) {
    if (titles.empty())
        titles = {"Write the budget report for Dana", "Clean the kitchen", "Do my taxes", "Book the dentist appointment",
                  "Prepare slides for Tuesday's review", "Renew my driver's license", "Reply to all unread emails",
                  "Plan mom's birthday dinner"};
    auto log = [](const std::string&) {};
    th::engine::EngineConfig cfg = th::laya::make_engine_config(paths, log, nullptr);
    cfg.load_whisper = false;
    th::engine::Engine engine;
    std::string err;
    if (!engine.start(cfg, log, err) || !engine.llm()) {
        std::fprintf(stderr, "Couldn't load the language model: %s\n", err.c_str());
        return 1;
    }
    std::vector<double> ms;
    int first_small = 0, sized = 0, steps_total = 0;
    for (const auto& t : titles) {
        const auto r = th::focus::break_down(*engine.llm(), t, "");
        ms.push_back(r.ms);
        std::printf("\n%s   (%d min in total, %.0f ms)\n", t.c_str(), r.total_min, r.ms);
        if (!r.ok) {
            std::printf("   failed: %s\n", r.error.c_str());
            continue;
        }
        for (const auto& s : r.steps) {
            std::printf("   %2d min  %s\n", s.minutes, s.title.c_str());
            sized += s.minutes <= 20;
            ++steps_total;
        }
        first_small += r.steps.front().minutes <= 3;
    }
    std::sort(ms.begin(), ms.end());
    std::printf("\nfirst step <= 3 min: %d/%zu   steps <= 20 min: %d/%d   median %.0f ms\n", first_small, titles.size(), sized,
                steps_total, ms[ms.size() / 2]);
    return 0;
}

// Shows one alarm toast and prints what you press (waits up to 2 minutes).
int toast_test(const th::laya::AppPaths& paths) {
    th::notify::Toaster t;
    std::string err;
    const fs::path icon = paths.project / "src" / "app" / "icons" / "taskhearing.png";
    if (!t.init(L"TaskHearing.App", L"TaskHearing", fs::exists(icon) ? icon.wstring() : L"", err)) {
        std::fprintf(stderr, "%s\n", err.c_str());
        return 1;
    }
    std::printf("notifications enabled in Windows: %s\n", t.enabled() ? "yes" : "NO");
    HANDLE got = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    t.on_action = [&](const th::notify::ToastAction& a) {
        const LocalTime now = now_local_time();
        std::printf("pressed: %s %s%s\n", a.action.c_str(), a.choice.c_str(),
                    a.action == "snooze" ? (" -> until " + format_local(snooze_target(a.choice, now))).c_str() : "");
        SetEvent(got);
    };
    const int before = t.shown_count();
    if (!t.show({"test:1", "Dentist appointment", "In 10 minutes (10:30)", true, false}, err)) {
        std::fprintf(stderr, "show failed: %s\n", err.c_str());
        return 1;
    }
    Sleep(1500);
    std::printf("toasts in the Action Center: %d -> %d\n", before, t.shown_count());
    const bool pressed = WaitForSingleObject(got, 120000) == WAIT_OBJECT_0;
    if (!pressed) std::printf("no button pressed\n");
    t.remove("test:1");
    CloseHandle(got);
    return 0;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) {
        if (std::wstring(argv[i]) == L"--data" && i + 1 < argc) _wputenv_s(L"TASKHEARING_DATA", argv[++i]);
        else args.push_back(utf8(argv[i]));
    }
    if (args.empty()) {
        std::printf("th_tasks eval [CASES.jsonl] | inbox | tasks | cal [DAYS] | import FILE.ics | export FILE.ics  [--data DIR]\n");
        return 2;
    }
    const auto paths = th::laya::app_paths();
    if (args[0] == "toast") return toast_test(paths);
    if (args[0] == "breakdown") return breakdown(paths, {args.begin() + 1, args.end()});
    if (args[0] == "echo" && args.size() > 2)
        return echo(th::laya::utf8_path(args[1]), th::laya::utf8_path(args[2]), !(args.size() > 3 && args[3] == "--no-guard"));
    if (args[0] == "e2e")
        return e2e(args.size() > 1 ? th::laya::utf8_path(args[1]) : paths.project / "tests" / "data" / "meeting.wav",
                   args.size() > 2 ? std::atoi(args[2].c_str()) : 0);
    if (args[0] == "eval")
        return eval(paths, args.size() > 1 ? th::laya::utf8_path(args[1]) : paths.project / "bakeoff" / "data" / "llm_cases.jsonl");

    Planner p;
    std::string err;
    if (!p.open(paths.db, err)) {
        std::fprintf(stderr, "%s\n", err.c_str());
        return 1;
    }
    const LocalTime now = now_local_time();
    if (args[0] == "inbox") {
        for (const auto& s : p.suggestions())
            std::printf("%4lld  %s%s%s   [%s, %s]\n      \"%s\"\n", static_cast<long long>(s.id), s.title.c_str(), s.due.empty() ? "" : "  due ",
                        s.due.empty() ? "" : friendly(*parse_local(s.due), now).c_str(), s.owner.c_str(), s.priority.c_str(), s.quote.c_str());
    } else if (args[0] == "tasks") {
        for (const auto& t : p.tasks(true))
            std::printf("%4lld  [%c] %s%s%s%s\n", static_cast<long long>(t.id), t.status == "done" ? 'x' : ' ', t.title.c_str(),
                        t.due.empty() ? "" : "  due ", t.due.empty() ? "" : friendly(*parse_local(t.due), now).c_str(), t.locked ? "  (locked)" : "");
    } else if (args[0] == "cal") {
        const int n = args.size() > 1 ? std::atoi(args[1].c_str()) : 7;
        for (const auto& o : p.occurrences(now.date, year_month_day{sys_days{now.date} + days{n}})) {
            std::string rem;
            for (const auto& r : p.reminders(o.event.id)) rem += (rem.empty() ? "" : ", ") + std::to_string(r.offset_min) + "m";
            std::printf("  %-18s %s%s%s\n", friendly(o.start, now).c_str(), o.event.title.c_str(), rem.empty() ? "" : "   alarms: ",
                        rem.c_str());
        }
    } else if (args[0] == "import" && args.size() > 1) {
        std::ifstream in(th::laya::utf8_path(args[1]), std::ios::binary);
        std::stringstream ss;
        ss << in.rdbuf();
        std::string note;
        p.import_ics(ss.str(), &note);
        std::printf("Import: %s\n", note.c_str());
    } else if (args[0] == "export" && args.size() > 1) {
        std::ofstream out(th::laya::utf8_path(args[1]), std::ios::binary);
        out << p.export_ics();
        std::printf("Wrote %s\n", args[1].c_str());
    } else {
        return 2;
    }
    return 0;
}
