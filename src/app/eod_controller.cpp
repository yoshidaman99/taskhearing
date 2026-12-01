// AppController, part 7: End of day. At the time set in Settings (default 17:30) and from "End of
// day" on Today: what you finished (with the focus time each took), what you added, focus time,
// meetings, how much was heard, and today's tasks still open (Tomorrow / Drop). Laya writes a
// few sentences when it is loaded; otherwise they come from the numbers. Saved per day.

#include <QDate>
#include <QDateTime>
#include <QLocale>
#include <QTimer>

#include "controller.h"
#include "focus/eod.h"
#include "focus/summary.h"
#include "laya/store.h"

namespace {

QString q(const std::string& s) { return QString::fromStdString(s); }
std::string s8(const QString& s) { return s.trimmed().toStdString(); }

QVariantList task_list(const std::vector<th::focus::EodTask>& v) {
    QVariantList out;
    for (const auto& t : v)
        out.push_back(QVariantMap{{"id", static_cast<qint64>(t.id)},
                                  {"title", q(t.title)},
                                  {"done", t.done},
                                  {"focusMin", t.focus_min},
                                  {"estimateMin", t.estimate_min},
                                  {"focusText", t.focus_min ? q(th::focus::minutes_words(t.focus_min)) : QString()},
                                  {"estimateText", t.estimate_min ? q(th::focus::minutes_words(t.estimate_min)) : QString()}});
    return out;
}

}  // namespace

th::focus::EodReport AppController::eodReport(const QString& day) {
    const std::string date = s8(day);
    auto r = th::focus::build_eod(focus_db_, *planner_, date, th::laya::now_local());
    for (const auto& m : store_.meetings(300)) {
        if (m.started.compare(0, 10, date) != 0) continue;
        int minutes = static_cast<int>(m.seconds / 60 + 0.5);
        if (m.running) {
            const QDateTime at = QDateTime::fromString(q(m.started), "yyyy-MM-dd HH:mm:ss");
            if (at.isValid()) minutes = static_cast<int>(at.secsTo(QDateTime::currentDateTime()) / 60);
        }
        r.meetings.push_back({m.title, minutes});
    }
    const auto heard = store_.day_heard(date);
    r.heard_lines = heard.lines;
    r.listened_min = static_cast<int>(heard.seconds / 60 + 0.5);
    return r;
}

QVariantMap AppController::endOfDay(const QString& day) {
    const QString date = day.isEmpty() ? QDate::currentDate().toString(Qt::ISODate) : day;
    const auto r = eodReport(date);
    const QDate d = QDate::fromString(date, Qt::ISODate);
    QVariantMap m;
    m["date"] = date;
    m["isToday"] = d == QDate::currentDate();
    m["dayText"] = d == QDate::currentDate() ? "Today, " + QLocale().toString(d, "dddd d MMMM") : QLocale().toString(d, "dddd d MMMM");
    const QString laya = setting("eod_summary_" + date);
    const bool yours = !laya.isEmpty() && setting("eod_source_" + date) == "you";
    m["summary"] = laya.isEmpty() ? q(th::focus::eod_summary(r)) : laya;
    m["byLaya"] = !laya.isEmpty() && !yours;
    m["byYou"] = yours;
    m["writing"] = eod_writing_.contains(date);
    m["finished"] = task_list(r.finished);
    m["created"] = task_list(r.created);
    m["openTop3"] = task_list(r.open_top3);
    m["focusMin"] = r.focus_min;
    m["focusText"] = q(th::focus::minutes_words(r.focus_min));
    m["blocks"] = r.blocks;
    QVariantList meetings;
    int meeting_min = 0;
    for (const auto& x : r.meetings) {
        meetings.push_back(QVariantMap{{"title", x.title.empty() ? QString("Meeting") : q(x.title)},
                                       {"lengthText", q(th::focus::minutes_words(x.minutes))}});
        meeting_min += x.minutes;
    }
    m["meetings"] = meetings;
    m["meetingText"] = q(th::focus::minutes_words(meeting_min));
    m["heardLines"] = r.heard_lines;
    m["listenedText"] = q(th::focus::minutes_words(r.listened_min));
    m["parked"] = r.parked_open;
    m["empty"] = r.empty();
    m["seen"] = setting("eod_seen_" + date) == "1";
    return m;
}

bool AppController::writeDaySummary(const QString& day) {
    const QString date = day.isEmpty() ? QDate::currentDate().toString(Qt::ISODate) : day;
    if (eod_writing_.contains(date)) return true;
    const auto r = eodReport(date);
    if (r.empty()) return false;
    const std::string facts = th::focus::eod_facts(r);
    eod_writing_.insert(date);
    const bool queued = listener_ && ready_ &&
        listener_->run_llm([this, date, facts](th::engine::Llm& llm, const std::function<void()>& between) {
            std::string err;
            const std::string text = th::focus::summarize_day(llm, facts, err, between);
            const QString t = q(text), e = q(err);
            QMetaObject::invokeMethod(this, [this, date, t, e] {
                eod_writing_.remove(date);
                if (!t.isEmpty()) {
                    setSetting("eod_summary_" + date, t);
                    setSetting("eod_source_" + date, "laya");
                }
                emit eodChanged(date);
                if (t.isEmpty()) emit toast("Laya couldn't write the day's summary (" + e + "). The one from the numbers stays.");
            }, Qt::QueuedConnection);
        });
    if (!queued) eod_writing_.remove(date);
    emit eodChanged(date);
    return queued;
}

// Your own note on the day. Saved as typed; an empty note goes back to the one from the records.
void AppController::saveDaySummary(const QString& day, const QString& text) {
    const QString date = day.isEmpty() ? QDate::currentDate().toString(Qt::ISODate) : day;
    const QString t = text.trimmed();
    setSetting("eod_summary_" + date, t);
    setSetting("eod_source_" + date, t.isEmpty() ? QString() : QString("you"));
    emit eodChanged(date);
}

// Laya fixes the grammar of the text you are editing. Nothing is saved: the fixed text comes back
// in eodGrammarFixed for you to look at, keep editing, and save.
bool AppController::fixDayGrammar(const QString& day, const QString& text) {
    const QString date = day.isEmpty() ? QDate::currentDate().toString(Qt::ISODate) : day;
    const std::string in = s8(text);
    const bool queued = listener_ && ready_ && !text.trimmed().isEmpty() &&
        listener_->run_llm([this, date, in](th::engine::Llm& llm, const std::function<void()>& between) {
            std::string err;
            const std::string out = th::focus::fix_grammar(llm, in, err, between);
            const QString t = q(out), e = q(err);
            QMetaObject::invokeMethod(this, [this, date, t, e] { emit eodGrammarFixed(date, t, e); },
                                      Qt::QueuedConnection);
        });
    return queued;
}

QString AppController::eodText(const QString& day) {
    const QVariantMap m = endOfDay(day);
    return q(th::focus::eod_text(eodReport(m["date"].toString()), s8(m["summary"].toString())));
}

// "Tomorrow": the task goes onto tomorrow's list and leaves today's.
QString AppController::eodTomorrow(qint64 taskId, const QString& day) {
    const QDate d = day.isEmpty() ? QDate::currentDate() : QDate::fromString(day, Qt::ISODate);
    const QDate next = std::max(d.addDays(1), QDate::currentDate().addDays(d == QDate::currentDate() ? 1 : 0));
    const std::string tomorrow = s8(next.toString(Qt::ISODate));
    focus_db_.add_top3(tomorrow, taskId);   // already there is fine too
    focus_db_.remove_top3(s8(d.toString(Qt::ISODate)), taskId);
    pollRevision();
    refreshNow();
    emit eodChanged(d.toString(Qt::ISODate));
    return {};
}

bool AppController::eodDrop(qint64 taskId, const QString& day) {
    const QDate d = day.isEmpty() ? QDate::currentDate() : QDate::fromString(day, Qt::ISODate);
    const bool ok = focus_db_.remove_top3(s8(d.toString(Qt::ISODate)), taskId);
    pollRevision();
    refreshNow();
    emit eodChanged(d.toString(Qt::ISODate));
    return ok;
}

void AppController::eodDone(const QString& day) {
    const QString date = day.isEmpty() ? QDate::currentDate().toString(Qt::ISODate) : day;
    setSetting("eod_seen_" + date, "1");
}

// Every 30 s: is it the end-of-day time (Settings, "off" = never)? Once per day. At start-up, a
// day you didn't close (the app was off at that time) opens the next morning.
void AppController::initEod() {
    connect(&eod_timer_, &QTimer::timeout, this, &AppController::checkEod);
    eod_timer_.start(30 * 1000);
    QTimer::singleShot(4000, this, [this] {
        const QString when = setting("eod_time", "17:30");
        if (when == "off") return;
        const QString yesterday = QDate::currentDate().addDays(-1).toString(Qt::ISODate);
        if (setting("eod_seen_" + yesterday) == "1") return;
        if (!focus_db_.once(s8("eod_missed:" + yesterday))) return;   // asked once, even if you close it
        if (eodReport(yesterday).empty()) return;
        emit eodDue(yesterday);
    });
}

void AppController::checkEod() {
    const QString when = setting("eod_time", "17:30");
    if (when == "off") return;
    const QTime t = QTime::fromString(when, "HH:mm");
    if (!t.isValid() || QTime::currentTime() < t) return;
    const QString today = QDate::currentDate().toString(Qt::ISODate);
    if (setting("eod_seen_" + today) == "1") return;
    if (!focus_db_.once(s8("eod_due:" + today))) return;
    emit eodDue(today);
    if (ready_ && setting("eod_source_" + today) != "you") writeDaySummary(today);   // never over yours
}
