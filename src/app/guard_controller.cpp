// AppController, part 8: Focus guard. While a Focus block runs (Settings > Focus guard, off until
// you turn it on), the camera checks 5 times a second whether you are looking at the screen. Away
// longer than the grace time: a sound, and the "Focus" window with your task comes up; looking
// back for 5 seconds closes it. "Train it" fits your own looking / away model. Frames stay in
// memory on the guard's thread and are dropped at once; the camera is released when not needed.

#include <QDateTime>

#include "controller.h"
#include "vision/camera.h"
#include "vision/face.h"

namespace {
QString q(const std::string& s) { return QString::fromStdString(s); }
std::string s8(const QString& s) { return s.trimmed().toStdString(); }
}  // namespace

bool AppController::guardAvailable() const { return !th::vision::vision_dir().empty(); }

QVariantList AppController::guardCameras() {
    QVariantList out;
    for (const auto& c : th::vision::list_cameras())
        out.push_back(QVariantMap{{"id", QString::fromStdWString(c.id)}, {"name", q(c.name)}});
    return out;
}

void AppController::loadGazeModel() {
    const auto m = th::vision::GazeModel::from_string(s8(setting("guard_model")));
    std::lock_guard lk(guard_mu_);
    gaze_ = m ? *m : th::vision::GazeModel{};
}

void AppController::setGuard(const QString& key, const QVariant& v) {
    if (guard_.value(key) == v) return;
    guard_[key] = v;
    emit guardChanged();
}

// Camera on or off: on while something needs it (a Focus block with the guard on, Train it, or
// the Settings check), off otherwise.
void AppController::updateGuard() {
    const bool focus_on = setting("guard_on", "off") == "on" && focus_.value("running").toBool() &&
                          focus_.value("kind").toString() == "focus" && focus_.value("id").toLongLong() != guard_paused_block_;
    const QString why = guard_train_ ? "train" : guard_check_ ? "check" : focus_on ? "focus" : QString();
    if (!focus_on && tracker_.alerting()) {
        tracker_.reset();
        setGuard("alert", false);
        emit guardAlert(false);
    }
    if (why != guard_.value("why").toString()) {
        if (why != "focus") tracker_.reset();
        setGuard("why", why);
    }
    const bool want = !why.isEmpty();
    if (want && !guard_thread_.joinable()) startGuardThread();
    else if (!want && guard_thread_.joinable()) stopGuardThread();
}

void AppController::startGuardThread() {
    loadGazeModel();
    guard_stop_ = false;
    setGuard("active", true);
    setGuard("error", QString());
    setGuard("face", false);
    setGuard("looking", false);
    const std::wstring cam = setting("guard_camera").toStdWString();
    guard_thread_ = std::thread([this, cam] {
        auto post = [this](auto fn) { QMetaObject::invokeMethod(this, fn, Qt::QueuedConnection); };
        th::vision::FaceFinder ff(th::vision::vision_dir());
        if (!ff.ok()) {
            const QString e = q(ff.note());
            post([this, e] { guardStopped(e); });
            return;
        }
        th::vision::Camera camera;
        std::string err;
        if (!camera.open(cam, err)) {
            const QString e = q(err);
            post([this, e] { guardStopped(e); });
            return;
        }
        auto last = std::chrono::steady_clock::now() - std::chrono::seconds(1);
        th::vision::Frame frame;
        while (!guard_stop_) {
            if (!camera.read(frame, err)) {
                const QString e = q(err);
                post([this, e] { guardStopped(e); });
                return;
            }
            const auto now = std::chrono::steady_clock::now();
            if (now - last < std::chrono::milliseconds(200)) continue;   // 5 checks a second
            last = now;
            const auto f = ff.look(frame);
            bool looking = false;
            {
                std::lock_guard lk(guard_mu_);
                if (f) {
                    looking = gaze_.looking(*f);
                    if (calib_phase_ == "look") calib_look_.push_back(*f);
                    else if (calib_phase_ == "away") calib_away_.push_back(*f);
                }
            }
            const bool face = f.has_value();
            post([this, face, looking] { guardSample(face, looking); });
        }
        frame.bgra.clear();
        camera.close();   // the camera light goes off
    });
}

void AppController::stopGuardThread() {
    guard_stop_ = true;
    if (guard_thread_.joinable()) guard_thread_.join();
    setGuard("active", false);
    setGuard("face", false);
    setGuard("looking", false);
}

// The camera stopped by itself (unplugged, blocked, models missing).
void AppController::guardStopped(const QString& error) {
    if (guard_thread_.joinable()) guard_thread_.join();
    setGuard("active", false);
    setGuard("error", error);
    if (guard_train_ || guard_check_ || guard_.value("why") == "focus") emit toast("Focus guard: " + error);
    guard_check_ = false;
    if (guard_train_) {
        guard_train_ = false;
        emit guardTrainFailed(error);
    }
    // Don't retry every second while the block runs: pause it for this block.
    if (focus_.value("running").toBool()) guard_paused_block_ = focus_.value("id").toLongLong();
    updateGuard();
}

void AppController::guardSample(bool face, bool looking) {
    if (!guard_clock_.isValid()) guard_clock_.start();
    const double t = guard_clock_.elapsed() / 1000.0;
    setGuard("face", face);
    setGuard("looking", face && looking);
    if (guard_.value("why").toString() != "focus") return;
    tracker_.grace_s = std::clamp(setting("guard_grace", "8").toInt(), 3, 60);
    const auto e = tracker_.update(t, face && looking);
    setGuard("backFor", tracker_.alerting() ? tracker_.back_for(t) : 0.0);
    if (e == th::vision::Tracker::Event::Alert) {
        setGuard("alert", true);
        emit guardAlert(true);
        sounds_.ting(false);
        if (setting("guard_voice", "on") == "on" && speech_.available()) {
            const QString title = focus_.value("title").toString();
            const QVariantMap step = now_.value("step").toMap();
            QString say = "Focus. " + (title.isEmpty() || title == "Focus time" ? QString("Back to your work.") : "Back to: " + title + ".");
            if (!step.isEmpty() && now_.value("title").toString() == title) say += " Next step: " + step.value("title").toString() + ".";
            if (listener_) listener_->app_speaking(true);
            th::pipeline::Listener* l = listener_.get();
            speech_.say(s8(say), std::clamp(setting("say_task_rate", "0").toInt(), -5, 5), 90, [l] {
                if (l) l->app_speaking(false);
            });
        }
    } else if (e == th::vision::Tracker::Event::Clear) {
        setGuard("alert", false);
        emit guardAlert(false);
    }
}

void AppController::guardCheck(bool on) {
    guard_check_ = on;
    if (on) guard_paused_block_ = 0;
    updateGuard();
}

void AppController::guardBack() {
    tracker_.reset();
    setGuard("alert", false);
    emit guardAlert(false);
}

void AppController::guardPause() {
    guard_paused_block_ = focus_.value("id").toLongLong();
    guardBack();
    updateGuard();
    emit toast("Focus guard is off for this block. The camera is off.");
}

bool AppController::guardTrainStart() {
    {
        std::lock_guard lk(guard_mu_);
        calib_look_.clear();
        calib_away_.clear();
        calib_phase_.clear();
    }
    guard_train_ = true;
    guard_paused_block_ = 0;
    updateGuard();
    return guard_thread_.joinable();
}

void AppController::guardTrainPhase(const QString& phase) {
    std::lock_guard lk(guard_mu_);
    calib_phase_ = s8(phase);
}

QVariantMap AppController::guardTrainFinish() {
    std::vector<th::vision::Features> look, away;
    {
        std::lock_guard lk(guard_mu_);
        calib_phase_.clear();
        look.swap(calib_look_);
        away.swap(calib_away_);
    }
    guard_train_ = false;
    updateGuard();
    std::string note;
    const auto m = th::vision::fit(look, away, note);
    if (m) {
        setSetting("guard_model", q(m->to_string()));
        loadGazeModel();
        setGuard("trained", true);
    }
    return {{"ok", m.has_value()}, {"note", q(note)}, {"look", static_cast<int>(look.size())}, {"away", static_cast<int>(away.size())}};
}

void AppController::guardTrainCancel() {
    {
        std::lock_guard lk(guard_mu_);
        calib_phase_.clear();
        calib_look_.clear();
        calib_away_.clear();
    }
    guard_train_ = false;
    updateGuard();
}

void AppController::guardForget() {
    setSetting("guard_model", "");
    loadGazeModel();
    setGuard("trained", false);
}

void AppController::initGuard() {
    loadGazeModel();
    guard_["trained"] = gaze_.trained;
    guard_["active"] = false;
    guard_["alert"] = false;
    guard_["why"] = QString();
}
