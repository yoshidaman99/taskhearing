#pragma once
// The bridge between the QML screens and the C++ core: listening pipeline, Laya, Task Inbox,
// tasks, calendar, alarms and toasts. Every list the UI shows is re-read from the database when
// `revision` moves, so all screens agree.

#include <QByteArray>
#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <QSet>
#include <QStringList>
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

#include "focus/eod.h"
#include "focus/focus.h"
#include "laya/store.h"
#include "notify/sound.h"
#include "notify/speech.h"
#include "notify/toast.h"
#include "pipeline/listener.h"
#include "vision/attention.h"

class QSystemTrayIcon;
class QProcess;
namespace th::gcal { class Sync; }

class AppController : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(bool ready READ ready NOTIFY statusChanged)
    Q_PROPERTY(bool reduceMotion READ reduceMotion CONSTANT)   // Windows "Animation effects" off
    Q_PROPERTY(bool listening READ listening NOTIFY listeningChanged)
    // The meeting you started and haven't ended: {} or {session, title, started (ISO), audio}.
    Q_PROPERTY(QVariantMap runningMeeting READ runningMeeting NOTIFY meetingStateChanged)
    Q_PROPERTY(int revision READ revision NOTIFY revisionChanged)
    Q_PROPERTY(int inboxCount READ inboxCount NOTIFY revisionChanged)
    Q_PROPERTY(QVariantList alarms READ alarms NOTIFY alarmsChanged)
    Q_PROPERTY(QString todayText READ todayText NOTIFY revisionChanged)
    // Focus / ADHD tools
    Q_PROPERTY(QVariantMap focus READ focus NOTIFY focusChanged)          // the running block, if any
    Q_PROPERTY(QVariantMap nowTask READ nowTask NOTIFY nowChanged)        // what the Now card shows
    Q_PROPERTY(QString transition READ transition NOTIFY nowChanged)      // "Team sync in 8 min"
    Q_PROPERTY(bool ambient READ ambient WRITE setAmbient NOTIFY focusChanged)
    // Phase 7 training: {running, slot, stage, step, total, loss, message}
    Q_PROPERTY(QVariantMap training READ training NOTIFY trainingChanged)
    // Focus guard: {active, why (focus|train|check|""), face, looking, alert, backFor, trained, error}
    Q_PROPERTY(QVariantMap guard READ guard NOTIFY guardChanged)

public:
    struct Options {
        bool load_engine = true;
        QString wav;            // play this file when Start is pressed (demos, tests)
        bool wav_fast = false;
        bool wav_loop = false;  // --loop: replay the WAV until stopped (soak test)
    };
    explicit AppController(Options o, QObject* parent = nullptr);
    ~AppController() override;

    QString status() const { return status_; }
    bool ready() const { return ready_; }
    bool reduceMotion() const;
    bool listening() const { return listening_; }
    int revision() const { return revision_; }
    int inboxCount() const;
    QVariantList alarms() const { return alarms_; }
    QString todayText() const;
    void setTray(QSystemTrayIcon* tray) { tray_ = tray; }

    // Listening and Laya
    Q_INVOKABLE void start();
    Q_INVOKABLE void stop();
    Q_INVOKABLE bool sendToLaya(qint64 lineId, const QString& fixed, const QString& note = QString());
    Q_INVOKABLE bool lineExists(qint64 lineId);
    // "It's noise": hides the line and every line with the same words from now on. Returns those
    // words (normalized) so the page can hide the copies it shows, "" if it failed.
    Q_INVOKABLE QString markNoise(qint64 lineId, const QString& note);
    Q_INVOKABLE QVariantList noisePhrases();               // [{phrase, example, note, hits, added}]
    Q_INVOKABLE bool removeNoise(const QString& phrase);
    // Plays a line heard in this run (kept in memory for 30 minutes). Returns its length in
    // seconds, 0 if its sound is no longer kept.
    Q_INVOKABLE double playLine(qint64 lineId);
    Q_INVOKABLE void stopPlayback();
    Q_INVOKABLE QString normWords(const QString& text) const;  // what noise matching compares
    Q_INVOKABLE void copyText(const QString& text);            // to the Windows clipboard
    // The time now in an IANA zone ("Europe/London"), in your short time format; "" if unknown.
    Q_INVOKABLE QString zoneTime(const QString& zone) const;
    // Where a w x h window goes, always fully on ONE monitor (never across two): `saved` ("x,y")
    // if that spot is on a monitor connected now (pulled in if it hangs off the edge); otherwise
    // `fallback`: "center" = middle of the main monitor, "corner" = its bottom-right corner,
    // "main-top" = main monitor, upper third, "mouse" = the monitor under the mouse, upper third.
    // Returns {x, y}.
    Q_INVOKABLE QVariantMap placeWindow(int w, int h, const QString& saved, const QString& fallback = "center") const;
    // A w x h popup next to the rectangle (ax, ay, aw, ah): centred above it, or below when there
    // is no room above, kept whole on that rectangle's monitor. Returns {x, y, above}.
    Q_INVOKABLE QVariantMap placeNear(int w, int h, int ax, int ay, int aw, int ah) const;
    // "Start with Windows": TaskHearing --background in HKCU\...\Run (tray only, no window).
    Q_INVOKABLE bool startWithWindows() const;
    Q_INVOKABLE bool setStartWithWindows(bool on);
    // RAM: give pages touched once (model loading, CUDA start-up) back to Windows. Runs every minute
    // when setting low_ram is on (default). ramMB = this process's working set now.
    Q_INVOKABLE void trimRam();
    Q_INVOKABLE double ramMB() const;
    Q_INVOKABLE void extractNow();
    Q_INVOKABLE QVariantList recentLines(int n);

    // Task Inbox
    Q_INVOKABLE QVariantList inbox();
    Q_INVOKABLE bool accept(qint64 id, const QString& title, const QString& due, const QString& priority);
    Q_INVOKABLE bool reject(qint64 id);

    // Tasks
    Q_INVOKABLE QVariantList tasks(bool includeDone);
    Q_INVOKABLE bool addTask(const QString& title, const QString& due, const QString& priority);
    Q_INVOKABLE bool updateTask(qint64 id, const QString& title, const QString& due, const QString& priority, bool locked);
    Q_INVOKABLE bool setDone(qint64 id, bool done);
    Q_INVOKABLE bool setLocked(qint64 id, bool locked);
    Q_INVOKABLE bool deleteTask(qint64 id);

    // Calendar
    Q_INVOKABLE QVariantList monthCells(int year, int month);   // 42 days, Monday first
    Q_INVOKABLE QVariantList agenda(const QString& fromDate, int days);
    Q_INVOKABLE QVariantMap eventInfo(qint64 id);
    Q_INVOKABLE bool saveEvent(qint64 id, const QString& title, const QString& start, const QString& end, const QString& rrule,
                               const QVariantList& reminderMinutes, bool persistent);
    Q_INVOKABLE bool deleteEvent(qint64 id);
    Q_INVOKABLE QString importIcs(const QUrl& file);
    Q_INVOKABLE QString exportIcs(const QUrl& file);

    // Dates typed or spoken: "friday 3pm", "tomorrow", "2026-12-05 10:30" -> "YYYY-MM-DD[ HH:MM]" or "".
    Q_INVOKABLE QString parseDue(const QString& text) const;
    Q_INVOKABLE QString friendly(const QString& local) const;
    Q_INVOKABLE QString repeatText(const QString& rrule) const;

    // Alarms
    Q_INVOKABLE void snooze(qint64 reminderId, const QString& choice);
    Q_INVOKABLE void alarmDone(qint64 reminderId);
    Q_INVOKABLE void checkAlarms();

    // Focus / ADHD tools (focus_controller.cpp)
    QVariantMap focus() const { return focus_; }
    QVariantMap nowTask() const { return now_; }
    QString transition() const { return transition_; }
    bool ambient() const { return sounds_.ambient(); }
    void setAmbient(bool on);

    Q_INVOKABLE QVariantList top3();                       // today's Top 3 with progress
    Q_INVOKABLE QVariantList top3Candidates();             // open tasks to pick from, most urgent first
    Q_INVOKABLE bool addTop3(qint64 taskId);
    Q_INVOKABLE bool removeTop3(qint64 taskId);
    Q_INVOKABLE bool moveTop3(qint64 taskId, int index);
    Q_INVOKABLE QVariantMap taskDetail(qint64 taskId);     // task + estimate + first step + steps
    Q_INVOKABLE bool savePlan(qint64 taskId, int estimateMin, const QString& firstStep);
    Q_INVOKABLE bool saveSteps(qint64 taskId, const QVariantList& steps);   // [{title, minutes, done}]
    Q_INVOKABLE bool setStepDone(qint64 stepId, bool done);
    Q_INVOKABLE bool breakDown(qint64 taskId);             // async: breakdownReady / breakdownFailed
    Q_INVOKABLE bool startFocus(qint64 taskId, int minutes, bool flow);
    Q_INVOKABLE bool justStart(qint64 taskId);             // 5 minutes, stop any time
    Q_INVOKABLE bool startBreak(int minutes);
    Q_INVOKABLE void stopFocus();                          // ends it (and a paused one)
    Q_INVOKABLE void pauseFocus();                         // stops the clock where it is
    Q_INVOKABLE bool resumeFocus();                        // carries on from the paused time
    Q_INVOKABLE void extendFocus(int minutes);
    Q_INVOKABLE bool completeNow();                        // Now card "Done": the step, or the task
    Q_INVOKABLE bool park(const QString& text);
    Q_INVOKABLE QVariantList parked();
    Q_INVOKABLE bool parkedToTask(qint64 id);
    Q_INVOKABLE bool parkedDone(qint64 id);
    Q_INVOKABLE QVariantMap streak();
    Q_INVOKABLE QString estimateHint();
    Q_INVOKABLE QString setting(const QString& key, const QString& fallback = QString());
    Q_INVOKABLE bool setSetting(const QString& key, const QString& value);
    Q_INVOKABLE QVariantMap audioDevices();                // mics, speakers, apps playing sound
    Q_INVOKABLE void playChime() { sounds_.chime(); }
    // Spoken task reminder during Focus (Settings > Focus): says the task and its next step.
    Q_INVOKABLE bool sayTask();                // now, as a test; false if Windows has no voice
    Q_INVOKABLE bool speechAvailable() const { return speech_.available(); }
    Q_INVOKABLE void playTing();   // Settings "Test": the 1-minute ting, then three countdown ticks
    Q_INVOKABLE void rememberForeground();                 // before the Ctrl+Shift+D popup
    Q_INVOKABLE void restoreForeground();                  // after it: back to what you were doing

    // Brave extension (Phase 6)
    Q_INVOKABLE QVariantMap braveInfo();                   // helper registered? where is the extension folder?
    Q_INVOKABLE QString registerBrave(bool on);            // th_native_host --install / --uninstall
    Q_INVOKABLE void openExtensionFolder();

    // Training Laya and the task organizer (train_controller.cpp, Phase 7)
    QVariantMap training() const { return training_; }
    Q_INVOKABLE QVariantMap trainInfo();                         // ready?, versions per slot, auto-train settings
    Q_INVOKABLE QString trainNow(const QString& slot);           // "" if started, else why not
    Q_INVOKABLE void cancelTraining();
    Q_INVOKABLE QString activateVersion(const QString& slot, const QString& version);  // switch / roll back, live

    // Meetings (meeting_controller.cpp): the meetings you start, their transcript, tasks, notes, summary.
    QVariantMap runningMeeting();
    // Starts a meeting (and listening, if it is off and the models are loaded). Returns its id.
    Q_INVOKABLE QString startMeeting(const QString& title = QString());
    Q_INVOKABLE void endMeeting();
    // When it started and ended, typed as "2026-11-26 10:00" (Edit). "" if fine, else what's wrong.
    Q_INVOKABLE QString setMeetingTimes(const QString& session, const QString& started, const QString& ended);
    Q_INVOKABLE QVariantList meetings(const QString& search = QString());   // newest first
    Q_INVOKABLE QVariantMap meeting(const QString& session);   // + transcript [{who, text, at}], tasks
    // Saves what you typed. If you changed a summary Laya wrote, your version is kept as a lesson.
    Q_INVOKABLE bool saveMeeting(const QString& session, const QString& title, const QString& summary,
                                 const QStringList& points, const QString& notes, const QString& people = QString());
    // How summaries should be written: {people, focus, lessons (how many of your rewrites Laya reads)}.
    Q_INVOKABLE QVariantMap summaryFocus();
    Q_INVOKABLE bool setSummaryFocus(const QString& people, const QString& focus);
    Q_INVOKABLE bool deleteMeeting(const QString& session);
    Q_INVOKABLE bool summarizeMeeting(const QString& session);   // async: meetingSummaryReady / Failed
    Q_INVOKABLE QString meetingText(const QString& session);     // notes + transcript as plain text

    // People (people_controller.cpp): names on "Them" lines, recognised voices, Live search.
    Q_INVOKABLE QVariantList people();                    // [{id, name, samples, lines, hasVoice}]
    Q_INVOKABLE QVariantMap lineSpeaker(qint64 lineId);   // {speaker, personId, tag, sameVoice, runThem, hasVoice}
    Q_INVOKABLE QStringList speakersOf(const QVariantList& lineIds);   // "Me", "Sam", "Speaker 2", "Them"
    // scope: "line" | "voice" (this unnamed voice in the run) | "run" (every Them line of the run).
    // An empty name puts the lines back to "Them". Returns {ok, count, learned, name, error}.
    Q_INVOKABLE QVariantMap nameSpeaker(qint64 lineId, const QString& name, const QString& scope);
    Q_INVOKABLE QString renamePerson(qint64 id, const QString& name);   // "" if done, else why not
    Q_INVOKABLE bool deletePerson(qint64 id);
    Q_INVOKABLE bool forgetVoice(qint64 id);
    Q_INVOKABLE bool rememberVoices();
    Q_INVOKABLE void setRememberVoices(bool on);
    Q_INVOKABLE bool voiceReady() const;                  // the voice model is loaded
    // Everything heard, newest first. personId: -1 anyone, 0 = me, >0 that person.
    Q_INVOKABLE QVariantList searchLines(const QString& words, qint64 personId);
    Q_INVOKABLE QVariantList linesAround(qint64 lineId);  // 3 lines before and after, {hit} marks it

    // Focus guard (guard_controller.cpp): the camera during Focus blocks.
    QVariantMap guard() const { return guard_; }
    Q_INVOKABLE bool guardAvailable() const;             // the face models are installed
    Q_INVOKABLE QVariantList guardCameras();             // [{id, name}]
    Q_INVOKABLE void guardCheck(bool on);                // Settings: camera on to see if it finds you
    Q_INVOKABLE void guardBack();                        // "I'm back": close the Focus window
    Q_INVOKABLE void guardPause();                       // off for the rest of this block
    Q_INVOKABLE bool guardTrainStart();                  // camera on for "Train it"
    Q_INVOKABLE void guardTrainPhase(const QString& phase);   // "look" | "away" | "" (collect nothing)
    Q_INVOKABLE QVariantMap guardTrainFinish();          // fits and saves: {ok, note, look, away}
    Q_INVOKABLE void guardTrainCancel();
    Q_INVOKABLE void guardForget();                      // back to the default model

    // End of day (eod_controller.cpp). day = "YYYY-MM-DD", "" = today.
    Q_INVOKABLE QVariantMap endOfDay(const QString& day = QString());
    Q_INVOKABLE bool writeDaySummary(const QString& day = QString());   // Laya, async: eodChanged
    Q_INVOKABLE void saveDaySummary(const QString& day, const QString& text);   // yours; "" = back to the records
    Q_INVOKABLE bool fixDayGrammar(const QString& day, const QString& text);    // Laya, async: eodGrammarFixed
    Q_INVOKABLE QString eodText(const QString& day = QString());        // for Copy
    Q_INVOKABLE QString eodTomorrow(qint64 taskId, const QString& day = QString());   // "" if moved
    Q_INVOKABLE bool eodDrop(qint64 taskId, const QString& day = QString());
    Q_INVOKABLE void eodDone(const QString& day = QString());

    // Google Calendar (gcal_controller.cpp): all network calls are made by th_gcal.exe.
    Q_INVOKABLE QVariantMap gcalInfo();  // {connected, account, clientId, hasSecret, lastSync, lastResult, busy, helper}
    Q_INVOKABLE bool gcalSaveClient(const QString& clientId, const QString& clientSecret);
    Q_INVOKABLE void gcalConnect();
    Q_INVOKABLE void gcalSync();
    Q_INVOKABLE void gcalDisconnect();

    th::tasks::Planner* planner() { return planner_; }

signals:
    void statusChanged();
    void listeningChanged();
    void revisionChanged();
    void alarmsChanged();
    void lineHeard(qint64 id, const QString& source, const QString& raw, double delay, const QString& speaker);
    void lineCleaned(qint64 id, const QString& clean, bool wasCorrect);
    void lesson(const QString& text);
    void tasksFound(int added);
    void toast(const QString& text);
    void focusChanged();
    void nowChanged();
    void focusEnded(const QString& kind, bool flow);      // a block or break reached its time
    void breakdownReady(qint64 taskId, const QVariantList& steps, int totalMin);
    void breakdownFailed(qint64 taskId, const QString& error);
    void celebrate(const QString& what);                  // a task or step finished
    void trainingChanged();
    void gcalDone(bool ok, const QString& text);
    void meetingsChanged();
    void meetingStateChanged();
    void peopleChanged();
    void guardChanged();
    void guardAlert(bool on);              // the Focus window comes up / goes away
    void guardTrainFailed(const QString& error);
    void eodDue(const QString& day);       // time for the end-of-day summary (or a missed one)
    void eodChanged(const QString& day);
    void eodGrammarFixed(const QString& day, const QString& text, const QString& error);
    void meetingSummaryReady(const QString& session);
    void meetingSummaryFailed(const QString& session, const QString& error);         // text "" = started

private:
    QByteArray playing_;  // the WAV PlaySound is playing from memory (must outlive the playback)
    void setStatus(const QString& s);
    void pollRevision();
    void handleToast(const th::notify::ToastAction& a);
    void removeAlarm(qint64 reminderId);
    void focusTick();          // every second: the running block, the Now card
    void checkTransitions();   // every 15 s: "next event in 10 / 2 minutes"
    void refreshNow();
    void initFocus();
    void handleBridgeRequests();   // "Listen to this tab's meeting" from Brave
    void initTraining();
    void trainTick();              // every 5 s: live swap if active.txt changed; idle auto-train
    void trainJob(std::string slot, bool automatic);
    void setTraining(const QVariantMap& m);
    QString train_when();                       // idle | window | daily
    bool trainTimeAllowed(int& idle_needed);    // the schedule in Settings allows starting now?
    void updateKeepAwake(bool wanted);          // SetThreadExecutionState while training is wanted
    bool keeping_awake_ = false;
    bool hotSwap(const std::string& slot, const std::string& version, QString& error);

    Options opt_;
    std::unique_ptr<th::pipeline::Listener> listener_;
    th::tasks::Planner own_planner_;       // the UI's own connection (the listener has another)
    th::tasks::Planner* planner_ = &own_planner_;
    th::laya::Store store_;
    th::notify::Toaster toaster_;
    bool toasts_ok_ = false;
    std::thread loader_;
    QString status_;
    bool ready_ = false, listening_ = false;
    int revision_ = 0;
    qint64 db_rev_ = -1;
    QVariantList alarms_;
    QTimer poll_, alarm_timer_, trim_timer_;
    QSystemTrayIcon* tray_ = nullptr;

    th::focus::Focus focus_db_{own_planner_};
    th::notify::Sounds sounds_;
    th::notify::Speech speech_;
    qint64 say_block_ = 0;     // the block the reminder slots belong to
    qint64 say_slot_ = 0;      // the last reminder said in it (minutes / interval)
    QString reminderText() const;
    QVariantMap focus_, now_;
    QString transition_;
    QTimer focus_timer_;
    bool time_up_told_ = false, long_flow_told_ = false;
    // "Almost done" sounds: which block, whether the 1-minute ting played, the last tick second.
    qint64 warn_session_ = 0, last_tick_left_ = -1;
    bool minute_warned_ = false;
    // Study-with-me sound started by a focus block (and which block), so only that is stopped.
    bool ambient_by_focus_ = false;
    qint64 ambient_block_ = 0;
    void* saved_foreground_ = nullptr;
    std::string listen_app_once_;  // the next Start listens to only this app (from Brave)

    QVariantMap training_;
    std::thread train_thread_;
    std::atomic<bool> train_cancel_{false}, training_running_{false};
    QTimer train_timer_;
    std::map<std::string, std::string> live_version_;   // what each slot runs now in this process
    int train_ticks_ = 0;

    QVariantMap meetingMap(const th::laya::Meeting& m) const;
    QSet<QString> summarizing_;   // meetings Laya is summarizing now
    std::string meeting_run_;            // the running meeting's id ("" if none)
    bool meeting_started_listening_ = false;   // listening was off: End meeting stops it again

    std::map<std::int64_t, std::string> personNames();
    QString speakerOf(const th::laya::Line& l, const std::map<std::int64_t, std::string>& names) const;

    void initGuard();
    void updateGuard();
    void startGuardThread();
    void stopGuardThread();
    void guardStopped(const QString& error);
    void guardSample(bool face, bool looking);
    void loadGazeModel();
    void setGuard(const QString& key, const QVariant& v);
    QVariantMap guard_;
    std::thread guard_thread_;
    std::atomic<bool> guard_stop_{false};
    std::mutex guard_mu_;                      // gaze_, calib_*
    th::vision::GazeModel gaze_;
    std::string calib_phase_;
    std::vector<th::vision::Features> calib_look_, calib_away_;
    th::vision::Tracker tracker_;
    QElapsedTimer guard_clock_;
    bool guard_train_ = false, guard_check_ = false;
    qint64 guard_paused_block_ = 0;

    th::focus::EodReport eodReport(const QString& day);
    void initEod();
    void checkEod();
    QTimer eod_timer_;
    QSet<QString> eod_writing_;

    th::gcal::Sync& gcal();
    void initGcal();
    void runGcal(const QString& cmd);
    std::unique_ptr<th::gcal::Sync> gcal_;
    QProcess* gcal_proc_ = nullptr;
    QTimer gcal_timer_, gcal_soon_;
    QString events_sig_;
};
