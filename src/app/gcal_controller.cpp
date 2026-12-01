// Google Calendar in the app (Settings > Calendar). The app never goes online itself: every call
// to Google is made by th_gcal.exe (src/gcal), started here in the background.
//
//   Connect      saves your OAuth client, then `th_gcal connect` (browser sign-in + first sync)
//   Sync now     `th_gcal sync`; also every 10 minutes, and 20 s after you change an event here
//   Disconnect   `th_gcal disconnect` (events stay here)

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QProcess>

#include "controller.h"
#include "gcal/gcal.h"
#include "laya/sqlite.h"

namespace {
QString gcal_exe() { return QDir(QCoreApplication::applicationDirPath()).filePath("th_gcal.exe"); }
}  // namespace

th::gcal::Sync& AppController::gcal() {
    if (!gcal_) {
        gcal_ = std::make_unique<th::gcal::Sync>(own_planner_, nullptr);  // settings only: no network in this process
        std::string err;
        gcal_->init(err);
    }
    return *gcal_;
}

void AppController::initGcal() {
    connect(&gcal_timer_, &QTimer::timeout, this, [this] {
        if (gcal().connected()) gcalSync();
    });
    gcal_timer_.start(10 * 60 * 1000);
    gcal_soon_.setSingleShot(true);
    gcal_soon_.setInterval(20 * 1000);
    connect(&gcal_soon_, &QTimer::timeout, this, [this] {
        if (gcal().connected()) gcalSync();
    });
    connect(this, &AppController::revisionChanged, this, [this] {
        // Only calendar changes start a sync (a cheap fingerprint of the events table).
        th::laya::Stmt s(own_planner_.handle(),
                         "SELECT count(*), coalesce(max(id), 0), coalesce(sum(length(title || start || end_ || rrule || notes)), 0) FROM events");
        const QString sig = s.row() ? QString("%1/%2/%3").arg(s.i64(0)).arg(s.i64(1)).arg(s.i64(2)) : QString();
        if (sig != events_sig_) {
            const bool first = events_sig_.isEmpty();
            events_sig_ = sig;
            if (!first && !gcal_proc_ && gcal().connected()) gcal_soon_.start();
        }
    });
    QTimer::singleShot(30 * 1000, this, [this] {
        if (gcal().connected()) gcalSync();
    });
}

QVariantMap AppController::gcalInfo() {
    auto& g = gcal();
    return {{"connected", g.connected()},
            {"account", QString::fromStdString(g.get("account"))},
            {"clientId", QString::fromStdString(g.get("client_id"))},
            {"hasSecret", !g.get("client_secret").empty()},
            {"lastSync", QString::fromStdString(g.get("last_sync"))},
            {"lastResult", QString::fromStdString(g.get("last_result"))},
            {"busy", gcal_proc_ != nullptr},
            {"helper", QFile::exists(gcal_exe())}};
}

void AppController::runGcal(const QString& cmd) {
    if (gcal_proc_) return;
    if (!QFile::exists(gcal_exe())) {
        emit gcalDone(false, "th_gcal.exe is missing next to TaskHearing.exe. Reinstall TaskHearing.");
        return;
    }
    gcal_proc_ = new QProcess(this);
    gcal_proc_->setProcessChannelMode(QProcess::MergedChannels);
    connect(gcal_proc_, &QProcess::finished, this, [this](int code, QProcess::ExitStatus) {
        const QStringList lines = QString::fromUtf8(gcal_proc_->readAll()).split('\n', Qt::SkipEmptyParts);
        QString last = lines.isEmpty() ? QString() : lines.last().trimmed();
        gcal_proc_->deleteLater();
        gcal_proc_ = nullptr;
        const bool ok = code == 0;
        if (last.startsWith("OK: ")) last = last.mid(4);
        else if (last.startsWith("ERROR: ")) last = last.mid(7);
        if (last.isEmpty()) last = ok ? "Done" : "th_gcal stopped (code " + QString::number(code) + ")";
        ++revision_;  // the calendar and the Google status may have changed
        emit revisionChanged();
        emit gcalDone(ok, last);
    });
    gcal_proc_->start(gcal_exe(), {cmd});
    emit gcalDone(true, "");  // busy now (the page shows a spinner)
}

bool AppController::gcalSaveClient(const QString& clientId, const QString& clientSecret) {
    const QString id = clientId.trimmed(), secret = clientSecret.trimmed();
    if (!id.endsWith(".apps.googleusercontent.com") || secret.isEmpty()) return false;
    gcal().set("client_id", id.toStdString());
    gcal().set("client_secret", secret.toStdString());
    return true;
}

void AppController::gcalConnect() { runGcal("connect"); }
void AppController::gcalSync() { runGcal("sync"); }
void AppController::gcalDisconnect() { runGcal("disconnect"); }
