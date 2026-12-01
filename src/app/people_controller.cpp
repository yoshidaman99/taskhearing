// AppController, part 6: People. Who said what among "Them": names you put on lines, voiceprints
// that let the app recognise a voice next time (Settings > People > Remember voices), and search
// over everything heard, by words and by who said them. Voiceprints are 256 numbers per person in
// the encrypted database; no audio is kept for this.

#include <QDate>
#include <QDateTime>
#include <QHash>
#include <map>

#include "controller.h"
#include "laya/store.h"

namespace {

QString q(const std::string& s) { return QString::fromStdString(s); }
std::string s8(const QString& s) { return s.trimmed().toStdString(); }

// "Today 14:03", "Yesterday 09:10", "Mon 24 Nov, 14:03", "24 Nov 2025, 14:03".
QString when_text(const std::string& at) {
    const QDateTime t = QDateTime::fromString(q(at), "yyyy-MM-dd HH:mm:ss");
    if (!t.isValid()) return q(at);
    const QDate today = QDate::currentDate();
    const QString hm = t.time().toString("HH:mm");
    if (t.date() == today) return "Today " + hm;
    if (t.date() == today.addDays(-1)) return "Yesterday " + hm;
    if (t.date().year() == today.year()) return t.date().toString("ddd d MMM") + ", " + hm;
    return t.date().toString("d MMM yyyy") + ", " + hm;
}

}  // namespace

std::map<std::int64_t, std::string> AppController::personNames() {
    std::map<std::int64_t, std::string> out;
    for (const auto& p : store_.people()) out[p.id] = p.name;
    return out;
}

QString AppController::speakerOf(const th::laya::Line& l, const std::map<std::int64_t, std::string>& names) const {
    if (l.source == "me") return "Me";
    if (l.person_id) {
        const auto it = names.find(l.person_id);
        if (it != names.end()) return q(it->second);
    }
    if (!l.voice_tag.empty()) return q(l.voice_tag);
    return "Them";
}

QVariantList AppController::people() {
    QVariantList out;
    for (const auto& p : store_.people())
        out.push_back(QVariantMap{{"id", static_cast<qint64>(p.id)}, {"name", q(p.name)}, {"samples", p.samples},
                                  {"lines", p.lines}, {"hasVoice", !p.voice.empty()}});
    return out;
}

bool AppController::rememberVoices() { return setting("remember_voices", "on") != "off"; }

bool AppController::voiceReady() const { return listener_ && listener_->voices_ready(); }

void AppController::setRememberVoices(bool on) {
    setSetting("remember_voices", on ? "on" : "off");
    if (listener_) listener_->set_voices(on);
    emit peopleChanged();
}

QStringList AppController::speakersOf(const QVariantList& lineIds) {
    QStringList out;
    const auto names = personNames();
    for (const auto& v : lineIds) {
        const auto l = store_.line(v.toLongLong());
        out << (l ? speakerOf(*l, names) : QString("Them"));
    }
    return out;
}

QVariantMap AppController::lineSpeaker(qint64 lineId) {
    const auto l = store_.line(lineId);
    if (!l) return {};
    const auto names = personNames();
    QString run_tag_count;
    int same_voice = 0, run_them = 0;
    if (!l->session.empty()) {
        run_them = static_cast<int>(store_.run_lines(l->session, "").size());
        if (!l->voice_tag.empty()) same_voice = static_cast<int>(store_.run_lines(l->session, l->voice_tag).size());
    }
    return {{"id", lineId},
            {"speaker", speakerOf(*l, names)},
            {"personId", static_cast<qint64>(l->person_id)},
            {"tag", q(l->voice_tag)},
            {"sameVoice", same_voice},    // lines with this unnamed voice in the run
            {"runThem", run_them},        // every "Them" line in the run
            {"hasVoice", !store_.line_voice(lineId).empty()}};
}

// Puts `name` on a "Them" line. scope: "line" = just this one; "voice" = every line of the run with
// the same unnamed voice ("Speaker 2"); "run" = every "Them" line of the run (a one-to-one call).
// With Remember voices on, their voice is learned from those lines so it is recognised next time.
QVariantMap AppController::nameSpeaker(qint64 lineId, const QString& name, const QString& scope) {
    QVariantMap r{{"ok", false}, {"count", 0}};
    const auto l = store_.line(lineId);
    if (!l || l->source != "them") {
        r["error"] = "Only lines from Them can be named.";
        return r;
    }
    const std::string who = s8(name);
    std::vector<std::int64_t> ids{lineId};
    if (scope == "voice" && !l->voice_tag.empty()) ids = store_.run_lines(l->session, l->voice_tag);
    else if (scope == "run") ids = store_.run_lines(l->session, "");
    if (ids.empty()) ids.push_back(lineId);

    std::int64_t pid = 0;
    if (!who.empty()) {
        pid = store_.person_id(who, true);
        if (!pid) {
            r["error"] = "Couldn't save that name.";
            return r;
        }
    }
    int learned = 0;
    for (const auto id : ids) {
        store_.set_line_person(id, pid);
        // Learn at most 30 samples per naming: plenty for a stable voiceprint.
        if (pid && rememberVoices() && learned < 30) {
            const auto v = store_.line_voice(id);
            if (!v.empty() && store_.add_voice(pid, v)) ++learned;
        }
    }
    r["ok"] = true;
    r["count"] = static_cast<int>(ids.size());
    r["learned"] = learned;
    r["personId"] = static_cast<qint64>(pid);
    r["name"] = who.empty() ? QString("Them") : q(who);
    emit peopleChanged();
    emit meetingsChanged();
    return r;
}

QString AppController::renamePerson(qint64 id, const QString& name) {
    const std::string n = s8(name);
    if (n.empty()) return "Type a name.";
    const std::int64_t other = store_.person_id(n, false);
    if (other && other != id) return "Someone is already called " + q(n) + ".";
    if (!store_.rename_person(id, n)) return "Couldn't rename.";
    emit peopleChanged();
    emit meetingsChanged();
    return {};
}

bool AppController::deletePerson(qint64 id) {
    const bool ok = store_.delete_person(id);
    emit peopleChanged();
    emit meetingsChanged();
    return ok;
}

bool AppController::forgetVoice(qint64 id) {
    const bool ok = store_.forget_voice(id);
    emit peopleChanged();
    return ok;
}

// Live search: words (any part of a line) and who said them. personId -1 = anyone, 0 = me.
QVariantList AppController::searchLines(const QString& words, qint64 personId) {
    QVariantList out;
    const std::string w = s8(words);
    if (w.empty() && personId < 0) return out;
    const auto names = personNames();
    QHash<QString, QString> meeting_titles;
    for (const auto& f : store_.search_lines(w, personId, 200)) {
        const auto& l = f.line;
        const QString sid = q(l.session);
        if (!meeting_titles.contains(sid)) {
            const auto m = store_.meeting(l.session);
            meeting_titles[sid] = m ? (m->title.empty() ? QString("Meeting") : q(m->title)) : QString();
        }
        out.push_back(QVariantMap{{"id", static_cast<qint64>(l.id)},
                                  {"source", q(l.source)},
                                  {"speaker", speakerOf(l, names)},
                                  {"text", q(l.status == "fixed" ? l.fixed : (l.clean.empty() ? l.raw : l.clean))},
                                  {"when", when_text(l.at)},
                                  {"session", sid},
                                  {"meeting", meeting_titles[sid]}});
    }
    return out;
}

QVariantList AppController::linesAround(qint64 lineId) {
    QVariantList out;
    const auto names = personNames();
    for (const auto& l : store_.lines_around(lineId, 3, 3))
        out.push_back(QVariantMap{{"id", static_cast<qint64>(l.id)},
                                  {"source", q(l.source)},
                                  {"speaker", speakerOf(l, names)},
                                  {"text", q(l.status == "fixed" ? l.fixed : (l.clean.empty() ? l.raw : l.clean))},
                                  {"when", when_text(l.at)},
                                  {"hit", static_cast<qint64>(l.id) == lineId}});
    return out;
}
