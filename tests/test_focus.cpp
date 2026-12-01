// Focus / ADHD tools tests (no GPU): Top 3, steps, estimates vs actual, sessions, Now task,
// parking lot, gentle streaks, once-only keys, settings.

#include <windows.h>

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include <ctime>

#include <sqlite3.h>

#include "focus/eod.h"
#include "focus/focus.h"
#include "vision/attention.h"
#include "tasks/planner.h"

using namespace th::focus;
using namespace th::tasks;

static int g_failures = 0, g_checks = 0;
#define CHECK(cond, ...)                                                  \
    do {                                                                  \
        ++g_checks;                                                       \
        if (!(cond)) {                                                    \
            ++g_failures;                                                 \
            std::printf("  FAIL %s:%d  %s  ", __FILE__, __LINE__, #cond); \
            std::printf(__VA_ARGS__);                                     \
            std::printf("\n");                                            \
        }                                                                 \
    } while (0)

static std::int64_t task(Planner& p, const char* title) {
    Task t;
    t.title = title;
    return p.add_task(t, false);
}

static void test_top3_and_now() {
    std::printf("Top 3 and the Now card\n");
    Planner p;
    std::string err;
    CHECK(p.open(":memory:", err), "%s", err.c_str());
    Focus f(p);
    CHECK(f.init(err), "%s", err.c_str());
    const std::string day = "2026-11-26";
    const auto a = task(p, "Pay electric bill"), b = task(p, "Book venue"), c = task(p, "Email Dana"), d = task(p, "Clean desk");
    CHECK(f.add_top3(day, a) && f.add_top3(day, b) && f.add_top3(day, c), "three fit");
    CHECK(f.add_top3(day, d), "a fourth fits: as many as you want");
    CHECK(!f.add_top3(day, a), "no duplicates");
    CHECK(f.top3("2026-11-27").empty(), "per day");
    CHECK(f.now_task(day) == a, "Now = first open Top 3 task");
    p.set_done(a, true);
    CHECK(f.now_task(day) == b, "done -> next one");
    CHECK(f.top3(day).size() == 4, "done tasks keep their slot");
    CHECK(f.move_top3(day, c, 0) && f.top3(day)[0] == c, "reorder");
    CHECK(f.remove_top3(day, b) && f.top3(day).size() == 3, "remove");
    {
        const std::string other = "2026-11-28";
        for (int i = 0; i < 10; ++i) f.add_top3(other, task(p, ("Task " + std::to_string(i)).c_str()));
        CHECK(f.top3(other).size() == 10, "ten on one day");
    }
    // Focusing on a task makes it the Now task even if it isn't first.
    const auto s = f.start_session(d, "focus", 25, false, "2026-11-26 10:00");
    CHECK(s > 0 && f.now_task(day) == d, "focused task is Now");
    CHECK(f.running() && f.running()->id == s, "running");
    // Starting another session ends the first, with its real length.
    const auto s2 = f.start_session(0, "break", 5, false, "2026-11-26 10:20");
    CHECK(s2 > 0 && f.running()->id == s2, "one at a time");
    CHECK(f.minutes_spent(d) == 20, "auto-ended at 20 min: %d", f.minutes_spent(d));
    CHECK(f.end_session(s2, "2026-11-26 10:25", 5) && !f.running(), "end");
    CHECK(f.sessions(day, day).size() == 2, "sessions of the day");
    // Pause and resume (focus_controller.cpp): pause ends the part at 10 min; resume at 11:30
    // starts a new block set back by those 10 min and folds the paused part into it.
    {
        const auto a = f.start_session(d, "focus", 25, false, "2026-11-26 11:00");
        f.end_session(a, "2026-11-26 11:10", 10);
        const auto b = f.start_session(d, "focus", 25, false, "2026-11-26 11:20");
        CHECK(b > 0 && f.delete_session(a), "resume replaces the paused part");
        f.end_session(b, "2026-11-26 11:45", 25);
        CHECK(f.minutes_spent(d) == 45, "paused time not counted twice: %d", f.minutes_spent(d));
        CHECK(f.sessions(day, day).size() == 3, "one block for the paused one");
    }
    p.delete_task(c);
    CHECK(f.top3(day).size() == 2, "deleted task leaves Top 3");
}

static void test_steps_and_estimates() {
    std::printf("steps, estimates and the 'you usually take' hint\n");
    Planner p;
    std::string err;
    p.open(":memory:", err);
    Focus f(p);
    f.init(err);
    const auto t = task(p, "Write the budget report");
    CHECK(f.set_steps(t, {{0, 0, 0, "Open the budget spreadsheet", 2, false}, {0, 0, 0, "Fill in October numbers", 15, false},
                          {0, 0, 0, "", 5, false}, {0, 0, 0, "Send it to Dana", 5, false}}),
          "set");
    auto st = f.steps(t);
    CHECK(st.size() == 3 && st[0].title == "Open the budget spreadsheet" && st[2].ord == 2, "empty titles dropped, ordered");
    CHECK(f.set_step_done(st[0].id, true) && f.steps(t)[0].done, "step done");
    const auto added = f.add_step(t, "Print a copy", 3);
    CHECK(added > 0 && f.steps(t).back().title == "Print a copy", "append");
    CHECK(f.delete_step(added) && f.steps(t).size() == 3, "delete");

    CHECK(f.plan(t).estimate_min == 0, "no estimate yet");
    CHECK(f.set_plan(t, {30, "Open the sheet"}) && f.plan(t).estimate_min == 30 && f.plan(t).first_step == "Open the sheet", "plan");
    CHECK(f.estimate_hint().samples == 0, "no data yet");
    // Three finished tasks: took 2x, 1.5x and 1x their estimate -> median 1.5x.
    const int est[] = {30, 20, 10}, real[] = {60, 30, 10};
    for (int i = 0; i < 3; ++i) {
        const auto x = i == 0 ? t : task(p, ("task " + std::to_string(i)).c_str());
        f.set_plan(x, {est[i], ""});
        const auto s = f.start_session(x, "focus", est[i], false, "2026-11-2" + std::to_string(i + 1) + " 09:00");
        f.end_session(s, "", real[i]);
        p.set_done(x, true);
    }
    const auto h = f.estimate_hint();
    CHECK(h.samples == 3 && h.ratio > 1.49 && h.ratio < 1.51, "median ratio %.2f from %d", h.ratio, h.samples);
}

static void test_parking_streak_settings() {
    std::printf("parking lot, gentle streak, settings\n");
    Planner p;
    std::string err;
    p.open(":memory:", err);
    Focus f(p);
    f.init(err);
    const auto a = f.park("look up flight prices"), b = f.park("text mom back");
    CHECK(a && b && f.parked().size() == 2 && f.parked()[0].text == "text mom back", "newest first");
    CHECK(f.set_parked(a, "done") && f.parked().size() == 1 && f.parked(false).size() == 2, "done hides it");
    CHECK(!f.park(""), "empty ignored");

    auto focus_day = [&](const char* day, int min) {
        const auto s = f.start_session(0, "focus", 25, false, std::string(day) + " 09:00");
        f.end_session(s, "", min);
    };
    CHECK(f.streak("2026-11-26").current == 0, "nothing yet");
    focus_day("2026-11-20", 25);
    focus_day("2026-11-21", 25);
    focus_day("2026-11-22", 3);  // too short to count
    focus_day("2026-11-24", 25); // 2 days missed (22, 23): a pause, not a reset
    focus_day("2026-11-25", 25);
    auto s = f.streak("2026-11-26");
    CHECK(s.current == 4 && !s.paused && !s.today, "4 days, gap of 2 is a pause: %d", s.current);
    CHECK(s.this_week == 4, "this week %d", s.this_week);
    s = f.streak("2026-11-27");
    CHECK(s.current == 4 && s.paused, "one missed day: paused, kept");
    s = f.streak("2026-11-29");
    CHECK(s.current == 0 && s.best == 4, "3 missed days: new streak next time, best kept (%d, %d)", s.current, s.best);
    focus_day("2026-11-29", 30);
    s = f.streak("2026-11-29");
    CHECK(s.current == 1 && s.today && s.best == 4, "new run");

    CHECK(f.once("transition:1:10") && !f.once("transition:1:10"), "once");
    CHECK(f.setting("mic_id", "default") == "default", "fallback");
    CHECK(f.set_setting("mic_id", "{abc}") && f.setting("mic_id") == "{abc}", "setting");
    CHECK(f.set_setting("mic_id", "{def}") && f.setting("mic_id") == "{def}", "overwrite");
}

static std::string today_iso() {
    std::time_t t = std::time(nullptr);
    std::tm tm{};
    localtime_s(&tm, &t);
    char b[16];
    std::strftime(b, sizeof b, "%Y-%m-%d", &tm);
    return b;
}

static void test_eod() {
    std::printf("eod\n");
    Planner p;
    std::string err;
    p.open(":memory:", err);
    Focus f(p);
    f.init(err);
    const std::string day = today_iso();
    {
        const EodReport r = build_eod(f, p, day, day + " 18:00:00");
        CHECK(r.empty(), "a day with nothing in it is empty");
        CHECK(eod_summary(r).find("quiet day") != std::string::npos, "and says so: %s", eod_summary(r).c_str());
    }
    const auto report = task(p, "Write the report"), reply = task(p, "Reply to Priya"), open = task(p, "Book the offsite");
    const auto past = task(p, "Old task");   // added long ago, finished today
    sqlite3_exec(p.handle(), ("UPDATE tasks SET created = '2020-01-01 09:00:00' WHERE id = " + std::to_string(past)).c_str(),
                 nullptr, nullptr, nullptr);
    f.set_plan(report, {60, ""});
    f.start_session(report, "focus", 50, false, day + " 09:30:00");
    f.end_session(f.running()->id, day + " 10:20:00", 50);
    f.start_session(report, "focus", 25, false, day + " 10:30:00");
    f.end_session(f.running()->id, day + " 11:00:00", 30);
    f.start_session(0, "break", 5, false, day + " 11:00:00");
    f.end_session(f.running()->id, day + " 11:05:00", 5);
    f.start_session(open, "focus", 25, false, day + " 17:40:00");   // still running at 18:00
    p.set_done(report, true);
    p.set_done(reply, true);
    p.set_done(past, true);
    f.add_top3(day, report);
    f.add_top3(day, open);

    const EodReport r = build_eod(f, p, day, day + " 18:00:00");
    CHECK(r.finished.size() == 3, "finished today: %zu (done today, even if created long ago)", r.finished.size());
    CHECK(r.created.size() == 3, "added today: %zu (not the old one)", r.created.size());
    bool found = false;
    for (const auto& t : r.finished)
        if (t.id == report) {
            found = true;
            CHECK(t.focus_min == 80 && t.estimate_min == 60, "report: %d min of %d", t.focus_min, t.estimate_min);
        }
    CHECK(found, "the report is in the finished list");
    CHECK(r.blocks == 3 && r.focus_min == 100, "focus today: %d min in %d blocks (breaks not counted, running block so far)",
          r.focus_min, r.blocks);
    CHECK(r.open_top3.size() == 1 && r.open_top3[0].id == open && r.open_top3[0].focus_min == 20, "open Top 3: the offsite, 20 min so far");
    CHECK(minutes_words(45) == "45 min" && minutes_words(120) == "2 h" && minutes_words(95) == "1 h 35 min", "minutes in words");

    EodReport m = r;
    m.meetings.push_back({"Design sync", 30});
    const std::string sum = eod_summary(m);
    CHECK(sum.find("You finished 3 tasks") != std::string::npos, "summary counts what's done: %s", sum.c_str());
    CHECK(sum.find("Write the report (1 h 20 min)") != std::string::npos, "names the biggest one");
    CHECK(sum.find("1 h 40 min in 3 blocks") != std::string::npos, "focus time");
    CHECK(sum.find("1 meeting for 30 min") != std::string::npos, "meetings");
    CHECK(sum.find("1 task from today's list is still open: move it") != std::string::npos, "what's left, singular");
    const std::string facts = eod_facts(m);
    CHECK(facts.find("- Write the report, 1 h 20 min of focus, estimated 1 h") != std::string::npos, "facts for Laya: %s", facts.c_str());
    const std::string text = eod_text(m, sum);
    CHECK(text.find("End of day, " + day) == 0 && text.find("Still open\n- Book the offsite") != std::string::npos, "Copy text");
}

static void test_guard() {
    std::printf("guard\n");
    using namespace th::vision;
    using E = Tracker::Event;
    Tracker t;   // 8 s grace, 5 s back, 0.6 s debounce; 5 frames a second
    double now = 0;
    auto run = [&](double seconds, bool looking) {
        E last = E::None;
        for (double end = now + seconds; now < end - 1e-9; now += 0.2) {
            const E e = t.update(now, looking);
            if (e != E::None) last = e;
        }
        return last;
    };
    CHECK(run(10, true) == E::None && !t.alerting(), "looking: nothing happens");
    CHECK(run(7.6, false) == E::None && !t.alerting(), "away under the grace time: no alert");
    CHECK(run(0.4, true) == E::None, "a glance back (under 0.6 s)...");
    CHECK(run(1.0, false) == E::Alert && t.alerting(), "...doesn't reset the grace: alert after 8 s away");
    CHECK(run(3, false) == E::None && t.alerting(), "alert stays while away");
    CHECK(run(4.0, true) == E::None && t.alerting(), "4 s back: still up");
    CHECK(run(0.4, false) == E::None, "a blink...");
    CHECK(run(1.2, true) == E::Clear && !t.alerting(), "...doesn't restart the 5 s: closes after 5 s of looking");
    CHECK(run(2, false) == E::None && !t.alerting(), "away again: grace starts over");
    run(1, true);
    CHECK(run(3, false) == E::None, "3 s away after looking back: no alert");
    t.reset();
    CHECK(!t.alerting() && t.away_for(now) == 0, "reset");
    t.grace_s = 3;
    CHECK(run(3.2, false) == E::Alert, "grace time from Settings");

    // Calibration: looking samples near one spot, away samples elsewhere.
    std::vector<Features> look, away;
    for (int i = 0; i < 50; ++i) {
        const float j = static_cast<float>(i % 7 - 3) / 100.0f;
        look.push_back({0.02f + j, 0.20f + j / 2, 0.01f - j, 0.02f + j, 0.25f});
    }
    for (int i = 0; i < 20; ++i) away.push_back({0.30f + i / 200.0f, 0.32f, 0.25f, 0.30f, 0.24f});
    for (int i = 0; i < 10; ++i) away.push_back({-0.02f, 0.38f, 0.0f, 0.45f, 0.20f});   // looking down at a phone
    std::string note;
    const auto m = fit(look, away, note);
    CHECK(m && m->trained && m->look_samples == 50 && m->away_samples == 30, "fit: %s", note.c_str());
    if (m) {
        int ok_look = 0, ok_away = 0;
        for (const auto& f : look) ok_look += m->looking(f);
        for (const auto& f : away) ok_away += !m->looking(f);
        CHECK(ok_look == 50 && ok_away == 30, "separates them: %d/50 looking, %d/30 away", ok_look, ok_away);
        CHECK(m->accuracy > 0.99f, "accuracy %.2f", m->accuracy);
        Features closed = look[0];
        closed.open = 0.03f;
        CHECK(!m->looking(closed), "eyes closed = not looking");
        const auto back = GazeModel::from_string(m->to_string());
        CHECK(back && back->trained && std::abs(back->threshold - m->threshold) < 1e-3f && back->look_samples == 50, "saved and read back");
    }
    CHECK(!fit(std::vector<Features>(5), away, note), "too few samples: refused (%s)", note.c_str());
    CHECK(!GazeModel::from_string("garbage"), "a bad saved model is ignored");
    GazeModel def;
    CHECK(!def.trained && def.looking({0, 0.18f, 0, 0, 0.25f}) && !def.looking({0.45f, 0.18f, 0.4f, 0, 0.25f}), "default model: straight on vs turned");

    // Features from a synthetic mesh: a face turned to its right moves the nose off-centre.
    std::vector<float> mesh(478 * 3, 0.0f);
    auto set = [&](int i, float x, float y) { mesh[i * 3] = x; mesh[i * 3 + 1] = y; };
    set(234, 100, 200); set(454, 300, 200); set(10, 200, 80); set(152, 200, 330); set(1, 200, 230);
    set(33, 130, 180); set(133, 180, 180); set(362, 220, 180); set(263, 270, 180);
    set(159, 155, 172); set(145, 155, 188); set(386, 245, 172); set(374, 245, 188);
    set(468, 155, 180); set(473, 245, 180);
    auto f = features_from_mesh(mesh.data());
    CHECK(f && std::abs(f->yaw) < 1e-3f && std::abs(f->iris_x) < 1e-3f && std::abs(f->iris_y) < 1e-3f, "frontal face: centred");
    CHECK(f && std::abs(f->open - 0.32f) < 0.01f, "eye opening %.3f", f ? f->open : -1.0f);
    set(1, 260, 230);
    f = features_from_mesh(mesh.data());
    CHECK(f && f->yaw > 0.25f, "turned head: yaw %.2f", f ? f->yaw : 0.0f);
    std::vector<float> flat(478 * 3, 5.0f);
    CHECK(!features_from_mesh(flat.data()), "degenerate points: no features");
}

int main() {
    SetConsoleOutputCP(CP_UTF8);
    SetEnvironmentVariableW(L"TH_KEY_REGISTRY", L"off");  // test keys stay out of the registry
    test_top3_and_now();
    test_steps_and_estimates();
    test_parking_streak_settings();
    test_eod();
    test_guard();
    std::printf("\n%d/%d checks passed\n", g_checks - g_failures, g_checks);
    return g_failures == 0 ? 0 : 1;
}
