// TaskHearing.exe — the desktop app (Phase 4 UI, Phase 5 focus tools).
//
//   TaskHearing                     normal start: preloads every model, lives in the tray
//   --data DIR                      another data folder (default %LOCALAPPDATA%\TaskHearing)
//   --no-engine                     tasks and calendar only (no models loaded)
//   --wav FILE [--fast]             Start plays this 16 kHz WAV instead of live audio
//   --start                         press Start as soon as the models are loaded
//   --background                    start in the tray, window hidden ("Start with Windows" uses it)
//   --screenshot DIR                save a PNG of every screen to DIR and quit (for checks)
//   --wait N                        with --screenshot: wait N more seconds first (models, a --wav run)
//   --page N                        open on screen N (0 Today, 1 Live, 2 Meetings, 3 Inbox, 4 Tasks, 5 Calendar, 6 Settings)
//   --train-selftest SLOT FILE      Phase 7 check: Train now -> gate -> live swap -> roll back, the
//                                   way the Settings buttons do it; writes the steps to FILE and quits
//                                   (TH_TRAIN_MAX_STEPS shortens the run)
//
// Ctrl+Shift+D anywhere in Windows opens the parking lot popup.

#include <windows.h>
#include <dwmapi.h>

#include <QAbstractNativeEventFilter>
#include <cmath>
#include <algorithm>
#include <cstdio>
#include <functional>
#include <QAction>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTime>
#include <QIcon>
#include <QMenu>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QImage>
#include <QPainter>
#include <QQuickItem>
#include <QQuickItemGrabResult>
#include <QQuickWindow>
#include <QScreen>
#include <QSystemTrayIcon>
#include <QTimer>

#include "controller.h"
#include "frameless.h"

namespace {

constexpr int kParkHotkey = 0x5448;  // any id; "TH"
constexpr int kMiniHotkey = 0x5449;

// Global hotkeys, even when another app has focus:
//   Ctrl+Shift+D -> the parking lot popup
//   Ctrl+Alt+H   -> Mini mode on / off (back to the full window)
class HotkeyFilter : public QAbstractNativeEventFilter {
public:
    explicit HotkeyFilter(QObject* target) : target_(target) {}
    bool nativeEventFilter(const QByteArray& type, void* message, qintptr*) override {
        if (type != "windows_generic_MSG") return false;
        const MSG* m = static_cast<const MSG*>(message);
        if (m->message == WM_HOTKEY && m->wParam == kParkHotkey) {
            QMetaObject::invokeMethod(target_, "showParking");
            take_keyboard("parkingWindow");
            return true;
        }
        if (m->message == WM_HOTKEY && m->wParam == kMiniHotkey) {
            QMetaObject::invokeMethod(target_, "toggleMini");
            if (QWindow* w = qobject_cast<QWindow*>(target_); w && w->isVisible()) bring_forward(w);
            return true;
        }
        return false;
    }

private:
    // A hotkey press lets this app take the foreground, but Qt's requestActivate() only flashes
    // the taskbar when another program is in front. So the window the hotkey opened is brought
    // forward here, by Windows itself; without it the Park it box shows but Esc and typing still
    // go to the program you were in.
    static void bring_forward(QWindow* w) {
        const HWND h = reinterpret_cast<HWND>(w->winId());
        SetForegroundWindow(h);
        SetFocus(h);
    }
    void take_keyboard(const char* property) {
        if (auto* w = qobject_cast<QWindow*>(target_->property(property).value<QObject*>()); w && w->isVisible())
            bring_forward(w);
    }
    QObject* target_;
};

// All of Settings in one tall picture, rendered off-screen (a window can't be taller than the monitor),
// on the page colour. The page may still be laying out on the first try, so it tries a few times and
// says so on stderr if it can't.
void save_settings_full(QQuickWindow* win, const QString& dir, std::function<void()> next, int tries) {
    QVariant full = 0.0;
    QMetaObject::invokeMethod(win, "scrollSettings", Q_RETURN_ARG(QVariant, full), Q_ARG(QVariant, 0.0));
    QQuickItem* content = nullptr;
    if (auto* sv = win->findChild<QQuickItem*>("settingsScroll"))
        if (auto* fl = sv->property("contentItem").value<QQuickItem*>())
            content = fl->property("contentItem").value<QQuickItem*>();
    auto grab = full.toDouble() > 0 && content ? content->grabToImage() : QSharedPointer<QQuickItemGrabResult>();
    if (!grab) {
        if (tries < 5) {
            QTimer::singleShot(500, win, [=] { save_settings_full(win, dir, next, tries + 1); });
        } else {
            std::fprintf(stderr, "screenshot: couldn't render screen_6_full.png (Settings not laid out)\n");
            next();
        }
        return;
    }
    QObject::connect(grab.data(), &QQuickItemGrabResult::ready, win, [=] {
        const QImage shot = grab->image();
        QImage out(shot.size(), QImage::Format_ARGB32);
        out.fill(win->color());
        QPainter(&out).drawImage(0, 0, shot);
        if (!out.save(QDir(dir).filePath("screen_6_full.png")))
            std::fprintf(stderr, "screenshot: couldn't save screen_6_full.png\n");
        next();
    });
}

// --screenshot, last: the main window at its smallest size, pages 0..3 (min_N.png), then quit.
void save_min(QQuickWindow* win, const QString& dir, int page) {
    win->setProperty("page", page);
    QTimer::singleShot(900, win, [=] {
        win->grabWindow().save(QDir(dir).filePath(QString("min_%1.png").arg(page)));
        if (page < 3) save_min(win, dir, page + 1);
        else QApplication::exit(0);
    });
}

void save_screens(QQuickWindow* win, const QString& dir, int page, int last_page) {
    if (page > last_page) {
        // The two small windows: the Now card and the Ctrl+Shift+D popup.
        auto* card = win->property("nowCardWindow").value<QQuickWindow*>();
        auto* park = win->property("parkingWindow").value<QQuickWindow*>();
        auto* mini = win->property("miniWindow").value<QQuickWindow*>();
        if (card) card->show();
        if (mini) mini->show();
        // The mini clock's Today popup (what one click on the clock opens).
        if (mini) QMetaObject::invokeMethod(mini, "showToday");
        auto* today = mini ? mini->property("todayWindow").value<QQuickWindow*>() : nullptr;
        if (park) QMetaObject::invokeMethod(win, "showParking");
        QTimer::singleShot(900, win, [=] {
            if (card) card->grabWindow().save(QDir(dir).filePath("now_card.png"));
            if (park) park->grabWindow().save(QDir(dir).filePath("parking.png"));
            if (mini) mini->grabWindow().save(QDir(dir).filePath("mini.png"));
            if (mini) {
                mini->setProperty("islandDemo", true);
                mini->grabWindow().save(QDir(dir).filePath("mini_island.png"));
                mini->setProperty("islandDemo", false);
            }
            if (today && today->isVisible()) today->grabWindow().save(QDir(dir).filePath("mini_today.png"));
            // Where each small window landed, so a test can check each is whole on one monitor
            // (geometry.txt: name x,y wxh screen=...).
            QFile g(QDir(dir).filePath("geometry.txt"));
            if (g.open(QIODevice::WriteOnly))
                for (auto [name, w] : {std::pair<const char*, QQuickWindow*>{"mini", mini}, {"mini_today", today},
                                       {"park", park}, {"card", card}})
                    if (w)
                        g.write(QString("%1 %2,%3 %4x%5 screen=%6\n").arg(name).arg(w->x()).arg(w->y()).arg(w->width()).arg(w->height())
                                    .arg(w->screen() ? w->screen()->name() : "?").toUtf8());
            // End of day (eod.png), then a search on Live (live_search.png).
            if (park) park->hide();
            win->setProperty("page", 0);
            QMetaObject::invokeMethod(win, "openEod", Q_ARG(QVariant, QVariant(QString())));
            QTimer::singleShot(1200, win, [=] {
                win->grabWindow().save(QDir(dir).filePath("eod.png"));
                QMetaObject::invokeMethod(win, "editEod");
                QCoreApplication::processEvents();
                win->grabWindow().save(QDir(dir).filePath("eod_edit.png"));
                QMetaObject::invokeMethod(win, "closeEod");
                win->setProperty("page", 1);
                QMetaObject::invokeMethod(win, "searchLive", Q_ARG(QVariant, QVariant(QString("budget"))));
                QTimer::singleShot(1200, win, [=] {
                    win->grabWindow().save(QDir(dir).filePath("live_search.png"));
                    // The focus guard's reminder, shown without the camera (guard.png).
                    auto* guard = win->property("guardWindow").value<QQuickWindow*>();
                    if (!guard) {
                        QApplication::exit(0);
                        return;
                    }
                    guard->setProperty("forceShow", true);
                    QTimer::singleShot(900, win, [=] {
                        guard->grabWindow().save(QDir(dir).filePath("guard.png"));
                        guard->setProperty("forceShow", false);
                        // "Who is speaking?" on Live (name_speaker.png).
                        QMetaObject::invokeMethod(win, "nameSpeakerDemo");
                        QTimer::singleShot(900, win, [=] {
                            win->grabWindow().save(QDir(dir).filePath("name_speaker.png"));
                            QMetaObject::invokeMethod(win, "closeNameSpeaker");
                            // The smallest window (900 x 600): min_0.png .. min_3.png.
                            win->showNormal();
                            win->resize(900, 600);
                            save_min(win, dir, 0);
                        });
                    });
                });
            });
        });
        return;
    }
    win->setProperty("page", page);
    QTimer::singleShot(900, win, [=] {
        win->grabWindow().save(QDir(dir).filePath(QString("screen_%1.png").arg(page)));
        if (page != 6) {
            save_screens(win, dir, page + 1, last_page);
            return;
        }
        // Settings is long: also save all of it in one tall picture (screen_6_full.png).
        save_settings_full(win, dir, [=] { save_screens(win, dir, page + 1, last_page); }, 0);
    });
}

}  // namespace

// Phase 7 "done when": train -> gate -> hot swap with no restart; rollback works.
void run_train_selftest(AppController& c, QQuickWindow* win, const QString& slot, const QString& file) {
    auto* log = new QFile(file);
    log->open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate);
    auto say = [log](const QString& s) {
        log->write((QTime::currentTime().toString("HH:mm:ss ") + s + "\n").toUtf8());
        log->flush();
    };
    auto active = [&c, slot] { return c.trainInfo()["slots"].toMap()[slot].toMap()["active"].toString(); };
    auto* phase = new int(0);
    auto* before = new QString;
    QObject::connect(&c, &AppController::toast, &c, [=](const QString& t) { say("toast: " + t); });
    QObject::connect(&c, &AppController::statusChanged, &c, [=, &c] {
        if (*phase != 0 || !c.ready()) return;
        *phase = 1;
        *before = active();
        say("ready; " + slot + " active before: " + *before);
        QTimer::singleShot(2000, &c, [=, &c] {
            const QString why = c.trainNow(slot);
            say(why.isEmpty() ? "Train now: started" : "Train now refused: " + why);
            if (!why.isEmpty()) QCoreApplication::exit(1);
        });
    });
    QObject::connect(&c, &AppController::trainingChanged, &c, [=, &c] {
        const QVariantMap t = c.training();
        if (*phase == 1 && t["running"].toBool()) {
            static QString last;
            const QString line = t["stage"].toString() + (t["total"].toInt() ? QString(" %1/%2").arg(t["step"].toInt()).arg(t["total"].toInt()) : "");
            if (line != last) say("  " + (last = line));
        }
        if (*phase == 1 && !t["running"].toBool() && !t["message"].toString().isEmpty()) {
            *phase = 2;
            say("finished: " + t["message"].toString());
            say(slot + " active after training: " + active());
            win->setProperty("page", 6);
            QTimer::singleShot(1500, win, [=, &c] {
                // Scroll Settings down to the Training section for the picture.
                if (auto* sv = win->findChild<QQuickItem*>("settingsScroll"))
                    if (auto* fl = sv->property("contentItem").value<QQuickItem*>()) {
                        const double h = fl->property("contentHeight").toDouble() - fl->height();
                        fl->setProperty("contentY", std::max(0.0, h));
                    }
            });
            QTimer::singleShot(2500, win, [=, &c] {
                win->grabWindow().save(QFileInfo(file).absolutePath() + "/train_settings.png");
                const QString e = c.activateVersion(slot, *before);
                say(e.isEmpty() ? "rollback to " + *before + " requested" : "rollback refused: " + e);
                QTimer::singleShot(4000, &c, [=, &c] {
                    say(slot + " active after rollback: " + active());
                    say("DONE");
                    QCoreApplication::exit(0);
                });
            });
        }
    });
}

int main(int argc, char* argv[]) {
    // One copy at a time (two would both load the models and fight over the GPU budget).
    HANDLE single = CreateMutexW(nullptr, TRUE, L"Local\\TaskHearing.App.Single");
    const bool already = GetLastError() == ERROR_ALREADY_EXISTS;

    QApplication app(argc, argv);
    QApplication::setApplicationName("TaskHearing");
    QApplication::setOrganizationName("TaskHearing");
    QApplication::setQuitOnLastWindowClosed(false);
    QQuickStyle::setStyle("TaskHearingStyle");   // src/app/style, on top of Basic

    AppController::Options opt;
    QString screenshot_dir;
    bool auto_start = false, background = false;
    int first_page = 0, wait_s = 0;
    QString selftest_slot, selftest_file;
    const QStringList args = QApplication::arguments();
    for (int i = 1; i < args.size(); ++i) {
        const QString a = args[i];
        auto next = [&] { return i + 1 < args.size() ? args[++i] : QString(); };
        if (a == "--data") qputenv("TASKHEARING_DATA", next().toLocal8Bit());
        else if (a == "--no-engine") opt.load_engine = false;
        else if (a == "--wav") opt.wav = next();
        else if (a == "--fast") opt.wav_fast = true;
        else if (a == "--loop") opt.wav_loop = true;
        else if (a == "--start") auto_start = true;
        else if (a == "--background") background = true;
        else if (a == "--screenshot") screenshot_dir = next();
        else if (a == "--page") first_page = next().toInt();
        else if (a == "--wait") wait_s = next().toInt();
        else if (a == "--train-selftest") {
            selftest_slot = next();
            selftest_file = next();
        }
    }
    // A test copy (TASKHEARING_TEST_INSTANCE=1, with --data and --no-engine) runs beside your own:
    // its own data folder, no models, no GPU. It neither shows nor answers your copy's "show" signal.
    const bool test_copy = qEnvironmentVariable("TASKHEARING_TEST_INSTANCE") == "1" &&
                           qEnvironmentVariableIsSet("TASKHEARING_DATA") && !opt.load_engine;
    // Opening TaskHearing again (Start menu, desktop icon) shows the copy already running in the tray.
    HANDLE show_event = test_copy ? nullptr : CreateEventW(nullptr, FALSE, FALSE, L"Local\\TaskHearing.App.Show");
    if (already && screenshot_dir.isEmpty() && selftest_slot.isEmpty() && !test_copy) {
        if (show_event) SetEvent(show_event);
        return 0;  // the running copy stays in charge
    }

    // The QML module is built with NO_RESOURCE_TARGET_PATH, so its files sit at the root (":/icons/...").
    QIcon icon(":/icons/taskhearing.png");
    if (icon.isNull()) icon = QIcon(QApplication::applicationDirPath() + "/taskhearing.png");
    QApplication::setWindowIcon(icon);
    AppController controller(opt);

    // A test copy never keeps the foreground: whatever you were using gets it back (below).
    const HWND your_window = test_copy ? GetForegroundWindow() : nullptr;
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("app", &controller);
    engine.loadFromModule("TaskHearing", "Main");
    if (engine.rootObjects().isEmpty()) return 1;
    auto* win = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
    win->setProperty("page", first_page);
    if (!screenshot_dir.isEmpty()) win->setProperty("screenshotMode", true);
    make_frameless(win);   // no Windows title bar; Main.qml draws the window buttons
    if (test_copy) {
        // Its other windows (Now card, mini clock) show without activating, the main window goes
        // behind your windows, and your window is active again, so your clicks and keys stay yours.
        for (QWindow* w : QGuiApplication::allWindows()) w->setProperty("_q_showWithoutActivating", true);
        QTimer::singleShot(0, win, [win, your_window] {
            SetWindowPos(reinterpret_cast<HWND>(win->winId()), HWND_BOTTOM, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            if (your_window && IsWindow(your_window)) SetForegroundWindow(your_window);
        });
    }

    // Tray: the app keeps running (alarms!) when the window is closed.
    QSystemTrayIcon tray(icon);
    QMenu menu;
    QAction* open = menu.addAction("Open TaskHearing");
    QAction* listen = menu.addAction("Start listening");
    QAction* now_card = menu.addAction("Show the Now card");
    QAction* mini = menu.addAction("Mini mode (Ctrl+Alt+H)");
    QAction* park = menu.addAction("Park a thought (Ctrl+Shift+D)");
    menu.addSeparator();
    QAction* quit = menu.addAction("Quit (alarms stop)");
    QObject::connect(open, &QAction::triggered, win, [win] {
        win->show();
        win->raise();
        win->requestActivate();
    });
    QObject::connect(now_card, &QAction::triggered, win, [win, &controller] {
        controller.setSetting("now_card", "on");
        win->setProperty("nowCardWanted", false);  // re-shows it even if it was closed with ✕
        win->setProperty("nowCardWanted", true);
    });
    QObject::connect(mini, &QAction::triggered, win, [win] { QMetaObject::invokeMethod(win, "setMini", Q_ARG(QVariant, true)); });
    // Windows 11: keep the mini card square (no rounded corners; see MiniBar.qml).
    if (auto* m = win->property("miniWindow").value<QQuickWindow*>()) {
        const DWORD round = 1;  // DWMWCP_DONOTROUND
        DwmSetWindowAttribute(reinterpret_cast<HWND>(m->winId()), 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &round, sizeof(round));
    }
    QObject::connect(park, &QAction::triggered, win, [win] { QMetaObject::invokeMethod(win, "showParking"); });
    QObject::connect(listen, &QAction::triggered, &controller, [&] { controller.listening() ? controller.stop() : controller.start(); });
    QObject::connect(&controller, &AppController::listeningChanged, &menu,
                     [&] { listen->setText(controller.listening() ? "Stop listening" : "Start listening"); });
    QObject::connect(quit, &QAction::triggered, &app, [&] {
        win->setProperty("quitting", true);
        QApplication::quit();
    });
    QObject::connect(&tray, &QSystemTrayIcon::activated, win, [win](QSystemTrayIcon::ActivationReason r) {
        if (r == QSystemTrayIcon::Trigger || r == QSystemTrayIcon::DoubleClick) {
            win->show();
            win->raise();
            win->requestActivate();
        }
    });
    tray.setContextMenu(&menu);
    tray.setToolTip("TaskHearing");
    if (screenshot_dir.isEmpty()) tray.show();
    controller.setTray(&tray);
    if (background && screenshot_dir.isEmpty()) QTimer::singleShot(0, win, [win] { win->hide(); });
    // Hidden in the tray: drop the window's GPU textures and caches, then give the RAM back.
    QObject::connect(win, &QWindow::visibleChanged, &controller, [win, &controller](bool shown) {
        if (shown || controller.setting("low_ram", "on") != "on") return;
        win->releaseResources();
        QTimer::singleShot(1000, &controller, [&controller] { controller.trimRam(); });
    });
    QTimer show_poll;
    if (show_event) {
        QObject::connect(&show_poll, &QTimer::timeout, win, [win, show_event] {
            if (WaitForSingleObject(show_event, 0) == WAIT_OBJECT_0) {
                win->show();
                if (win->visibility() == QWindow::Minimized) win->showNormal();
                win->raise();
                win->requestActivate();
            }
        });
        show_poll.start(400);
    }

    // Messages also go to the debug log (visible with QT_FORCE_STDERR_LOGGING=1).
    QObject::connect(&controller, &AppController::toast, [](const QString& t) { qInfo("toast: %s", qPrintable(t)); });
    QObject::connect(&controller, &AppController::statusChanged, [&controller] { qInfo("status: %s", qPrintable(controller.status())); });
    if (auto_start) {
        auto* conn = new QMetaObject::Connection;
        *conn = QObject::connect(&controller, &AppController::statusChanged, &controller, [&controller, conn] {
            if (controller.ready()) {
                QObject::disconnect(*conn);
                delete conn;
                controller.start();
            }
        });
    }
    if (!screenshot_dir.isEmpty()) {
        QDir().mkpath(screenshot_dir);
        QTimer::singleShot(1500 + wait_s * 1000, win, [=] { save_screens(win, screenshot_dir, 0, 6); });
    }
    if (!selftest_slot.isEmpty()) run_train_selftest(controller, win, selftest_slot, selftest_file);
    HotkeyFilter hotkeys(win);
    bool hotkey_ok = false, mini_key_ok = false;
    if (screenshot_dir.isEmpty() && !test_copy) {   // a test copy leaves your hotkey alone
        // Thread-level hotkey (no window): WM_HOTKEY arrives in this thread's message queue.
        hotkey_ok = RegisterHotKey(nullptr, kParkHotkey, MOD_CONTROL | MOD_SHIFT | MOD_NOREPEAT, 'D') != 0;
        mini_key_ok = RegisterHotKey(nullptr, kMiniHotkey, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'H') != 0;
        if (hotkey_ok || mini_key_ok) app.installNativeEventFilter(&hotkeys);
        if (!hotkey_ok) qInfo("Ctrl+Shift+D is taken by another app; the parking lot is still on the Today screen.");
        if (!mini_key_ok) qInfo("Ctrl+Alt+H is taken by another app; Mini mode is still on the top bar, Ctrl+M and the tray.");
        win->setProperty("miniHotkey", mini_key_ok);
    }
    const int rc = QApplication::exec();
    if (hotkey_ok) UnregisterHotKey(nullptr, kParkHotkey);
    if (mini_key_ok) UnregisterHotKey(nullptr, kMiniHotkey);
    if (single) CloseHandle(single);
    if (show_event) CloseHandle(show_event);
    return rc;
}
