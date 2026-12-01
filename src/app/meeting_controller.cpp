// AppController, part 5: Meetings. Every listening run is a meeting: its transcript ("Me" and
// "Them"), the tasks found in it, your own notes, and a summary Laya writes on request (title,
// a few sentences, key points). Everything stays in the encrypted database on this computer.

#include <QDateTime>
#include <QLocale>

#include "controller.h"
#include "focus/summary.h"
#include "laya/store.h"

using namespace th::tasks;

namespace {

QString q(const std::string& s) { return QString::fromStdString(s); }
std::string s8(const QString& s) { return s.trimmed().toStdString(); }

QString length_text(double seconds) {
    const int m = static_cast<int>(seconds / 60 + 0.5);
    if (m < 1) return "under a minute";
    if (m < 60) return QString("%1 min").arg(m);
    return QString("%1 h %2 min").arg(m / 60).arg(m % 60);
}

QStringList split_points(const std::string& points) {
    QStringList out;
    for (const auto& p : q(points).split('\n', Qt::SkipEmptyParts))
        if (!p.trimmed().isEmpty()) out << p.trimmed();
    return out;
}

}  // namespace

QVariantMap AppController::meetingMap(const th::laya::Meeting& m) const {
    QVariantMap v;
    const QDateTime at = QDateTime::fromString(q(m.started), "yyyy-MM-dd HH:mm:ss");
    v["session"] = q(m.session);
    v["started"] = q(m.started);
    v["day"] = at.isValid() ? at.date().toString(Qt::ISODate) : q(m.started.substr(0, 10));
    v["when"] = at.isValid() ? QLocale().toString(at, "ddd d MMM, HH:mm")
                             : q(m.started);
    // A running meeting: how long since it started (so far), not up to its last line.
    v["length"] = m.running && at.isValid() ? "recording for " + length_text(at.secsTo(QDateTime::currentDateTime()))
                                            : length_text(m.seconds);
    v["lines"] = m.lines;
    v["me"] = m.me;
    v["them"] = m.them;
    v["title"] = q(m.title);
    v["summary"] = q(m.summary);
    v["points"] = split_points(m.points);
    v["notes"] = q(m.notes);
    v["people"] = q(m.people);
    v["running"] = m.running;
    v["live"] = m.running;   // still recording (the list shows a red dot)
    v["audio"] = m.running && listening_;
    v["startedIso"] = at.isValid() ? at.toString(Qt::ISODate) : QString();
    {
        const QDateTime end = QDateTime::fromString(q(m.ended), "yyyy-MM-dd HH:mm:ss");
        v["startText"] = at.isValid() ? at.toString("yyyy-MM-dd HH:mm") : QString();
        v["endText"] = end.isValid() ? end.toString("yyyy-MM-dd HH:mm") : QString();
    }
    v["busy"] = summarizing_.contains(q(m.session));
    return v;
}

QVariantList AppController::meetings(const QString& search) {
    QVariantList out;
    const QString needle = search.trimmed();
    for (const auto& m : store_.meetings(300)) {
        if (!needle.isEmpty()) {
            bool hit = q(m.title).contains(needle, Qt::CaseInsensitive) || q(m.summary).contains(needle, Qt::CaseInsensitive) ||
                       q(m.notes).contains(needle, Qt::CaseInsensitive) || q(m.points).contains(needle, Qt::CaseInsensitive);
            if (!hit)
                for (const auto& l : store_.session_lines(m.session)) {
                    const std::string& t = l.status == "fixed" ? l.fixed : (l.clean.empty() ? l.raw : l.clean);
                    if (q(t).contains(needle, Qt::CaseInsensitive)) { hit = true; break; }
                }
            if (!hit) continue;
        }
        out.push_back(meetingMap(m));
    }
    return out;
}

QVariantMap AppController::meeting(const QString& session) {
    const auto m = store_.meeting(s8(session));
    if (!m) return {};
    QVariantMap v = meetingMap(*m);

    QVariantList lines;
    const auto names = personNames();
    for (const auto& l : store_.session_lines(m->session)) {
        QVariantMap x;
        x["id"] = static_cast<qint64>(l.id);
        x["who"] = l.source == "me" ? "me" : "them";
        x["speaker"] = speakerOf(l, names);
        x["text"] = q(l.status == "fixed" ? l.fixed : (l.clean.empty() ? l.raw : l.clean));
        const int s = static_cast<int>(l.start_s);
        x["at"] = QString("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QChar('0'));
        lines.push_back(x);
    }
    v["transcript"] = lines;

    // Tasks found in this meeting: ones you kept and ones still waiting in the Task Inbox.
    QVariantList tasks;
    for (const auto& t : planner_->tasks(true))
        if (t.session == m->session)
            tasks.push_back(QVariantMap{{"id", static_cast<qint64>(t.id)}, {"title", q(t.title)},
                                        {"state", t.status == "done" ? "done" : "task"}});
    for (const auto& g : planner_->suggestions())
        if (g.session == m->session)
            tasks.push_back(QVariantMap{{"id", static_cast<qint64>(g.id)}, {"title", q(g.title)}, {"state", "inbox"}});
    v["tasks"] = tasks;
    return v;
}

namespace {
std::string summary_block(const std::string& summary, const std::string& points) {
    std::string t = summary;
    for (const auto& p : split_points(points)) t += "\n- " + s8(p);
    return t;
}
}  // namespace

bool AppController::saveMeeting(const QString& session, const QString& title, const QString& summary,
                                const QStringList& points, const QString& notes, const QString& people) {
    th::laya::Meeting m;
    m.session = s8(session);
    if (m.session.empty()) return false;
    m.people = s8(people);
    m.title = s8(title);
    m.summary = s8(summary);
    QStringList kept;
    for (const auto& p : points)
        if (!p.trimmed().isEmpty()) kept << p.trimmed();
    m.points = s8(kept.join('\n'));
    m.notes = notes.toStdString();
    // You changed the summary: keep "Laya wrote / you made it" as a lesson for the next ones.
    if (const auto old = store_.meeting(m.session); old && (!old->summary.empty() || !old->points.empty())) {
        const std::string before = summary_block(old->summary, old->points), after = summary_block(m.summary, m.points);
        if (before != after && !after.empty()) store_.add_summary_lesson(m.session, before, after);
    }
    const bool ok = store_.save_meeting(m);
    if (ok) {
        emit meetingsChanged();
        // The recording meeting's title shows in its badges (top bar, Now card, mini clock).
        if (const auto r = store_.running_meeting(); r && r->session == m.session) emit meetingStateChanged();
    }
    return ok;
}

QVariantMap AppController::runningMeeting() {
    const auto m = store_.running_meeting();
    if (!m) return {};
    meeting_run_ = m->session;
    const QDateTime at = QDateTime::fromString(q(m->started), "yyyy-MM-dd HH:mm:ss");
    return QVariantMap{{"session", q(m->session)}, {"title", q(m->title)},
                       {"started", at.toString(Qt::ISODate)}, {"audio", listening_}};
}

QString AppController::startMeeting(const QString& title) {
    if (const auto m = store_.running_meeting()) return q(m->session);   // one at a time
    const std::string id = th::laya::now_local();
    if (!store_.start_meeting(id, s8(title))) {
        emit toast("Couldn't start the meeting: " + q(store_.last_error()));
        return {};
    }
    meeting_run_ = id;
    meeting_started_listening_ = false;
    if (listener_ && ready_) {
        if (listening_) {
            listener_->set_session(id);   // lines from now on belong to the meeting
        } else {
            start();                      // picks up the running meeting's id
            meeting_started_listening_ = listening_;
        }
        emit toast("Meeting started. Everything heard until “End meeting” goes into it.");
    } else {
        emit toast("Meeting started. Laya isn't loaded (calendar and tasks only), so it keeps your notes and its times.");
    }
    emit meetingStateChanged();
    emit meetingsChanged();
    return q(id);
}

void AppController::endMeeting() {
    const auto m = store_.running_meeting();
    if (!m) return;
    store_.end_meeting(m->session, th::laya::now_local());
    meeting_run_.clear();
    if (listener_ && listening_) {
        if (meeting_started_listening_) stop();                  // it was off before the meeting
        else listener_->set_session(th::laya::now_local());      // back to all-day listening
    }
    meeting_started_listening_ = false;
    emit meetingStateChanged();
    emit meetingsChanged();
    emit toast("Meeting ended and saved in Meetings.");
}

QString AppController::setMeetingTimes(const QString& session, const QString& started, const QString& ended) {
    const auto m = store_.meeting(s8(session));
    if (!m) return "That meeting is gone.";
    const QDateTime a = QDateTime::fromString(started.trimmed(), "yyyy-MM-dd HH:mm");
    if (!a.isValid()) return "Type the start as 2026-11-26 10:00.";
    // Times are typed to the minute, so "now" counts until the end of this minute.
    const QDateTime now = QDateTime::currentDateTime().addSecs(60);
    if (a > now) return "The start is later than now. A meeting can't start in the future.";
    QDateTime b;
    if (!m->running) {
        b = QDateTime::fromString(ended.trimmed(), "yyyy-MM-dd HH:mm");
        if (!b.isValid()) return "Type the end as 2026-11-26 11:00.";
        if (b <= a) return "The meeting ends before it starts. Check the end time.";
        if (b > now) return "The end is later than now. A meeting that is over can't end in the future.";
    }
    const std::string s = s8(a.toString("yyyy-MM-dd HH:mm:00"));
    const std::string e = m->running ? std::string() : s8(b.toString("yyyy-MM-dd HH:mm:00"));
    if (!store_.set_meeting_times(m->session, s, e)) return "Couldn't save the times.";
    emit meetingsChanged();
    emit meetingStateChanged();
    return {};
}

bool AppController::deleteMeeting(const QString& session) {
    if (const auto m = store_.meeting(s8(session)); m && m->running) return false;  // end it first
    const bool ok = store_.delete_meeting(s8(session));
    if (ok) emit meetingsChanged();
    return ok;
}

QString AppController::meetingText(const QString& session) {
    const QVariantMap m = meeting(session);
    if (m.isEmpty()) return {};
    QString t = (m["title"].toString().isEmpty() ? QString("Meeting") : m["title"].toString()) + "\n" + m["when"].toString() +
                ", " + m["length"].toString() + "\n\n";
    if (!m["summary"].toString().isEmpty()) t += m["summary"].toString() + "\n\n";
    const QStringList pts = m["points"].toStringList();
    if (!pts.isEmpty()) {
        t += "Key points\n";
        for (const auto& p : pts) t += "- " + p + "\n";
        t += "\n";
    }
    if (!m["notes"].toString().trimmed().isEmpty()) t += "My notes\n" + m["notes"].toString().trimmed() + "\n\n";
    const QVariantList tasks = m["tasks"].toList();
    if (!tasks.isEmpty()) {
        t += "Tasks\n";
        for (const auto& x : tasks) t += "- " + x.toMap()["title"].toString() + "\n";
        t += "\n";
    }
    t += "Transcript\n";
    for (const auto& x : m["transcript"].toList()) {
        const QVariantMap l = x.toMap();
        t += "[" + l["at"].toString() + "] " + l["speaker"].toString() + ": " + l["text"].toString() + "\n";
    }
    return t;
}

bool AppController::summarizeMeeting(const QString& session) {
    const std::string sid = s8(session);
    if (summarizing_.contains(session)) return true;
    std::vector<th::focus::SaidLine> said;
    const auto names = personNames();
    for (const auto& l : store_.session_lines(sid)) {
        const std::string& t = l.status == "fixed" ? l.fixed : (l.clean.empty() ? l.raw : l.clean);
        const std::string who = l.source == "me" ? std::string() : speakerOf(l, names).toStdString();
        if (!t.empty()) said.push_back({l.source == "me" ? "me" : "them", t, who == "Them" ? std::string() : who});
    }
    if (said.empty()) {
        emit meetingSummaryFailed(session, "Nothing was said in this meeting yet.");
        return false;
    }
    th::focus::SummaryGuide guide;
    guide.people = s8(setting("summary_people"));
    guide.focus = s8(setting("summary_focus"));
    if (const auto m = store_.meeting(sid)) guide.attendees = m->people;
    guide.examples = store_.summary_lessons(2);
    summarizing_.insert(session);
    emit meetingsChanged();
    const bool queued = listener_ && ready_ &&
        listener_->run_llm([this, session, said = std::move(said), guide](th::engine::Llm& llm, const std::function<void()>& between) {
            const auto r = th::focus::summarize_meeting(llm, said, guide, between);
            QStringList pts;
            for (const auto& p : r.points) pts << q(p);
            const QString title = q(r.title), summary = q(r.summary), err = q(r.error);
            const bool ok = r.ok;
            QMetaObject::invokeMethod(this, [this, session, title, summary, pts, ok, err] {
                summarizing_.remove(session);
                if (!ok) {
                    emit meetingsChanged();
                    emit meetingSummaryFailed(session, err);
                    return;
                }
                // Laya's new version (not a lesson). Your notes, people and a title you typed stay.
                th::laya::Meeting m;
                if (auto old = store_.meeting(s8(session))) m = *old;
                m.session = s8(session);
                if (m.title.empty()) m.title = s8(title);
                m.summary = s8(summary);
                m.points = s8(pts.join('\n'));
                store_.save_meeting(m);
                emit meetingsChanged();
                emit meetingSummaryReady(session);
            }, Qt::QueuedConnection);
        });
    if (!queued) {
        summarizing_.remove(session);
        emit meetingsChanged();
        emit meetingSummaryFailed(session, !opt_.load_engine ? "Laya isn't loaded (calendar and tasks only)." : ready_ ? "No language model in this profile." : "The models are still loading.");
        return false;
    }
    return true;
}

QVariantMap AppController::summaryFocus() {
    return {{"people", setting("summary_people")}, {"focus", setting("summary_focus")},
            {"lessons", store_.summary_lesson_count()}};
}

bool AppController::setSummaryFocus(const QString& people, const QString& focus) {
    const bool ok = setSetting("summary_people", people.trimmed()) && setSetting("summary_focus", focus.trimmed());
    if (ok) emit meetingsChanged();
    return ok;
}
