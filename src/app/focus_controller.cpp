// AppController, part 2: Focus / ADHD tools (PLAN.md 5.3) and Settings.
//   Now card · today's tasks (Top 3 in the code) · Focus Time (15/25/45/custom, breaks, flow mode, 90-minute hyperfocus
//   check) · "Just start 5 minutes" · Break it down · estimates vs actual · parking lot ·
//   transition alerts 10 and 2 minutes before the next event · gentle streak · study-with-me sound
//   · which microphone and which speaker the app listens to.

#include <windows.h>

#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QUrl>
#include <QCoreApplication>
#include <QSystemTrayIcon>
#include <algorithm>

#include "audio/wasapi_capture.h"
#include "controller.h"
#include "focus/breakdown.h"
#include "laya/app_setup.h"
#include "laya/store.h"

using namespace th::tasks;
using th::focus::Focus;

namespace {

QString q(const std::string& s) { return QString::fromStdString(s); }
std::string s8(const QString& s) { return s.trimmed().toStdString(); }
QString today_iso() { return QDate::currentDate().toString(Qt::ISODate); }

// "2026-11-26 14:03:11" (or without seconds) -> seconds since then.
qint64 seconds_since(const std::string& local) {
    QDateTime t = QDateTime::fromString(q(local), "yyyy-MM-dd HH:mm:ss");
    if (!t.isValid()) t = QDateTime::fromString(q(local), "yyyy-MM-dd HH:mm");
    return t.isValid() ? std::max<qint64>(0, t.secsTo(QDateTime::currentDateTime())) : 0;
}

QString minutes_text(int m) {
    if (m < 60) return QString::number(m) + " min";
    return QString::number(m / 60) + " h" + (m % 60 ? " " + QString::number(m % 60) + " min" : QString());
}

}  // namespace

void AppController::initFocus() {
    std::string err;
    if (!focus_db_.init(err)) {
        setStatus("Focus tools unavailable: " + q(err));
        return;
    }
    connect(&focus_timer_, &QTimer::timeout, this, &AppController::focusTick);
    connect(this, &AppController::revisionChanged, this, &AppController::refreshNow);
    connect(this, &AppController::revisionChanged, this, &AppController::handleBridgeRequests);
    if (focus_db_.setting("ambient") == "on") sounds_.set_ambient(true);
    // Whether the app is listening, for the Brave helper (it only sees the database). Cleared at
    // start, so a crash never leaves Brave saying "Listening".
    setSetting("listening_now", "");
    connect(this, &AppController::listeningChanged, this, [this] { setSetting("listening_now", listening_ ? "1" : ""); });
    focus_["running"] = false;
    refreshNow();
    QTimer::singleShot(1500, this, [this] {  // after the screens are up, so "time's up" is seen
        focusTick();
        focus_timer_.start(1000);
    });
    initEod();
    initGuard();
}

// ---------------------------------------------------------------- the running block

void AppController::focusTick() {
    QVariantMap m;
    const auto r = focus_db_.running();
    if (r) {
        const qint64 el = seconds_since(r->start);
        const qint64 planned = static_cast<qint64>(r->planned_min) * 60;
        QString title = "Break";
        if (r->task_id)
            if (auto t = planner_->task(r->task_id)) title = q(t->title);
        if (r->kind == "focus" && !r->task_id) title = "Focus time";
        m["running"] = true;
        m["id"] = static_cast<qint64>(r->id);
        m["kind"] = q(r->kind);
        m["taskId"] = static_cast<qint64>(r->task_id);
        m["title"] = title;
        m["plannedMin"] = r->planned_min;
        m["elapsedSec"] = el;
        m["remainingSec"] = std::max<qint64>(0, planned - el);
        m["overtimeSec"] = std::max<qint64>(0, el - planned);
        m["flow"] = r->flow;

        // Almost done (focus blocks): a soft ting at 1 minute left, then a light tick each second
        // for the last 10. Settings > Focus can turn it off. Keyed on the block and the seconds
        // left, so a late timer tick never doubles a sound and +5 min re-arms the 1-minute ting.
        const qint64 left = planned - el;
        if (r->id != warn_session_) {
            warn_session_ = r->id;
            minute_warned_ = left <= 60;  // a block started with under a minute left: no ting
            last_tick_left_ = -1;
        }
        if (left > 70) minute_warned_ = false;
        if (r->kind == "focus" && setting("focus_warn", "on") == "on") {
            if (left <= 60 && left > 10 && !minute_warned_) {
                minute_warned_ = true;
                sounds_.ting(false);
            } else if (left >= 1 && left <= 10 && left != last_tick_left_) {
                minute_warned_ = true;
                last_tick_left_ = left;
                sounds_.ting(true);
            }
        }

        // Spoken reminder (Focus card switch "Say my task"): every N minutes of a focus block,
        // never in the last 15 seconds (the countdown ticks) or while a meeting is recorded.
        if (r->kind == "focus" && setting("say_task", "off") == "on") {
            const int every = std::clamp(setting("say_task_min", "1").toInt(), 1, 60);
            const qint64 slot = el / (every * 60);
            if (r->id != say_block_) {
                say_block_ = r->id;
                say_slot_ = slot;
            }
            if (slot > say_slot_) {
                say_slot_ = slot;
                if ((left > 15 || r->flow) && store_.running_meeting() == std::nullopt) sayTask();
            }
        }

        if (el >= planned && !time_up_told_) {
            time_up_told_ = true;
            const int actual = static_cast<int>(el / 60);
            if (r->kind == "break") {
                focus_db_.end_session(r->id, th::laya::now_local(), actual);
                sounds_.chime();
                const QString back = now_.contains("title") ? " Back to: " + now_["title"].toString() : QString();
                emit toast("Break's over." + back);
                if (toasts_ok_) {
                    std::string e;
                    toaster_.show({"focus", "Break's over", s8(back.isEmpty() ? "Ready for the next block?" : back.trimmed()), false, false}, e);
                }
                emit focusEnded("break", false);
                m.clear();
            } else if (r->flow) {
                // Flow mode: no interruption, just one soft note and a line on the Now card.
                sounds_.chime(true);
                emit focusEnded("focus", true);
            } else {
                focus_db_.end_session(r->id, th::laya::now_local(), actual);
                sounds_.chime();
                emit toast("Focus block done: " + minutes_text(actual) + " on " + title + ". Take a short break?");
                if (toasts_ok_) {
                    std::string e;
                    toaster_.show({"focus", "Focus block done", s8(minutes_text(actual) + " on " + title + ". Time for a short break."), false, false}, e);
                }
                emit focusEnded("focus", false);
                m.clear();
            }
        }
        // Hyperfocus check: 90 minutes in a row is the moment to stand up, whatever the mode.
        if (!m.isEmpty() && r->kind == "focus" && el >= 90 * 60 && !long_flow_told_) {
            long_flow_told_ = true;
            sounds_.chime(true);
            emit toast("90 minutes of focus. Stand up, drink some water, take 5.");
            if (toasts_ok_) {
                std::string e;
                toaster_.show({"focus-90", "You've focused for 90 minutes", "Stand up, drink some water, take a 5-minute break.", false, false}, e);
            }
        }
    }
    if (m.isEmpty()) {
        m["running"] = false;
        // Paused: the clock stands still at the time you paused it (setting "focus_paused":
        // session|task|kind|flow|planned min|elapsed s).
        const QStringList p = setting("focus_paused").split('|');
        if (!r && p.size() == 6) {
            const qint64 task = p[1].toLongLong(), el = p[5].toLongLong();
            const int planned = p[4].toInt();
            QString title = p[2] == "break" ? "Break" : "Focus time";
            if (task)
                if (auto t = planner_->task(task)) title = q(t->title);
            m["paused"] = true;
            m["kind"] = p[2];
            m["taskId"] = task;
            m["title"] = title;
            m["flow"] = p[3] == "1";
            m["plannedMin"] = planned;
            m["elapsedSec"] = el;
            m["remainingSec"] = std::max<qint64>(0, planned * 60LL - el);
            m["overtimeSec"] = std::max<qint64>(0, el - planned * 60LL);
        }
    }

    // Study-with-me sound with Focus (Today > "Play it when Focus starts"): on when a focus block
    // starts, off when it ends. Only what it started itself is stopped: if you had the sound on
    // already, it stays on; if you switch it off mid-block, it stays off until the next block.
    bool ambient_changed = false;
    const bool want = m.value("running").toBool() && m.value("kind").toString() == "focus" &&
                      setting("ambient_focus", "off") == "on";
    if (want && !ambient_by_focus_ && ambient_block_ != m.value("id").toLongLong()) {
        ambient_block_ = m.value("id").toLongLong();
        if (!sounds_.ambient()) {
            sounds_.set_ambient(true);
            ambient_by_focus_ = true;
            ambient_changed = true;
        }
    } else if (!want && ambient_by_focus_) {
        ambient_by_focus_ = false;
        sounds_.set_ambient(false);
        ambient_changed = true;
    }
    if (ambient_changed && m == focus_) emit focusChanged();  // the Study-with-me switches follow
    if (m != focus_) {
        const bool was = focus_.value("running").toBool(), is = m.value("running").toBool();
        focus_ = m;
        emit focusChanged();
        if (was != is) refreshNow();
    }
    updateGuard();   // the camera follows the Focus block (guard_controller.cpp)
}

bool AppController::startFocus(qint64 taskId, int minutes, bool flow) {
    minutes = std::clamp(minutes, 1, 240);
    setSetting("focus_paused", "");   // a new block replaces a paused one (its time stays counted)
    const auto id = focus_db_.start_session(taskId, "focus", minutes, flow, th::laya::now_local());
    time_up_told_ = long_flow_told_ = false;
    if (toasts_ok_) toaster_.remove("focus");
    focusTick();
    refreshNow();
    return id != 0;
}

bool AppController::justStart(qint64 taskId) {
    const bool ok = startFocus(taskId, 5, false);
    if (ok) emit toast("Just 5 minutes. You can stop any time.");
    return ok;
}

void AppController::playTing() {
    sounds_.ting(false);
    for (int i = 1; i <= 3; ++i) QTimer::singleShot(1200 + i * 1000, this, [this] { sounds_.ting(true); });
}

bool AppController::startBreak(int minutes) {
    setSetting("focus_paused", "");
    const auto id = focus_db_.start_session(0, "break", std::clamp(minutes, 1, 60), false, th::laya::now_local());
    time_up_told_ = long_flow_told_ = false;
    focusTick();
    return id != 0;
}

void AppController::stopFocus() {
    speech_.stop();
    setSetting("focus_paused", "");
    if (auto r = focus_db_.running()) focus_db_.end_session(r->id, th::laya::now_local(), static_cast<int>(seconds_since(r->start) / 60));
    focusTick();
    refreshNow();
}

// Pause: the block ends here (so the time so far counts even if you never come back) and the
// clock's place is kept. Resume starts it again from that exact second: the new block's start is
// set back by the time already done, and the paused part is folded into it.
void AppController::pauseFocus() {
    const auto r = focus_db_.running();
    if (!r) return;
    speech_.stop();
    const qint64 el = seconds_since(r->start);
    focus_db_.end_session(r->id, th::laya::now_local(), static_cast<int>(el / 60));
    setSetting("focus_paused", QString("%1|%2|%3|%4|%5|%6").arg(r->id).arg(r->task_id).arg(q(r->kind))
                                   .arg(r->flow ? 1 : 0).arg(r->planned_min).arg(el));
    focusTick();
    refreshNow();
}

bool AppController::resumeFocus() {
    const QStringList p = setting("focus_paused").split('|');
    if (p.size() != 6 || focus_db_.running()) {
        setSetting("focus_paused", "");
        focusTick();
        return false;
    }
    const qint64 el = std::max<qint64>(0, p[5].toLongLong());
    const QString start = QDateTime::currentDateTime().addSecs(-el).toString("yyyy-MM-dd HH:mm:ss");
    const auto id = focus_db_.start_session(p[1].toLongLong(), s8(p[2]), std::clamp(p[4].toInt(), 1, 240), p[3] == "1", s8(start));
    if (id) focus_db_.delete_session(p[0].toLongLong());
    setSetting("focus_paused", "");
    time_up_told_ = el >= p[4].toInt() * 60LL;   // already past the end: no second "time's up"
    long_flow_told_ = el >= 90 * 60;
    focusTick();
    refreshNow();
    return id != 0;
}

void AppController::extendFocus(int minutes) {
    if (auto r = focus_db_.running()) {
        focus_db_.extend_session(r->id, minutes);
        time_up_told_ = false;
    }
    focusTick();
}

// ---------------------------------------------------------------- Now card

void AppController::refreshNow() {
    QVariantMap m;
    if (auto id = focus_db_.now_task(s8(today_iso())))
        if (auto t = planner_->task(*id)) {
            const auto plan = focus_db_.plan(*id);
            const auto steps = focus_db_.steps(*id);
            int done = 0;
            QVariantMap next;
            for (const auto& st : steps) {
                if (st.done) ++done;
                else if (next.isEmpty()) next = {{"id", static_cast<qint64>(st.id)}, {"title", q(st.title)}, {"minutes", st.minutes}};
            }
            m["id"] = static_cast<qint64>(t->id);
            m["title"] = q(t->title);
            m["firstStep"] = q(plan.first_step);
            m["step"] = next;
            m["stepsDone"] = done;
            m["stepsTotal"] = static_cast<int>(steps.size());
            m["estimateMin"] = plan.estimate_min;
            m["spentMin"] = focus_db_.minutes_spent(*id);
            const auto due = parse_local(t->due);
            m["due"] = due ? q(::th::tasks::friendly(*due, now_local_time())) : QString();
        }
    if (m != now_) {
        now_ = m;
        emit nowChanged();
    }
}

bool AppController::completeNow() {
    if (!now_.contains("id")) return false;
    const qint64 id = now_["id"].toLongLong();
    const QVariantMap step = now_["step"].toMap();
    if (!step.isEmpty()) {
        focus_db_.set_step_done(step["id"].toLongLong(), true);
        const bool last = now_["stepsDone"].toInt() + 1 >= now_["stepsTotal"].toInt();
        if (!last) {
            sounds_.chime(true);
            emit celebrate("Step done: " + step["title"].toString());
            pollRevision();
            return true;
        }
    }
    return setDone(id, true);
}

// ---------------------------------------------------------------- Top 3

QVariantList AppController::top3() {
    QVariantList out;
    const LocalTime now = now_local_time();
    for (auto id : focus_db_.top3(s8(today_iso()))) {
        auto t = planner_->task(id);
        if (!t) continue;
        const auto plan = focus_db_.plan(id);
        const auto steps = focus_db_.steps(id);
        int done = 0;
        QString next;
        for (const auto& st : steps) {
            if (st.done) ++done;
            else if (next.isEmpty()) next = q(st.title);
        }
        QVariantMap m;
        m["id"] = static_cast<qint64>(id);
        m["title"] = q(t->title);
        m["done"] = t->status == "done";
        m["priority"] = q(t->priority);
        const auto due = parse_local(t->due);
        m["due"] = due ? q(::th::tasks::friendly(*due, now)) : QString();
        m["overdue"] = due && t->status != "done" && (due->has_time() ? format_local(*due) < format_local(now) : due->date < now.date);
        m["estimateMin"] = plan.estimate_min;
        m["spentMin"] = focus_db_.minutes_spent(id);
        m["firstStep"] = q(plan.first_step);
        m["nextStep"] = next;
        m["stepsDone"] = done;
        m["stepsTotal"] = static_cast<int>(steps.size());
        out.push_back(m);
    }
    return out;
}

QVariantList AppController::top3Candidates() {
    const auto chosen = focus_db_.top3(s8(today_iso()));
    const LocalTime now = now_local_time();
    struct C {
        Task t;
        int rank;
    };
    std::vector<C> list;
    for (const auto& t : planner_->tasks(false)) {
        if (std::find(chosen.begin(), chosen.end(), t.id) != chosen.end()) continue;
        const auto due = parse_local(t.due);
        int rank = 5;
        if (due) {
            const long long days = (std::chrono::sys_days{due->date} - std::chrono::sys_days{now.date}).count();
            rank = days < 0 ? 0 : days == 0 ? 1 : days <= 2 ? 2 : 3;
        }
        if (t.priority == "high") rank = std::max(0, rank - 1);
        list.push_back({t, rank});
    }
    std::stable_sort(list.begin(), list.end(), [](const C& a, const C& b) {
        if (a.rank != b.rank) return a.rank < b.rank;
        return a.t.due < b.t.due;
    });
    QVariantList out;
    for (const auto& c : list) {
        QVariantMap m;
        m["id"] = static_cast<qint64>(c.t.id);
        m["title"] = q(c.t.title);
        const auto due = parse_local(c.t.due);
        m["due"] = due ? q(::th::tasks::friendly(*due, now)) : QString();
        m["overdue"] = c.rank == 0 && due;
        m["priority"] = q(c.t.priority);
        out.push_back(m);
    }
    return out;
}

bool AppController::addTop3(qint64 taskId) {
    const bool ok = focus_db_.add_top3(s8(today_iso()), taskId);
    if (!ok) emit toast("That task is already on today's list.");
    pollRevision();
    return ok;
}

bool AppController::removeTop3(qint64 taskId) {
    const bool ok = focus_db_.remove_top3(s8(today_iso()), taskId);
    pollRevision();
    return ok;
}

bool AppController::moveTop3(qint64 taskId, int index) {
    const bool ok = focus_db_.move_top3(s8(today_iso()), taskId, index);
    pollRevision();
    return ok;
}

// ---------------------------------------------------------------- task plan, steps, break it down

QVariantMap AppController::taskDetail(qint64 taskId) {
    QVariantMap m;
    auto t = planner_->task(taskId);
    if (!t) return m;
    const auto plan = focus_db_.plan(taskId);
    m["id"] = taskId;
    m["title"] = q(t->title);
    m["notes"] = q(t->notes);
    m["done"] = t->status == "done";
    m["estimateMin"] = plan.estimate_min;
    m["firstStep"] = q(plan.first_step);
    m["spentMin"] = focus_db_.minutes_spent(taskId);
    QVariantList steps;
    for (const auto& st : focus_db_.steps(taskId))
        steps.push_back(QVariantMap{{"id", static_cast<qint64>(st.id)}, {"title", q(st.title)}, {"minutes", st.minutes}, {"done", st.done}});
    m["steps"] = steps;
    return m;
}

bool AppController::savePlan(qint64 taskId, int estimateMin, const QString& firstStep) {
    const bool ok = focus_db_.set_plan(taskId, {estimateMin, s8(firstStep)});
    pollRevision();
    return ok;
}

bool AppController::saveSteps(qint64 taskId, const QVariantList& steps) {
    std::vector<th::focus::Step> v;
    for (const auto& x : steps) {
        const auto m = x.toMap();
        th::focus::Step st;
        st.title = s8(m["title"].toString());
        st.minutes = m.value("minutes", 10).toInt();
        st.done = m.value("done", false).toBool();
        v.push_back(st);
    }
    const bool ok = focus_db_.set_steps(taskId, v);
    pollRevision();
    return ok;
}

bool AppController::setStepDone(qint64 stepId, bool done) {
    const bool ok = focus_db_.set_step_done(stepId, done);
    if (ok && done) {
        sounds_.chime(true);
        emit celebrate("Step done");
    }
    pollRevision();
    return ok;
}

bool AppController::breakDown(qint64 taskId) {
    auto t = planner_->task(taskId);
    if (!t) return false;
    if (!listener_ || !ready_ || !listener_->run_llm([this, taskId, title = t->title, notes = t->notes](th::engine::Llm& llm, const std::function<void()>& between) {
            const auto r = th::focus::break_down(llm, title, notes, between);
            QVariantList steps;
            for (const auto& st : r.steps) steps.push_back(QVariantMap{{"title", q(st.title)}, {"minutes", st.minutes}, {"done", false}});
            const QString err = q(r.error);
            const int total = r.total_min;
            const bool ok = r.ok;
            QMetaObject::invokeMethod(this, [this, taskId, steps, total, ok, err] {
                if (ok) emit breakdownReady(taskId, steps, total);
                else emit breakdownFailed(taskId, err);
            }, Qt::QueuedConnection);
        })) {
        emit breakdownFailed(taskId, !opt_.load_engine ? "Laya isn't loaded (calendar and tasks only)." : ready_ ? "No language model in this profile." : "The models are still loading.");
        return false;
    }
    return true;
}

// ---------------------------------------------------------------- parking lot

bool AppController::park(const QString& text) {
    const bool ok = focus_db_.park(s8(text)) != 0;
    if (ok) emit toast("Parked. It'll be here when you're done.");
    pollRevision();
    return ok;
}

QVariantList AppController::parked() {
    QVariantList out;
    for (const auto& p : focus_db_.parked())
        out.push_back(QVariantMap{{"id", static_cast<qint64>(p.id)}, {"text", q(p.text)}, {"created", q(p.created.substr(0, 16))}});
    return out;
}

bool AppController::parkedToTask(qint64 id) {
    for (const auto& p : focus_db_.parked())
        if (p.id == id) {
            Task t;
            t.title = p.text;
            if (planner_->add_task(t) == 0) return false;
            focus_db_.set_parked(id, "tasked");
            emit toast("Moved to your tasks.");
            pollRevision();
            return true;
        }
    return false;
}

bool AppController::parkedDone(qint64 id) {
    const bool ok = focus_db_.set_parked(id, "done");
    pollRevision();
    return ok;
}

// ---------------------------------------------------------------- streak, estimates

QVariantMap AppController::streak() {
    const auto s = focus_db_.streak(s8(today_iso()));
    QString text;
    if (s.current == 0) text = s.best > 0 ? "Fresh start today. Your best run: " + QString::number(s.best) + " days." : "Finish a task or focus 5 minutes to start a streak.";
    else if (s.paused) text = QString::number(s.current) + "-day streak, on pause. Pick it back up today.";
    else text = QString::number(s.current) + "-day streak" + (s.today ? ", and today counts." : ". Keep it going today.");
    return {{"current", s.current}, {"best", s.best}, {"paused", s.paused}, {"thisWeek", s.this_week}, {"today", s.today}, {"text", text}};
}

QString AppController::estimateHint() {
    const auto h = focus_db_.estimate_hint();
    if (h.samples < 3) return "Add estimates and use Focus Time; after 3 finished tasks you'll see how your guesses compare.";
    if (h.ratio >= 0.9 && h.ratio <= 1.1) return "Your estimates are spot on (" + QString::number(h.samples) + " tasks).";
    return "You usually take " + QString::number(h.ratio, 'f', 1) + "× your estimate (" + QString::number(h.samples) + " tasks)." +
           (h.ratio > 1.1 ? " Plan for that." : "");
}

// ---------------------------------------------------------------- transitions

void AppController::checkTransitions() {
    if (focus_db_.setting("transitions", "on") != "on") {
        if (!transition_.isEmpty()) {
            transition_.clear();
            emit nowChanged();
        }
        return;
    }
    const LocalTime now = now_local_time();
    QString line;
    for (const auto& o : planner_->occurrences(now.date, now.date)) {
        if (!o.start.has_time()) continue;
        const long long mins = minutes_between(now, o.start);
        if (mins < 0 || mins > 10) continue;
        const std::string key = "transition:" + std::to_string(o.event.id) + ":" + format_local(o.start) + ":";
        const QString title = q(o.event.title);
        if (mins <= 2) {
            if (focus_db_.once(key + "2")) {
                sounds_.chime(true);
                emit toast(title + (mins == 0 ? " starts now." : " starts in " + QString::number(mins) + " min."));
                if (toasts_ok_) {
                    std::string e;
                    toaster_.show({key + "2", s8(title), mins == 0 ? "Starting now" : "Starts in " + std::to_string(mins) + " minutes", false, false}, e);
                }
            }
        } else if (focus_db_.once(key + "10")) {
            // The 10-minute reminder already rings for events that have one; don't double it.
            bool has10 = false;
            for (const auto& r : planner_->reminders(o.event.id)) has10 = has10 || r.offset_min == 10;
            if (!has10 && toasts_ok_) {
                std::string e;
                toaster_.show({key + "10", s8(title), "In " + std::to_string(mins) + " minutes. Start wrapping up.", false, false}, e);
            }
        }
        if (line.isEmpty())
            line = mins == 0 ? title + " starts now" : "Next: " + title + " in " + QString::number(mins) + " min. Start wrapping up.";
    }
    if (line != transition_) {
        transition_ = line;
        emit nowChanged();
    }
}

// ---------------------------------------------------------------- settings and sound

QString AppController::setting(const QString& key, const QString& fallback) { return q(focus_db_.setting(s8(key), s8(fallback))); }

bool AppController::setSetting(const QString& key, const QString& value) {
    const bool ok = focus_db_.set_setting(s8(key), s8(value));
    if (key == "mic_id" || key == "speaker_id" || key == "them_app") {
        if (listening_) emit toast("Audio change saved. Stop and Start listening to use it.");
    }
    return ok;
}

void AppController::setAmbient(bool on) {
    sounds_.set_ambient(on);
    focus_db_.set_setting("ambient", on ? "on" : "off");
    emit focusChanged();
}

QVariantMap AppController::audioDevices() {
    auto wide_q = [](const std::wstring& w) { return QString::fromStdWString(w); };
    QVariantList mics, speakers, apps;
    for (const auto& d : th::audio::list_capture_devices()) {
        std::wstring n = d.name;
        for (auto& c : n) c = static_cast<wchar_t>(towlower(c));
        const bool virt = n.find(L"broadcast") != std::wstring::npos || n.find(L"virtual") != std::wstring::npos;
        mics.push_back(QVariantMap{{"id", wide_q(d.id)}, {"name", wide_q(d.name)}, {"isDefault", d.is_default}, {"virtual", virt}});
    }
    for (const auto& d : th::audio::list_render_devices())
        speakers.push_back(QVariantMap{{"id", wide_q(d.id)}, {"name", wide_q(d.name)}, {"isDefault", d.is_default}});
    QStringList seen;
    for (const auto& a : th::audio::list_audio_apps()) {
        const QString exe = wide_q(a.exe);
        if (exe.isEmpty() || seen.contains(exe, Qt::CaseInsensitive)) continue;
        seen << exe;
        apps.push_back(QVariantMap{{"exe", exe}, {"active", a.active}});
    }
    return {{"mics", mics}, {"speakers", speakers}, {"apps", apps}};
}

void AppController::rememberForeground() { saved_foreground_ = GetForegroundWindow(); }

void AppController::restoreForeground() {
    if (saved_foreground_ && IsWindow(static_cast<HWND>(saved_foreground_))) SetForegroundWindow(static_cast<HWND>(saved_foreground_));
    saved_foreground_ = nullptr;
}

// ---------------------------------------------------------------- Brave extension (Phase 6)

namespace {
QString host_exe() { return QDir(QCoreApplication::applicationDirPath()).filePath("th_native_host.exe"); }
QString extension_dir() {
    return QDir::toNativeSeparators(QString::fromStdWString((th::laya::app_paths().project / "extension" / "brave").wstring()));
}
}  // namespace

void AppController::handleBridgeRequests() {
    const std::string req = focus_db_.setting("listen_request");
    if (req.empty()) return;
    focus_db_.set_setting("listen_request", "");
    if (req == "stop") {
        stop();
    } else if (req.rfind("start:", 0) == 0) {
        if (listening_) stop();
        listen_app_once_ = req.substr(6);
        emit toast("Brave asked to listen to its tab. Listening to " + q(listen_app_once_) + " only.");
        if (ready_) start();
        else emit toast("The models are still loading; press Start when ready.");
    }
}

QVariantMap AppController::braveInfo() {
    HKEY h;
    bool registered = false;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\BraveSoftware\\Brave-Browser\\NativeMessagingHosts\\com.taskhearing.bridge", 0,
                      KEY_READ, &h) == ERROR_SUCCESS) {
        registered = true;
        RegCloseKey(h);
    }
    return {{"registered", registered},
            {"hostFound", QFileInfo::exists(host_exe())},
            {"extensionDir", extension_dir()},
            {"extensionFound", QFileInfo::exists(QDir(extension_dir()).filePath("manifest.json"))},
            {"extensionId", "pincfjknfphfadpelhffbfidkaofnkgc"}};
}

QString AppController::registerBrave(bool on) {
    QProcess p;
    p.start(host_exe(), {on ? "--install" : "--uninstall"});
    if (!p.waitForFinished(10000)) return "The helper didn't answer: " + host_exe();
    const QString out = QString::fromLocal8Bit(p.readAllStandardOutput() + p.readAllStandardError()).trimmed();
    return p.exitCode() == 0 ? (on ? "Connected. Now load the extension in Brave (steps below)." : "Brave connection removed.") : out;
}

void AppController::openExtensionFolder() { QDesktopServices::openUrl(QUrl::fromLocalFile(extension_dir())); }

// ---------------------------------------------------------------- spoken reminder

QString AppController::reminderText() const {
    QString title = now_.value("title").toString();
    if (focus_.value("running").toBool() && focus_.value("kind").toString() == "focus") title = focus_.value("title").toString();
    if (title.isEmpty() || title == "Focus time") return "Stay with it. You are in a focus block.";
    QString t = "Still on: " + title + ".";
    const QVariantMap step = now_.value("step").toMap();
    if (!step.isEmpty() && now_.value("title").toString() == title) t += " Next step: " + step.value("title").toString() + ".";
    return t;
}

bool AppController::sayTask() {
    if (!speech_.available()) return false;
    const int rate = std::clamp(setting("say_task_rate", "0").toInt(), -5, 5);
    const int volume = std::clamp(setting("say_task_volume", "80").toInt(), 10, 100);
    if (listener_) listener_->app_speaking(true);
    th::pipeline::Listener* l = listener_.get();
    speech_.say(s8(reminderText()), rate, volume, [l] {
        if (l) l->app_speaking(false);
    });
    return true;
}
