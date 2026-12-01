#pragma once
// The app's listening pipeline (what th_listen does, as a reusable object for the UI):
//
//   mic ("me") + computer audio ("them")  ->  VAD segments  ->  noise removal (CPU)
//     ->  Whisper (GPU, speech priority)  ->  stored line  ->  Laya cleanup (GPU, between)
//     ->  every ~2 minutes of conversation and at Stop: the task organizer reads the recent
//         lines and puts what it finds in the Task Inbox (never straight on your list).
//
// Everything that touches the models or Laya's memory runs on the engine's one GPU thread, so
// corrections ("Send to Laya") are queued there too. Callbacks come from worker threads.

#include <atomic>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "laya/memory.h"
#include "laya/store.h"
#include "tasks/extractor.h"
#include "tasks/planner.h"
#include "voice/voice.h"

namespace th::engine {
class Engine;
class Llm;
}
namespace th::audio {
class Denoiser16k;
struct Segment;
}

namespace th::pipeline {

struct HeardLine {
    std::int64_t id = 0;
    std::string source;     // me | them | file
    double start_s = 0;
    std::string raw;
    double delay_s = 0;     // end of speech -> text
    std::int64_t person = 0;   // a named voice (People), 0 = not recognised
    std::string speaker;       // their name, or "Speaker 2" for an unnamed voice, "" = no voiceprint
};

struct CleanLine {
    std::int64_t id = 0;
    std::string clean;
    bool was_correct = false;
    int rules_used = 0, examples_used = 0;
    double ms = 0;
};

struct ListenOptions {
    bool mic = true, them = true;
    std::wstring mic_id;        // exact microphone (Settings); empty = mic_name or the default real mic
    std::wstring mic_name;      // part of the device name; empty = default real mic
    std::wstring speaker_id;    // which output device's sound is "them" (Settings); empty = default output
    std::wstring app_exe;       // only this app's audio for "them" (e.g. brave.exe); overrides speaker_id
    std::wstring wav;           // play a 16 kHz WAV instead of live audio (tests, demos)
    bool wav_realtime = true;   // false = as fast as the GPU keeps up
    bool wav_loop = false;      // play the WAV again and again until stopped (soak test)
    std::wstring wav_me;        // tests: a second WAV as the microphone, in step with `wav`
    std::string session;        // run id for the lines (a meeting's id); empty = a new run now
    bool echo_guard = true;     // drop mic segments that are only the speakers (Phase 9)
};

struct ListenerCallbacks {
    std::function<void(const std::string&)> status;   // "Loading listener... ✓"
    std::function<void(const std::string&)> log;      // engine detail -> logs\engine.log
    std::function<void(const HeardLine&)> heard;
    std::function<void(const CleanLine&)> cleaned;
    std::function<void(int added, const std::string& error)> tasks_found;
    std::function<void(const std::string&)> stopped;  // reason ("" = you pressed Stop / file ended)
    std::function<void(const std::string&)> notice;   // "Microphone disconnected..." (listening goes on)
};

class Listener {
public:
    explicit Listener(ListenerCallbacks cb);
    ~Listener();
    Listener(const Listener&) = delete;
    Listener& operator=(const Listener&) = delete;

    // Opens your data and preloads every model (blocking: call it off the UI thread).
    bool preload(std::string& error);
    bool ready() const { return ready_; }
    bool has_llm() const;
    std::string engine_summary() const;   // "Max profile · 3072 MB of 4096 MB"

    bool start(const ListenOptions& o, std::string& error);
    void stop();                          // stops capture; the last lines and a final task check finish in the background
    bool listening() const { return listening_; }
    int echoes_dropped() const { return echoes_dropped_; }  // mic segments that were only the speakers
    void wait_idle();                     // until the GPU queue is empty (tests)

    // "Send to Laya": your correction; `done` gets what it learned (on the GPU thread).
    void send_to_laya(std::int64_t line_id, const std::string& fixed, std::function<void(const laya::Lesson&)> done = {},
                      const std::string& note = "");
    // "It's noise": the line and every line with the same words (before and after) are left out.
    // `note` is what you say it is ("fan", "keyboard"). Returns the normalized words, "" on failure.
    std::string mark_noise(std::int64_t line_id, const std::string& note);
    int noise_dropped() const { return noise_dropped_; }  // lines left out as noise since start
    // The sound of a line heard in this run (16 kHz mono, what Whisper got), for "play". Only the
    // last 30 minutes are kept, in memory: never written to disk, gone when the app closes.
    bool line_audio(std::int64_t line_id, std::vector<std::int16_t>& out);
    // Check the conversation for tasks now (also runs by itself every ~2 minutes and at Stop).
    void extract_tasks_now();
    // Any other language-model job (e.g. "Break it down"), queued on the GPU thread behind speech.
    // `between` keeps live speech flowing while it generates. False if no model is loaded.
    bool run_llm(std::function<void(engine::Llm& llm, const std::function<void()>& between)> job);

    // Phase 7: a training run needs the GPU this process holds. release_gpu() unloads every
    // model (refused while listening); reload_gpu() loads them back with the adapters active now.
    bool release_gpu();
    bool reload_gpu(std::string& error);
    bool gpu_loaded() const { return engine_ != nullptr; }
    std::filesystem::path llm_model() const;           // base model file ("" if none)
    void set_laya_version(const std::string& v) { laya_version_ = v; }  // after a hot swap

    tasks::Planner& planner() { return planner_; }
    laya::Store& store() { return store_; }
    // The run id new lines get: the listening run, or a meeting while one runs.
    std::string session() {
        std::lock_guard lk(lines_mu_);
        return session_;
    }
    // Start / end a meeting mid-run: lines from now on carry `s`. What was said before is checked
    // for tasks under the old id first.
    void set_session(const std::string& s);
    int task_interval_s = 120;
    // Voice recognition on "them" lines (Settings > People > Remember voices).
    void set_voices(bool on) { voices_on_ = on; }
    bool voices_ready() const { return voice_ && voice_->ok(); }
    // The app is talking (a spoken task reminder): computer audio heard meanwhile is the app
    // itself, so "Them" speech overlapping it is dropped. on=false ends it (plus a short tail).
    void app_speaking(bool on);

private:
    bool load_engine(std::string& error);
    void capture_loop(ListenOptions o);
    void on_segment(audio::Segment&& s);
    void queue_extraction();

    ListenerCallbacks cb_;
    std::unique_ptr<engine::Engine> engine_;
    std::unique_ptr<audio::Denoiser16k> denoiser_;
    laya::Store store_;
    tasks::Planner planner_;
    std::unique_ptr<laya::Memory> memory_;
    std::vector<std::string> whisper_words_;
    std::string laya_version_ = "none", session_;
    std::atomic<bool> ready_{false}, listening_{false}, stop_{false};
    std::thread capture_;

    std::mutex lines_mu_;
    std::vector<tasks::SpokenLine> lines_;   // this session, clean text once Laya is done
    std::size_t lines_at_last_check_ = 0;
    std::atomic<bool> extraction_queued_{false};
    std::atomic<int> wav_passes_{0};
    std::atomic<int> echoes_dropped_{0};
    std::unique_ptr<voice::Embedder> voice_;
    voice::Clusters clusters_;          // unnamed voices of the run in clusters_session_ (speech thread)
    std::string clusters_session_;
    std::atomic<bool> voices_on_{true};
    std::atomic<std::int64_t> quiet_from_{0}, quiet_until_{0};   // steady_clock ns: the app was talking

    bool is_noise(const std::string& text);  // reloads the noise list when Laya's memory changed
    std::mutex noise_mu_;
    std::vector<std::string> noise_;
    std::int64_t noise_rev_ = -1;
    std::atomic<int> noise_dropped_{0};

    std::mutex audio_mu_;
    std::deque<std::pair<std::int64_t, std::vector<std::int16_t>>> audio_;  // line id -> sound, oldest first
    std::size_t audio_samples_ = 0;
};

}  // namespace th::pipeline
