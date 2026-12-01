#include "controller.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmsystem.h>
#include <psapi.h>

#include <QClipboard>
#include <QCoreApplication>
#include <QDir>
#include <QGuiApplication>
#include <QSettings>

#include <QDate>
#include <QFile>
#include <QSystemTrayIcon>
#include <QUrl>
#include <QVariantMap>

#include <QDateTime>
#include <QLocale>
#include <QScreen>
#include <QCursor>
#include <algorithm>
#include <QTimeZone>

#include <cstdio>
#include <mutex>
#include <share.h>
#include <thread>

#include "gcal/gcal.h"
#include "laya/app_setup.h"
#include "laya/db.h"
#include "laya/text.h"
#include "tasks/recurrence.h"

using namespace th::tasks;
using namespace std::chrono;

namespace {

QString q(const std::string& s) { return QString::fromStdString(s); }
std::string s8(const QString& s) { return s.trimmed().toStdString(); }

QString two(int n) { return QString::number(n).rightJustified(2, QLatin1Char('0')); }

QString time_of(const LocalTime& t) { return t.has_time() ? two(t.minute / 60) + ":" + two(t.minute % 60) : QString(); }

year_month_day ymd(const QDate& d) {
    return year{d.year()} / month{static_cast<unsigned>(d.month())} / day{static_cast<unsigned>(d.day())};
}

QDate qdate(const year_month_day& d) {
    return QDate(static_cast<int>(d.year()), static_cast<int>(static_cast<unsigned>(d.month())), static_cast<int>(static_cast<unsigned>(d.day())));
}

QString offset_text(int m) {
    if (m == 0) return "at the start";
    if (m % 1440 == 0) return QString::number(m / 1440) + (m == 1440 ? " day before" : " days before");
    if (m % 60 == 0) return QString::number(m / 60) + (m == 60 ? " hour before" : " hours before");
    return QString::number(m) + " min before";
}

// Soak test (tests/soak.py): with TH_SOAK_LOG set, one line per event, numbers only (never what
// was said): "<unix ms> <kind> <value>", tab-separated. Kinds: heard (delay s), cleaned (Laya ms),
// tasks / tasks_error (tasks added).
void soak(const char* kind, double value) {
    static std::mutex m;
    static std::FILE* f = [] {
        const QByteArray p = qgetenv("TH_SOAK_LOG");
        return p.isEmpty() ? nullptr : _wfsopen(QString::fromLocal8Bit(p).toStdWString().c_str(), L"ab", _SH_DENYWR);
    }();
    if (!f) return;
    std::lock_guard lock(m);
    std::fprintf(f, "%lld\t%s\t%.3f\n", static_cast<long long>(QDateTime::currentMSecsSinceEpoch()), kind, value);
    std::fflush(f);
}

}  // namespace

AppController::AppController(Options o, QObject* parent) : QObject(parent), opt_(std::move(o)) {
    const auto paths = th::laya::app_paths();
    std::string err;
    if (!own_planner_.open(paths.db, err) || !store_.open(paths.db, err)) setStatus("Couldn't open your data: " + q(err));

    std::string terr;
    toasts_ok_ = toaster_.init(L"TaskHearing.App", L"TaskHearing", L"", terr);
    toaster_.on_action = [this](const th::notify::ToastAction& a) {
        QMetaObject::invokeMethod(this, [this, a] { handleToast(a); }, Qt::QueuedConnection);
    };

    connect(&poll_, &QTimer::timeout, this, &AppController::pollRevision);
    poll_.start(700);
    connect(&alarm_timer_, &QTimer::timeout, this, &AppController::checkAlarms);
    alarm_timer_.start(15000);
    QTimer::singleShot(1500, this, &AppController::checkAlarms);
    initFocus();
    initTraining();
    initGcal();
    // Keep RAM low: model loading, CUDA start-up and Qt touch hundreds of MB once and never again.
    // Hand those pages back to Windows every minute (pages still in use come straight back from
    // the standby list, so nothing slows down). Not during a training run, which is busy anyway.
    connect(&trim_timer_, &QTimer::timeout, this, [this] {
        if (!training_running_ && setting("low_ram", "on") == "on") trimRam();
    });
    trim_timer_.start(60 * 1000);
    QTimer::singleShot(20 * 1000, this, [this] { if (setting("low_ram", "on") == "on") trimRam(); });

    // A safety copy of your tasks, calendar and Laya's training examples once a day
    // (data\backups, 7 days kept), on a worker thread so the window never waits for it.
    auto daily = new QTimer(this);
    auto backup = [db = paths.db] {
        std::thread([db] {
            std::string e;
            if (!th::laya::backup_daily(db, 7, e)) std::fprintf(stderr, "daily backup: %s\n", e.c_str());
        }).detach();
    };
    connect(daily, &QTimer::timeout, this, backup);
    daily->start(60 * 60 * 1000);
    QTimer::singleShot(90 * 1000, this, backup);

    if (!opt_.load_engine) {
        setStatus("Laya isn't loaded (calendar and tasks only)");
        return;
    }
    th::pipeline::ListenerCallbacks cb;
    auto post = [this](auto fn) { QMetaObject::invokeMethod(this, fn, Qt::QueuedConnection); };
    cb.status = [this, post](const std::string& s) { post([this, s] { setStatus(q(s)); }); };
    cb.heard = [this, post](const th::pipeline::HeardLine& l) {
        soak("heard", l.delay_s);
        post([this, l] {
            const QString who = l.source == "me" ? QString("Me") : l.speaker.empty() ? QString("Them") : q(l.speaker);
            emit lineHeard(l.id, q(l.source), q(l.raw), l.delay_s, who);
        });
    };
    cb.cleaned = [this, post](const th::pipeline::CleanLine& l) {
        soak("cleaned", l.ms);
        post([this, l] { emit lineCleaned(l.id, q(l.clean), l.was_correct); });
    };
    cb.tasks_found = [this, post](int added, const std::string& e) {
        soak(e.empty() ? "tasks" : "tasks_error", added);
        post([this, added, e] {
            pollRevision();
            if (added > 0) {
                emit tasksFound(added);
                const QString msg = QString::number(added) + (added == 1 ? " new task" : " new tasks") + " in your Inbox";
                emit toast(msg);
                if (tray_) tray_->setToolTip("TaskHearing: " + msg);
            } else if (!e.empty()) {
                emit toast("Task check failed: " + q(e));
            }
        });
    };
    cb.notice = [this, post](const std::string& n) { post([this, n] { emit toast(q(n)); }); };
    cb.stopped = [this, post](const std::string& reason) {
        post([this, reason] {
            listening_ = false;
            emit listeningChanged();
            if (!reason.empty()) emit toast(q(reason));
        });
    };
    listener_ = std::make_unique<th::pipeline::Listener>(cb);
    listener_->set_voices(rememberVoices());
    setStatus("Loading...");
    loader_ = std::thread([this, post] {
        std::string e;
        const bool ok = listener_->preload(e);
        post([this, ok, e] {
            ready_ = ok;
            const std::string prefix = "couldn't load ";
            if (!ok && e.rfind(prefix, 0) == 0 && !QFile::exists(q(e.substr(prefix.size()))))
                setStatus("The speech and language models are not installed (" + q(e.substr(prefix.size())) +
                          " is missing). Run TaskHearing-Setup.exe (not the Update): it adds them and keeps your data.");
            else if (!ok) setStatus("Couldn't load the models: " + q(e));
            else emit statusChanged();
        });
    });
}

AppController::~AppController() {
    if (loader_.joinable()) loader_.join();
    train_cancel_ = true;  // a training run stops with the app (the worker is killed too)
    if (train_thread_.joinable()) train_thread_.join();
    guard_stop_ = true;   // the camera is released before anything else goes
    if (guard_thread_.joinable()) guard_thread_.join();
    if (listener_) listener_->stop();
}

void AppController::setStatus(const QString& s) {
    status_ = s;
    emit statusChanged();
}

void AppController::pollRevision() {
    const qint64 r = static_cast<qint64>(planner_->revision());
    if (r != db_rev_) {
        db_rev_ = r;
        ++revision_;
        emit revisionChanged();
    }
}

int AppController::inboxCount() const { return static_cast<int>(const_cast<Planner&>(own_planner_).suggestions().size()); }

QString AppController::todayText() const { return QDate::currentDate().toString("dddd, d MMMM"); }

// ---------------------------------------------------------------- listening and Laya

void AppController::start() {
    qInfo("start requested (ready %d, listening %d)", ready_, listening_);
    if (!listener_ || !ready_ || listening_) return;
    if (training_running_) {
        emit toast("Training is using the GPU. Listening is available again when it finishes (or cancel it in Settings).");
        return;
    }
    th::pipeline::ListenOptions o;
    o.wav = opt_.wav.toStdWString();
    o.wav_realtime = !opt_.wav_fast;
    o.wav_loop = opt_.wav_loop;
    // Settings: which microphone and which speaker (or one app) the app listens to; "off" = none.
    const std::string mic = focus_db_.setting("mic_id"), spk = focus_db_.setting("speaker_id"), app = focus_db_.setting("them_app");
    o.mic = mic != "off";
    o.them = spk != "off";
    if (o.mic && !mic.empty()) o.mic_id = QString::fromStdString(mic).toStdWString();
    if (o.them && !spk.empty() && spk != "app") o.speaker_id = QString::fromStdString(spk).toStdWString();
    if (o.them && spk == "app" && !app.empty()) o.app_exe = QString::fromStdString(app).toStdWString();
    if (!listen_app_once_.empty()) {  // Brave's "Listen to this tab's meeting"
        o.them = true;
        o.app_exe = QString::fromStdString(listen_app_once_).toStdWString();
        o.speaker_id.clear();
        listen_app_once_.clear();
    }
    if (o.wav.empty() && !o.mic && !o.them) {
        emit toast("Both the microphone and the speaker are off in Settings.");
        return;
    }
    if (const auto m = store_.running_meeting()) o.session = m->session;   // the meeting goes on
    std::string err;
    if (!listener_->start(o, err)) {
        emit toast("Couldn't start: " + q(err));
        return;
    }
    listening_ = true;
    emit listeningChanged();
}

void AppController::stop() {
    if (!listener_ || !listening_) return;
    listener_->stop();
    listening_ = false;
    emit listeningChanged();
    emit toast("Stopped. Checking the conversation for tasks...");
}

bool AppController::reduceMotion() const {
    BOOL on = TRUE;
    return SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0) && !on;
}

bool AppController::lineExists(qint64 lineId) { return store_.line(lineId).has_value(); }

bool AppController::sendToLaya(qint64 lineId, const QString& fixed, const QString& note) {
    if (fixed.trimmed().isEmpty()) return false;
    if (!store_.line(lineId)) {
        emit toast("That line is gone (its meeting was deleted).");
        return false;
    }
    if (!listener_) {
        // Models not loaded: keep the correction; Laya learns from it in its next training.
        if (store_.set_fixed(lineId, s8(fixed), s8(note))) emit lesson("Correction saved. Laya learns from it when it trains next.");
        else { emit toast("Couldn't save the correction."); return false; }
        return true;
    }
    listener_->send_to_laya(lineId, s8(fixed), [this](const th::laya::Lesson& l) {
        QString what;
        for (const auto& r : l.rules) what += (what.isEmpty() ? "" : ", ") + q(r.wrong) + " → " + q(r.right);
        const QString text = what.isEmpty() ? "Laya kept your correction as an example." : "Laya learned: " + what;
        QMetaObject::invokeMethod(this, [this, text] { emit lesson(text); }, Qt::QueuedConnection);
    }, s8(note));
    return true;
}

QString AppController::markNoise(qint64 lineId, const QString& note) {
    std::string words;
    if (listener_) {
        words = listener_->mark_noise(lineId, s8(note));
    } else if (const auto l = store_.line(lineId); l && store_.set_noise(lineId, s8(note))) {
        words = s8(normWords(q(l->raw)));
    }
    if (!words.empty()) {
        // The noise list lives in the Laya store, which the planner's revision doesn't see.
        ++revision_;
        emit revisionChanged();
    }
    if (!words.empty())
        emit lesson("Laya will ignore “" + q(words) + "” from now on" + (note.trimmed().isEmpty() ? "" : " (" + note.trimmed() + ")") +
                    ". Undo it in Settings > Noise.");
    return q(words);
}

QVariantList AppController::noisePhrases() {
    QVariantList out;
    for (const auto& n : store_.noise())
        out.push_back(QVariantMap{{"phrase", q(n.phrase)}, {"example", q(n.example)}, {"note", q(n.note)}, {"hits", n.hits}, {"added", q(n.added)}});
    return out;
}

bool AppController::removeNoise(const QString& phrase) {
    const bool ok = store_.remove_noise(s8(phrase));
    if (ok) {
        ++revision_;
        emit revisionChanged();
    }
    return ok;
}

QString AppController::normWords(const QString& text) const { return q(th::laya::join(th::laya::norm_words(s8(text)))); }

double AppController::playLine(qint64 lineId) {
    std::vector<std::int16_t> pcm;
    if (!listener_ || !listener_->line_audio(lineId, pcm) || pcm.empty()) return 0;
    PlaySoundW(nullptr, nullptr, 0);  // stop the one playing before its buffer is replaced
    const quint32 bytes = static_cast<quint32>(pcm.size() * 2);
    QByteArray w;
    w.reserve(44 + static_cast<int>(bytes));
    auto u32 = [&w](quint32 v) { for (int i = 0; i < 4; ++i) w.append(static_cast<char>((v >> (8 * i)) & 0xff)); };
    auto u16 = [&w](quint16 v) { w.append(static_cast<char>(v & 0xff)); w.append(static_cast<char>(v >> 8)); };
    w.append("RIFF", 4); u32(36 + bytes); w.append("WAVE", 4);
    w.append("fmt ", 4); u32(16); u16(1); u16(1); u32(16000); u32(32000); u16(2); u16(16);
    w.append("data", 4); u32(bytes);
    w.append(reinterpret_cast<const char*>(pcm.data()), static_cast<int>(bytes));
    playing_ = std::move(w);
    PlaySoundW(reinterpret_cast<LPCWSTR>(playing_.constData()), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
    return pcm.size() / 16000.0;
}

void AppController::trimRam() {
    SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
}

double AppController::ramMB() const {
    // Private working set: the "Memory" column in Task Manager (mapped model files are not in it).
    PROCESS_MEMORY_COUNTERS_EX2 pc{};
    pc.cb = sizeof(pc);
    if (!GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pc), sizeof(pc))) return 0;
    return pc.PrivateWorkingSetSize / (1024.0 * 1024.0);
}

void AppController::stopPlayback() { PlaySoundW(nullptr, nullptr, 0); }

void AppController::copyText(const QString& text) {
    if (auto* c = QGuiApplication::clipboard()) c->setText(text);
}

QVariantMap AppController::placeWindow(int w, int h, const QString& saved, const QString& fallback) const {
    // Keep the whole window inside one monitor's usable area (taskbar excluded).
    auto fit = [w, h](int x, int y, const QRect& a) -> QVariantMap {
        x = std::clamp(x, a.left(), std::max(a.left(), a.right() + 1 - w));
        y = std::clamp(y, a.top(), std::max(a.top(), a.bottom() + 1 - h));
        return {{"x", x}, {"y", y}};
    };
    const QStringList p = saved.split(',');
    if (p.size() == 2) {
        bool okx = false, oky = false;
        const int x = p[0].toInt(&okx), y = p[1].toInt(&oky);
        // On screen = its centre is on a monitor that is connected now (monitors come and go).
        if (okx && oky)
            if (const QScreen* s = QGuiApplication::screenAt(QPoint(x + w / 2, y + h / 2)))
                return fit(x, y, s->availableGeometry());
    }
    const QScreen* s = nullptr;
    if (fallback == "mouse") s = QGuiApplication::screenAt(QCursor::pos());
    if (!s) s = QGuiApplication::primaryScreen();
    const QRect a = s ? s->availableGeometry() : QRect(0, 0, 1280, 720);
    if (fallback == "corner") return fit(a.right() + 1 - w - 24, a.bottom() + 1 - h - 24, a);
    if (fallback == "mouse" || fallback == "main-top")
        return fit(a.x() + (a.width() - w) / 2, a.y() + static_cast<int>(a.height() * 0.28), a);
    return fit(a.x() + (a.width() - w) / 2, a.y() + (a.height() - h) / 2, a);
}

QVariantMap AppController::placeNear(int w, int h, int ax, int ay, int aw, int ah) const {
    const QScreen* s = QGuiApplication::screenAt(QPoint(ax + aw / 2, ay + ah / 2));
    if (!s) s = QGuiApplication::primaryScreen();
    const QRect a = s ? s->availableGeometry() : QRect(0, 0, 1280, 720);
    const int gap = 8;
    const bool above = ay - gap - h >= a.top();
    const int y = above ? ay - gap - h : std::min(ay + ah + gap, a.bottom() + 1 - h);
    const int x = std::clamp(ax + (aw - w) / 2, a.left(), std::max(a.left(), a.right() + 1 - w));
    return {{"x", x}, {"y", y}, {"above", above}};
}

QString AppController::zoneTime(const QString& zone) const {
    const QTimeZone tz(zone.toUtf8());
    if (!tz.isValid()) return {};
    return QDateTime::currentDateTime().toTimeZone(tz).time().toString("HH:mm");   // 24-hour, like the rest of the app
}

static const char* kRunKey = "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run";

bool AppController::startWithWindows() const {
    return QSettings(kRunKey, QSettings::NativeFormat).contains("TaskHearing");
}

bool AppController::setStartWithWindows(bool on) {
    QSettings run(kRunKey, QSettings::NativeFormat);
    if (on)
        run.setValue("TaskHearing", "\"" + QDir::toNativeSeparators(QCoreApplication::applicationFilePath()) + "\" --background");
    else
        run.remove("TaskHearing");
    run.sync();
    return run.status() == QSettings::NoError;
}

void AppController::extractNow() {
    if (listener_) listener_->extract_tasks_now();
}

QVariantList AppController::recentLines(int n) {
    QVariantList out;
    const auto names = personNames();
    for (const auto& l : store_.recent(n)) {
        QVariantMap m;
        m["id"] = static_cast<qint64>(l.id);
        m["source"] = q(l.source);
        m["speaker"] = speakerOf(l, names);
        m["raw"] = q(l.raw);
        m["clean"] = q(l.status == "fixed" ? l.fixed : l.clean);
        m["wasCorrect"] = l.was_correct;
        m["fixed"] = l.status == "fixed";
        out.push_back(m);
    }
    return out;
}

// ---------------------------------------------------------------- Task Inbox

QVariantList AppController::inbox() {
    QVariantList out;
    const LocalTime now = now_local_time();
    for (const auto& s : planner_->suggestions()) {
        QVariantMap m;
        m["id"] = static_cast<qint64>(s.id);
        m["title"] = q(s.title);
        m["owner"] = q(s.owner);
        m["whenText"] = q(s.when_text);
        m["due"] = q(s.due);
        m["dueFriendly"] = s.due.empty() ? QString() : q(::friendly(*parse_local(s.due), now));
        m["priority"] = q(s.priority);
        m["quote"] = q(s.quote);
        out.push_back(m);
    }
    return out;
}

bool AppController::accept(qint64 id, const QString& title, const QString& due, const QString& priority) {
    auto s = planner_->suggestion(id);
    if (!s) return false;
    s->title = title.trimmed().isEmpty() ? s->title : s8(title);
    s->due = s8(parseDue(due));
    if (!due.trimmed().isEmpty() && s->due.empty()) {
        emit toast("Couldn't read the date “" + due + "”. Try “friday 3pm” or 2026-12-05 10:30.");
        return false;
    }
    if (!priority.isEmpty()) s->priority = s8(priority);
    const bool ok = planner_->accept(id, s) != 0;
    pollRevision();
    if (ok) emit toast(s->due.empty() ? "Added to your tasks." : "Added to your tasks and calendar, with reminders.");
    return ok;
}

bool AppController::reject(qint64 id) {
    const bool ok = planner_->reject(id);
    pollRevision();
    return ok;
}

// ---------------------------------------------------------------- tasks

QVariantList AppController::tasks(bool includeDone) {
    QVariantList out;
    const LocalTime now = now_local_time();
    for (const auto& t : planner_->tasks(includeDone)) {
        QVariantMap m;
        m["id"] = static_cast<qint64>(t.id);
        m["title"] = q(t.title);
        m["notes"] = q(t.notes);
        m["due"] = q(t.due);
        const auto due = parse_local(t.due);
        m["dueFriendly"] = due ? q(::friendly(*due, now)) : QString();
        m["overdue"] = due && t.status != "done" && format_local(*due) < (due->has_time() ? format_local(now) : format_date(now.date));
        m["priority"] = q(t.priority);
        m["done"] = t.status == "done";
        m["locked"] = t.locked;
        m["fromConversation"] = !t.session.empty();
        out.push_back(m);
    }
    return out;
}

bool AppController::addTask(const QString& title, const QString& due, const QString& priority) {
    if (title.trimmed().isEmpty()) return false;
    Task t;
    t.title = s8(title);
    t.due = s8(parseDue(due));
    if (!due.trimmed().isEmpty() && t.due.empty()) {
        emit toast("Couldn't read the date “" + due + "”.");
        return false;
    }
    t.priority = priority.isEmpty() ? "normal" : s8(priority);
    const bool ok = planner_->add_task(t) != 0;
    pollRevision();
    return ok;
}

bool AppController::updateTask(qint64 id, const QString& title, const QString& due, const QString& priority, bool locked) {
    auto t = planner_->task(id);
    if (!t) return false;
    t->title = s8(title);
    t->due = s8(parseDue(due));
    if (!due.trimmed().isEmpty() && t->due.empty()) {
        emit toast("Couldn't read the date “" + due + "”.");
        return false;
    }
    t->priority = s8(priority);
    t->locked = locked;
    const bool ok = planner_->update_task(*t);
    pollRevision();
    return ok;
}

bool AppController::setDone(qint64 id, bool done) {
    const bool ok = planner_->set_done(id, done);
    if (ok && done) {
        if (focus_db_.setting("sounds", "on") == "on") sounds_.chime();
        if (auto t = planner_->task(id)) emit celebrate("Done: " + q(t->title));
        if (auto r = focus_db_.running(); r && r->task_id == id) stopFocus();
    }
    pollRevision();
    return ok;
}

bool AppController::setLocked(qint64 id, bool locked) {
    auto t = planner_->task(id);
    if (!t) return false;
    t->locked = locked;
    const bool ok = planner_->update_task(*t);
    pollRevision();
    return ok;
}

bool AppController::deleteTask(qint64 id) {
    const bool ok = planner_->delete_task(id);
    pollRevision();
    return ok;
}

// ---------------------------------------------------------------- calendar

QVariantList AppController::monthCells(int y, int m) {
    const QDate first(y, m, 1);
    const QDate start = first.addDays(-(first.dayOfWeek() - 1));
    const QDate end = start.addDays(41);
    std::map<QDate, QVariantList> by_day;
    for (const auto& o : planner_->occurrences(ymd(start), ymd(end))) {
        QVariantMap e;
        e["id"] = static_cast<qint64>(o.event.id);
        e["title"] = q(o.event.title);
        e["time"] = time_of(o.start);
        e["taskId"] = static_cast<qint64>(o.event.task_id);
        by_day[qdate(o.start.date)].push_back(e);
    }
    QVariantList out;
    const QDate today = QDate::currentDate();
    for (int i = 0; i < 42; ++i) {
        const QDate d = start.addDays(i);
        QVariantMap c;
        c["date"] = d.toString(Qt::ISODate);
        c["day"] = d.day();
        c["inMonth"] = d.month() == m;
        c["today"] = d == today;
        c["events"] = by_day[d];
        out.push_back(c);
    }
    return out;
}

QVariantList AppController::agenda(const QString& fromDate, int days_) {
    const QDate from = QDate::fromString(fromDate, Qt::ISODate);
    QVariantList out;
    if (!from.isValid()) return out;
    const LocalTime now = now_local_time();
    for (const auto& o : planner_->occurrences(ymd(from), ymd(from.addDays(std::max(0, days_ - 1))))) {
        QVariantMap e;
        e["id"] = static_cast<qint64>(o.event.id);
        e["title"] = q(o.event.title);
        e["date"] = q(format_date(o.start.date));
        e["dayText"] = qdate(o.start.date).toString("ddd d MMM");
        e["time"] = o.start.has_time() ? time_of(o.start) + (o.end.has_time() ? "–" + time_of(o.end) : QString()) : QString("All day");
        e["when"] = q(::friendly(o.start, now));
        e["repeat"] = o.event.rrule.empty() ? QString() : q(describe_rrule(o.event.rrule));
        QStringList rem;
        for (const auto& r : planner_->reminders(o.event.id)) rem << offset_text(r.offset_min);
        e["reminders"] = rem.join(", ");
        e["taskId"] = static_cast<qint64>(o.event.task_id);
        out.push_back(e);
    }
    return out;
}

QVariantMap AppController::eventInfo(qint64 id) {
    QVariantMap m;
    auto e = planner_->event(id);
    if (!e) return m;
    m["id"] = static_cast<qint64>(e->id);
    m["title"] = q(e->title);
    m["start"] = q(e->start);
    m["end"] = q(e->end);
    m["rrule"] = q(e->rrule);
    QVariantList rem;
    bool persistent = false;
    for (const auto& r : planner_->reminders(id)) {
        rem.push_back(r.offset_min);
        persistent = persistent || r.persistent;
    }
    m["reminders"] = rem;
    m["persistent"] = persistent;
    return m;
}

bool AppController::saveEvent(qint64 id, const QString& title, const QString& start, const QString& end, const QString& rrule,
                              const QVariantList& reminderMinutes, bool persistent) {
    Event e;
    if (id) {
        auto old = planner_->event(id);
        if (!old) return false;
        e = *old;
    }
    e.title = s8(title);
    e.start = s8(parseDue(start));
    e.end = end.trimmed().isEmpty() ? std::string() : s8(parseDue(end));
    e.rrule = s8(rrule);
    if (e.title.empty() || e.start.empty()) {
        emit toast(e.title.empty() ? "The event needs a name." : "Couldn't read the start time “" + start + "”.");
        return false;
    }
    if (!end.trimmed().isEmpty() && e.end.empty()) {
        emit toast("Couldn't read the end time “" + end + "”.");
        return false;
    }
    // Ends before it starts? Compare as far as both go ("2026-11-27" vs "2026-11-27 14:00" compares
    // the dates only); times stored as "YYYY-MM-DD HH:MM" sort as text.
    if (!e.end.empty()) {
        const auto n = std::min(e.start.size(), e.end.size());
        if (e.end.compare(0, n, e.start, 0, n) < 0) {
            emit toast("The event ends before it starts. Check the end time.");
            return false;
        }
    }
    if (!e.rrule.empty() && !rrule_supported(e.rrule)) {
        emit toast("That repeat rule isn't supported.");
        return false;
    }
    std::vector<int> offsets;
    for (const auto& v : reminderMinutes) offsets.push_back(v.toInt());
    bool ok;
    if (id) {
        ok = planner_->update_event(e) && planner_->set_reminders(id, offsets, persistent);
    } else {
        const auto nid = planner_->add_event(e, offsets);
        ok = nid != 0 && (!persistent || planner_->set_reminders(nid, offsets, true));
    }
    pollRevision();
    return ok;
}

bool AppController::deleteEvent(qint64 id) {
    const bool ok = planner_->delete_event(id);
    pollRevision();
    return ok;
}

QString AppController::importIcs(const QUrl& file) {
    QFile f(file.toLocalFile());
    if (!f.open(QIODevice::ReadOnly)) return "Couldn't open " + file.toLocalFile();
    std::string note;
    planner_->import_ics(f.readAll().toStdString(), &note);
    pollRevision();
    return "Imported: " + q(note);
}

QString AppController::exportIcs(const QUrl& file) {
    QFile f(file.toLocalFile());
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return "Couldn't write " + file.toLocalFile();
    f.write(QByteArray::fromStdString(planner_->export_ics()));
    return "Saved your calendar to " + file.toLocalFile();
}

QString AppController::parseDue(const QString& text) const {
    const std::string t = s8(text);
    if (t.empty()) return {};
    if (auto exact = parse_local(t)) return q(format_local(*exact));
    if (auto due = resolve_typed(t, now_local_time())) return q(format_local(*due));   // typed: strict about numbers
    return {};
}

QString AppController::friendly(const QString& local) const {
    auto t = parse_local(s8(local));
    return t ? q(::friendly(*t, now_local_time())) : QString();
}

QString AppController::repeatText(const QString& rrule) const { return rrule.isEmpty() ? QString() : q(describe_rrule(s8(rrule))); }

// ---------------------------------------------------------------- alarms

void AppController::checkAlarms() {
    const LocalTime now = now_local_time();
    bool changed = false;
    for (const Alarm& a : planner_->due_alarms(now)) {
        bool persistent = false;
        for (const auto& r : planner_->reminders(a.event_id))
            if (r.id == a.reminder_id) persistent = r.persistent;
        const long long mins = minutes_between(now, a.start);
        QString when;
        if (!a.start.has_time()) when = a.start.date == now.date ? "Today" : "Due " + q(::friendly(a.start, now));
        else if (mins <= 0 && mins > -5) when = "Now, " + time_of(a.start);
        else if (mins <= 0) when = a.start.date == now.date ? "Was at " + time_of(a.start) : "Was " + q(::friendly(a.start, now));
        else if (mins < 60) when = "In " + QString::number(mins) + " min, at " + time_of(a.start);
        else if (mins < 1440) when = "In " + QString::number(mins / 60) + " h" + (mins % 60 ? " " + QString::number(mins % 60) + " min" : QString()) + ", at " + time_of(a.start);
        else when = q(::friendly(a.start, now));
        QVariantMap m;
        m["reminderId"] = static_cast<qint64>(a.reminder_id);
        m["eventId"] = static_cast<qint64>(a.event_id);
        m["taskId"] = static_cast<qint64>(a.task_id);
        m["title"] = q(a.title);
        m["when"] = when;
        m["persistent"] = persistent;
        removeAlarm(a.reminder_id);
        alarms_.push_back(m);
        changed = true;
        if (toasts_ok_) {
            std::string err;
            toaster_.show({"alarm:" + std::to_string(a.reminder_id), a.title, s8(when), true, persistent}, err);
        } else if (tray_) {
            tray_->showMessage(q(a.title), when, QSystemTrayIcon::Information, 15000);
        }
    }
    if (changed) emit alarmsChanged();
    checkTransitions();
}

void AppController::removeAlarm(qint64 reminderId) {
    for (int i = 0; i < alarms_.size(); ++i)
        if (alarms_[i].toMap()["reminderId"].toLongLong() == reminderId) alarms_.removeAt(i--);
}

void AppController::snooze(qint64 reminderId, const QString& choice) {
    const LocalTime until = snooze_target(s8(choice), now_local_time());
    planner_->snooze(reminderId, until);
    toaster_.remove("alarm:" + std::to_string(reminderId));
    removeAlarm(reminderId);
    emit alarmsChanged();
    emit toast("Snoozed until " + q(::friendly(until, now_local_time())) + ".");
}

void AppController::alarmDone(qint64 reminderId) {
    qint64 task = 0;
    for (const auto& v : alarms_)
        if (v.toMap()["reminderId"].toLongLong() == reminderId) task = v.toMap()["taskId"].toLongLong();
    planner_->acknowledge(reminderId);
    if (task) planner_->set_done(task, true);
    toaster_.remove("alarm:" + std::to_string(reminderId));
    removeAlarm(reminderId);
    emit alarmsChanged();
    pollRevision();
}

void AppController::handleToast(const th::notify::ToastAction& a) {
    if (a.tag.rfind("alarm:", 0) != 0) return;
    const qint64 rid = std::stoll(a.tag.substr(6));
    if (a.action == "snooze") snooze(rid, q(a.choice));
    else if (a.action == "done") alarmDone(rid);
}
