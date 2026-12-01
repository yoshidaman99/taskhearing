// Phase 7 in the app: train Laya / the task organizer on your own data, check the result, and
// swap it in live (no restart). Every version is kept; rolling back is one click.
//
//   Train now  ->  export (your fixes + reviewed Inbox items + seed sets)
//              ->  the listener lets go of the GPU  ->  trainer\train_lora.py (QLoRA, <= 4 GB)
//              ->  models load again  ->  quality gate (held-out cases, your fixes)
//              ->  passed: the slot switches to the new adapter in place;  failed: kept, not used
//
// Auto-train runs the same thing when you are away: plugged in, not listening, no input for
// 15 minutes (optionally only at night), and enough new corrections since the last version.

#include <windows.h>

#include <QDate>
#include <QDateTime>
#include <QTime>
#include <future>

#include "controller.h"
#include "laya/app_setup.h"
#include "laya/files.h"
#include "train/gate.h"
#include "train/train.h"

namespace {
QString q(const std::string& s) { return QString::fromStdString(s); }
std::string s8(const QString& s) { return s.toStdString(); }
QString slot_name(const std::string& slot) { return slot == "laya" ? "Laya" : "the task organizer"; }

const th::laya::AppPaths& app_paths_once() {
    static th::laya::AppPaths p = th::laya::app_paths();
    return p;
}
const th::train::Paths& train_paths_once() {
    static th::train::Paths p = th::train::train_paths(app_paths_once());
    return p;
}

int idle_minutes() {
    LASTINPUTINFO li{sizeof(li), 0};
    if (!GetLastInputInfo(&li)) return 0;
    return static_cast<int>((GetTickCount() - li.dwTime) / 60000);
}

bool plugged_in() {
    SYSTEM_POWER_STATUS ps{};
    if (!GetSystemPowerStatus(&ps)) return true;
    return ps.ACLineStatus != 0;  // 1 = AC, 255 = unknown (desktops)
}

// Latest version's "user_examples" (passed or not): auto-train waits for enough new data after it.
int examples_at_last_version(const std::string& slot) {
    const auto vs = th::train::versions(train_paths_once().adapters, slot);
    if (vs.empty()) return 0;
    auto it = vs.front().info.find("user_examples");
    return it == vs.front().info.end() ? 0 : std::atoi(it->second.c_str());
}
}  // namespace

void AppController::initTraining() {
    training_ = {{"running", false}, {"slot", ""}, {"stage", ""}, {"step", 0}, {"total", 0}, {"loss", 0.0}, {"message", ""}};
    th::train::wipe_exports(train_paths_once());  // a plain-text export left by a crash
    connect(&train_timer_, &QTimer::timeout, this, &AppController::trainTick);
    train_timer_.start(5000);
}

void AppController::setTraining(const QVariantMap& m) {
    for (auto it = m.begin(); it != m.end(); ++it) training_[it.key()] = it.value();
    emit trainingChanged();
}

QVariantMap AppController::trainInfo() {
    const auto& tp = train_paths_once();
    QVariantMap out;
    out["ready"] = q(th::train::check_ready(tp));
    out["python"] = q(th::laya::path_utf8(tp.python));
    out["auto"] = setting("train_auto", "on") == "on";
    out["minNew"] = setting("train_min_new", "20").toInt();
    out["nightOnly"] = setting("train_night", "off") == "on";
    out["when"] = train_when();
    out["from"] = setting("train_from", "01:00");
    out["to"] = setting("train_to", "06:00");
    out["at"] = setting("train_at", "02:00");
    out["keepAwake"] = setting("train_keep_awake", "off") == "on";
    QVariantMap slotMap;
    for (const std::string slot : {"laya", "tasks"}) {
        QVariantMap s;
        s["active"] = q(th::train::active_version(tp.adapters, slot));
        QVariantList list;
        for (const auto& v : th::train::versions(tp.adapters, slot)) {
            auto get = [&](const char* k) {
                auto it = v.info.find(k);
                return it == v.info.end() ? QString() : q(it->second);
            };
            list.append(QVariantMap{{"name", q(v.name)}, {"active", v.active}, {"status", get("status")}, {"created", get("created")},
                                    {"score", get("score")}, {"scoreBefore", get("score_before")}, {"gate", get("gate")},
                                    {"examples", get("examples")}, {"minutes", get("minutes")}});
        }
        s["versions"] = list;
        const int now = th::train::user_examples(store_, planner_, slot);
        s["newExamples"] = std::max(0, now - examples_at_last_version(slot));
        slotMap[q(slot)] = s;
    }
    out["slots"] = slotMap;
    return out;
}

QString AppController::trainNow(const QString& slotQ) {
    const std::string slot = s8(slotQ);
    if (slot != "laya" && slot != "tasks") return "Unknown slot";
    if (training_running_) return "A training run is already going";
    if (!listener_ || !ready_ || !listener_->gpu_loaded()) return "The models are still loading";
    if (listening_) return "Stop listening first: training needs the GPU";
    if (const std::string missing = th::train::check_ready(train_paths_once()); !missing.empty()) return "Not ready: " + q(missing);
    if (listener_->llm_model().filename().string().find("Qwen3.5-4B") == std::string::npos)
        return "Adapters are trained for Qwen3.5-4B, but the GPU profile loaded a smaller model";
    if (train_thread_.joinable()) train_thread_.join();
    training_running_ = true;
    train_cancel_ = false;
    setTraining({{"running", true}, {"slot", slotQ}, {"stage", "Preparing your examples"}, {"step", 0}, {"total", 0}, {"message", ""}});
    train_thread_ = std::thread([this, slot] { trainJob(slot, false); });
    return {};
}

void AppController::cancelTraining() { train_cancel_ = true; }

void AppController::trainJob(std::string slot, bool automatic) {
    auto post = [this](auto fn) { QMetaObject::invokeMethod(this, fn, Qt::QueuedConnection); };
    auto finish = [this, post, slot](const QString& message, bool good) {
        post([this, message, good, slot] {
            training_running_ = false;
            setTraining({{"running", false}, {"stage", ""}, {"message", message}});
            setStatus(good ? "Ready. " + message : "Ready. Training: " + message);
            emit toast(message);
        });
    };
    const auto& ap = app_paths_once();
    const auto& tp = train_paths_once();
    const QString who = slot_name(slot);

    // 1. Export with this thread's own connections.
    th::laya::Store store;
    th::tasks::Planner planner;
    std::string err;
    if (!store.open(ap.db, err) || !planner.open(ap.db, err)) return finish("Couldn't open your data: " + q(err), false);
    const std::filesystem::path data = tp.work / (slot + "_train.jsonl"), out = tp.work / (slot + "_out");
    th::train::ExportStats st;
    const bool exported = slot == "laya" ? th::train::export_laya(store, tp, data, st, err)
                                         : th::train::export_tasks(store, planner, tp, data, st, err);
    if (!exported) return finish("Couldn't prepare examples: " + q(err), false);
    const int user_examples = th::train::user_examples(store, &planner, slot);
    const auto holdout = th::train::load_jsonl(tp.holdout);
    const auto corrections = slot == "laya" ? store.corrections() : std::vector<th::laya::Line>{};
    const th::laya::ModelCheck base = th::laya::check_root_model(listener_->llm_model(), ap.manifest);
    if (!base.ok) return finish("Base model check failed: " + q(base.note), false);

    // 2. Free the GPU and train.
    post([this, who] { setStatus("Training " + who + ". The listener is paused until it finishes."); });
    if (!listener_->release_gpu()) return finish("Stop listening first: training needs the GPU", false);
    th::train::WorkerOptions wo;
    if (const QByteArray s = qgetenv("TH_TRAIN_MAX_STEPS"); !s.isEmpty()) wo.max_steps = s.toInt();  // tests
    const th::train::WorkerResult w = th::train::run_worker(tp, data, out, wo, [this, post](const th::train::WorkerProgress& p) {
        post([this, p] {
            QVariantMap m{{"stage", q(p.stage)}};
            if (p.total) m.insert({{"step", p.step}, {"total", p.total}, {"loss", p.loss}});
            setTraining(m);
        });
    }, &train_cancel_);

    // 3. Models back (with the adapters active now), whatever happened.
    post([this] { setTraining({{"stage", "Loading the models again"}}); });
    std::string rerr;
    if (!listener_->reload_gpu(rerr)) return finish("Training ended, but the models did not load again: " + q(rerr), false);
    if (!w.ok) return finish(w.error == "cancelled" ? "Training cancelled" : who + " training failed: " + q(w.error), false);

    // 4. Gate, keep, and swap in live: one job on the GPU thread.
    post([this] { setTraining({{"stage", "Checking the new version"}, {"step", 0}, {"total", 0}}); });
    struct Out {
        th::train::GateResult gate;
        th::train::Recorded rec;
    };
    auto promise = std::make_shared<std::promise<Out>>();
    auto fut = promise->get_future();
    const bool queued = listener_->run_llm([&, promise](th::engine::Llm& llm, const std::function<void()>&) {
        Out o;
        o.gate = th::train::run_gate(llm, slot, w.adapter, holdout, corrections);
        if (o.gate.ran) {
            o.rec = th::train::record_candidate(tp.adapters, slot, out, w.result, o.gate, base.sha256, user_examples, false);
            if (o.rec.activated) {
                std::string e;
                if (llm.set_adapter(slot, th::train::adapter_file(tp.adapters, slot, o.rec.version), e)) {
                    if (slot == "laya") listener_->set_laya_version(o.rec.version);
                } else {
                    o.rec.error = e;
                }
            }
        }
        promise->set_value(std::move(o));
    });
    if (!queued) return finish("Laya isn't loaded, so the new version couldn't be checked", false);
    const Out o = fut.get();
    if (!o.gate.ran) return finish("The check couldn't run: " + q(o.gate.error), false);
    if (!o.rec.ok) return finish("Couldn't keep the new version: " + q(o.rec.error), false);
    if (o.rec.activated) {
        const std::string ver = o.rec.version;
        post([this, slot, ver] { live_version_[slot] = ver; });
        finish(who + " " + q(o.rec.version) + " is live (" + q(o.gate.summary) + ")", true);
    } else {
        finish(who + " " + q(o.rec.version) + " was kept but not used: " + q(o.gate.summary), true);
    }
    (void)automatic;
}

bool AppController::hotSwap(const std::string& slot, const std::string& version, QString& error) {
    if (!listener_ || !listener_->gpu_loaded()) {
        error = "Laya isn't loaded (calendar and tasks only)";
        return false;
    }
    const auto& ap = app_paths_once();
    const auto& tp = train_paths_once();
    std::filesystem::path file;
    if (version != "none") {
        const th::laya::ModelCheck base = th::laya::check_root_model(listener_->llm_model(), ap.manifest);
        const th::laya::AdapterChoice c = th::laya::active_adapter(tp.adapters, slot, base.ok ? base.sha256 : "");
        if (c.file.empty() || c.version != version) {
            error = q(c.note.empty() ? version + " cannot be used" : c.note);
            return false;
        }
        file = c.file;
    }
    const bool queued = listener_->run_llm([this, slot, version, file](th::engine::Llm& llm, const std::function<void()>&) {
        std::string e;
        const bool ok = llm.set_adapter(slot, file, e);
        if (ok && slot == "laya") listener_->set_laya_version(version);
        QMetaObject::invokeMethod(this, [this, slot, version, ok, e] {
            if (ok) {
                live_version_[slot] = version;
                emit toast(slot_name(slot) + " now uses " + (version == "none" ? QString("no adapter") : q(version)) + ".");
            } else {
                emit toast("Couldn't switch " + slot_name(slot) + ": " + q(e));
            }
            emit trainingChanged();
        }, Qt::QueuedConnection);
    });
    if (!queued) error = "Laya isn't loaded (calendar and tasks only)";
    return queued;
}

QString AppController::activateVersion(const QString& slotQ, const QString& versionQ) {
    const std::string slot = s8(slotQ), version = s8(versionQ);
    if (training_running_) return "Wait for the training run to finish";
    const auto& tp = train_paths_once();
    const std::string before = th::train::active_version(tp.adapters, slot);
    std::string err;
    if (!th::train::set_active(tp.adapters, slot, version, "chosen in Settings", err)) return q(err);
    QString herr;
    if (listener_ && listener_->gpu_loaded() && !hotSwap(slot, version, herr)) {
        th::train::set_active(tp.adapters, slot, before, "switch failed, put back", err);
        return herr;
    }
    return {};
}

// "HH:MM" -> minutes after midnight (-1 if not a time).
static int clock_minutes(const QString& hhmm) {
    const QStringList p = hhmm.trimmed().split(':');
    if (p.size() != 2) return -1;
    bool ok1 = false, ok2 = false;
    const int h = p[0].toInt(&ok1), m = p[1].toInt(&ok2);
    return ok1 && ok2 && h >= 0 && h < 24 && m >= 0 && m < 60 ? h * 60 + m : -1;
}

// idle: any time you're away | window: only between train_from and train_to | daily: start at train_at.
// Before these settings there was only "Only at night (1-6 am)": that is the window 01:00-06:00.
QString AppController::train_when() {
    const QString w = setting("train_when");
    if (w == "idle" || w == "window" || w == "daily") return w;
    return setting("train_night", "off") == "on" ? "window" : "idle";
}

// Is now a time when auto-training may start? `idle_needed` is how long you must have been away.
bool AppController::trainTimeAllowed(int& idle_needed) {
    SYSTEMTIME t;
    GetLocalTime(&t);
    const int now = t.wHour * 60 + t.wMinute;
    const QString w = train_when();
    idle_needed = 15;
    if (w == "window") {
        const int from = clock_minutes(setting("train_from", "01:00")), to = clock_minutes(setting("train_to", "06:00"));
        if (from < 0 || to < 0 || from == to) return true;
        return from < to ? (now >= from && now < to) : (now >= from || now < to);  // 22:00-06:00 wraps midnight
    }
    if (w == "daily") {
        // Starts at the set time (or within the 2 hours after it, if the PC was busy or asleep), once a day.
        const int at = clock_minutes(setting("train_at", "02:00"));
        if (at < 0) return false;
        const int since = (now - at + 24 * 60) % (24 * 60);
        if (since >= 120) return false;
        if (setting("train_daily_done") == QDate::currentDate().addDays(now < at ? -1 : 0).toString(Qt::ISODate)) return false;
        idle_needed = 2;  // you chose this time: only wait until you've stopped typing
        return true;
    }
    return true;
}

// "Keep the computer awake for training": no sleep while a run goes, or while it's a training time
// and there are enough new examples waiting. The screen may still turn off.
void AppController::updateKeepAwake(bool wanted) {
    const bool on = wanted && setting("train_keep_awake", "off") == "on";
    if (on == keeping_awake_) return;
    keeping_awake_ = on;
    SetThreadExecutionState(on ? (ES_CONTINUOUS | ES_SYSTEM_REQUIRED) : ES_CONTINUOUS);
}

void AppController::trainTick() {
    if (training_running_) { updateKeepAwake(true); return; }
    if (!listener_ || !ready_ || !listener_->gpu_loaded()) { updateKeepAwake(false); return; }
    const auto& tp = train_paths_once();
    // Live swap when active.txt changed outside this process (th_train activate / run).
    for (const std::string slot : {"laya", "tasks"}) {
        const std::string act = th::train::active_version(tp.adapters, slot);
        auto it = live_version_.find(slot);
        if (it == live_version_.end()) {
            live_version_[slot] = act;  // what preload loaded
        } else if (it->second != act) {
            it->second = act;  // don't retry every tick if it fails
            QString err;
            if (!hotSwap(slot, act, err)) emit toast("Couldn't switch " + slot_name(slot) + " to " + q(act) + ": " + err);
        }
    }

    // Auto-train, checked once a minute.
    if (++train_ticks_ % 12 != 0) return;
    int idle_needed = 15;
    if (setting("train_auto", "on") != "on" || !trainTimeAllowed(idle_needed)) { updateKeepAwake(false); return; }
    static std::map<std::string, qint64> last_try;
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    const int min_new = std::max(1, setting("train_min_new", "20").toInt());
    std::vector<std::pair<std::string, int>> due;  // slots with enough new examples, not tried lately
    for (const std::string slot : {"laya", "tasks"}) {
        if (now - last_try[slot] < 6 * 3600) continue;  // a failed run is not retried for 6 hours
        const int fresh = th::train::user_examples(store_, planner_, slot) - examples_at_last_version(slot);
        if (fresh >= min_new) due.emplace_back(slot, fresh);
    }
    updateKeepAwake(!due.empty());
    if (due.empty() || listening_ || focus_.value("running").toBool()) return;
    if (!plugged_in() || idle_minutes() < idle_needed) return;
    for (const auto& [slot, fresh] : due) {
        last_try[slot] = now;
        if (trainNow(q(slot)).isEmpty()) {
            if (train_when() == "daily") {
                const QTime t = QTime::currentTime();  // a 23:30 start that runs past midnight counts for the day it started
                const bool before = t.hour() * 60 + t.minute() < clock_minutes(setting("train_at", "02:00"));
                setSetting("train_daily_done", QDate::currentDate().addDays(before ? -1 : 0).toString(Qt::ISODate));
            }
            emit toast("Training " + slot_name(slot) + " on " + QString::number(fresh) + " new examples while you're away.");
            return;
        }
    }
}
