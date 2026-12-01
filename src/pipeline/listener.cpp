#include "pipeline/listener.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <map>

#include "audio/deep_filter.h"
#include "audio/echo_guard.h"
#include "audio/live_source.h"
#include "audio/process_util.h"
#include "audio/segmenter.h"
#include "audio/silero_vad.h"
#include "audio/wasapi_capture.h"
#include "audio/wav_writer.h"
#include "engine/engine.h"
#include "laya/app_setup.h"
#include "laya/laya.h"
#include "laya/text.h"

namespace th::pipeline {

using namespace th::audio;
using Clock = std::chrono::steady_clock;

namespace {
laya::AppPaths& paths() {
    static laya::AppPaths p = laya::app_paths();
    return p;
}
}  // namespace

Listener::Listener(ListenerCallbacks cb) : cb_(std::move(cb)) {}

Listener::~Listener() {
    stop();
    if (engine_) engine_->scheduler().drain();
}

bool Listener::has_llm() const { return engine_ && engine_->llm(); }

std::string Listener::engine_summary() const {
    if (!engine_) return "not loaded";
    char b[160];
    std::snprintf(b, sizeof(b), "%s profile · %.0f MB on the GPU (cap 4096 MB)", engine_->status().profile.c_str(), engine_->status().total_mb);
    return b;
}

bool Listener::preload(std::string& error) {
    auto status = [&](const std::string& s) {
        if (cb_.status) cb_.status(s);
    };
    auto log = [&](const std::string& s) {
        if (cb_.log) cb_.log(s);
    };
    const auto& p = paths();
    status("Opening your data...");
    if (!store_.open(p.db, error) || !planner_.open(p.db, error)) return false;
    memory_ = std::make_unique<laya::Memory>(store_);
    memory_->refresh(true);

    status("Loading listener...");
    if (!load_engine(error)) return false;

    status("Loading noise filter...");
    std::string note;
    if (const auto vm = voice::model_path(); !vm.empty()) {
        status("Loading voice recognition...");
        voice_ = std::make_unique<voice::Embedder>(vm);
        if (!voice_->ok() && cb_.log) cb_.log("voice model: " + voice_->note());
    }
    auto df = DeepFilter::load(p.audio_models / "audio" / "dfn3", Device::Cpu, error, note);
    if (df) denoiser_ = std::make_unique<Denoiser16k>(std::move(df));
    error.clear();  // noise removal is optional
    ready_ = true;
    status(std::string("Listener ✓ · Laya ") + (has_llm() ? "✓" : "off") + " · Tasks " + (has_llm() ? "✓" : "off") +
           " · Noise filter " + (denoiser_ ? "✓" : "off") + " · Ready");
    return true;
}

bool Listener::load_engine(std::string& error) {
    auto log = [&](const std::string& s) {
        if (cb_.log) cb_.log(s);
    };
    const auto& p = paths();
    std::map<std::string, std::string> versions;
    engine::EngineConfig cfg = laya::make_engine_config(p, log, &versions);
    auto e = std::make_unique<engine::Engine>();
    if (!e->start(cfg, log, error)) return false;
    laya_version_ = versions.count("laya") ? versions["laya"] : "none";
    whisper_words_ = memory_->whisper_words();
    e->whisper().set_prompt(engine::slang_prompt(whisper_words_, p.slang_file));
    engine_ = std::move(e);
    return true;
}

bool Listener::release_gpu() {
    if (listening_) return false;
    if (capture_.joinable()) capture_.join();
    if (!engine_) return true;
    ready_ = false;
    engine_->scheduler().drain();
    engine_.reset();
    return true;
}

bool Listener::reload_gpu(std::string& error) {
    if (engine_) return true;
    if (!memory_) {
        error = "not loaded yet";
        return false;
    }
    if (!load_engine(error)) return false;
    ready_ = true;
    return true;
}

std::filesystem::path Listener::llm_model() const {
    return engine_ && engine_->llm() ? engine_->status().llm_model : std::filesystem::path();
}

bool Listener::start(const ListenOptions& o, std::string& error) {
    if (!ready_) {
        error = "still loading";
        return false;
    }
    if (listening_) return true;
    if (capture_.joinable()) capture_.join();
    {
        std::lock_guard lk(lines_mu_);
        session_ = o.session.empty() ? laya::now_local() : o.session;
        lines_.clear();
        lines_at_last_check_ = 0;
    }
    // Open the devices here so a failure is reported to the caller.
    stop_ = false;
    listening_ = true;
    std::promise<std::string> started;
    auto fut = started.get_future();
    capture_ = std::thread([this, o, pr = std::move(started)]() mutable {
        std::string err;
        std::string note;
        const auto vad_model = paths().audio_models / "audio" / "silero_vad.onnx";
        auto seg_cb = [this](Segment&& s) { on_segment(std::move(s)); };
        std::string reason;
        auto last_check = Clock::now();
        auto maybe_extract = [&] {
            if (std::chrono::duration<double>(Clock::now() - last_check).count() >= task_interval_s) {
                last_check = Clock::now();
                queue_extraction();
            }
        };
        if (!o.wav.empty()) {
            std::vector<float> x;
            int rate = 0;
            if (!read_wav_mono(o.wav, x, rate) || rate != kSampleRate) {
                pr.set_value("Need a 16 kHz mono WAV file.");
                listening_ = false;
                return;
            }
            // wav_me (echo test): a second file is the microphone, in step with the first, and goes
            // through the same echo guard as live audio (times = position in the files).
            std::vector<float> me;
            if (!o.wav_me.empty() && (!read_wav_mono(o.wav_me, me, rate) || rate != kSampleRate)) {
                pr.set_value("Need a 16 kHz mono WAV file for the microphone.");
                listening_ = false;
                return;
            }
            pr.set_value("");
            x.resize(std::max(x.size(), me.size()) + kSampleRate, 0.0f);
            if (!me.empty()) me.resize(x.size(), 0.0f);
            Segmenter seg("them", make_best_vad(vad_model, note), seg_cb);
            EchoGuard guard;
            Segmenter me_seg("me", make_best_vad(vad_model, note), [this, &guard, &o](Segment&& s) {
                const double end_time = static_cast<double>(s.start_sample + static_cast<std::int64_t>(s.samples.size())) / kSampleRate;
                if (o.echo_guard && guard.check(s.samples.data(), s.samples.size(), end_time).echo) {
                    ++echoes_dropped_;
                    return;
                }
                on_segment(std::move(s));
            });
            constexpr std::size_t kBlock = 480;
            do {  // wav_loop: the same recording again and again until stopped (soak test)
                const auto t0 = Clock::now();
                for (std::size_t i = 0; i < x.size() && !stop_; i += kBlock) {
                    const std::size_t n = std::min(kBlock, x.size() - i);
                    if (!me.empty()) {
                        guard.add_reference(x.data() + i, n, static_cast<double>(i + n) / kSampleRate);
                        me_seg.feed(me.data() + i, n);
                    }
                    seg.feed(x.data() + i, n);
                    if (o.wav_realtime)
                        std::this_thread::sleep_until(t0 + std::chrono::microseconds(static_cast<long long>((i + kBlock) * 1e6 / kSampleRate)));
                    maybe_extract();
                }
                ++wav_passes_;
            } while (o.wav_loop && !stop_ && me.empty());
            seg.flush();
            if (!me.empty()) me_seg.flush();
        } else {
            // Phase 9: each source reconnects by itself (LiveSource), and "me" segments that are
            // only the speakers coming back through the mic are dropped (EchoGuard).
            auto now_s = [] { return std::chrono::duration<double>(Clock::now().time_since_epoch()).count(); };
            auto pick_mic = [o]() -> SourceTarget {
                SourceTarget t;
                const auto devs = list_capture_devices();
                if (!o.mic_id.empty())  // your choice in Settings wins while it is plugged in
                    for (const auto& d : devs)
                        if (d.id == o.mic_id) t.device_id = d.id;
                if (t.device_id.empty())
                    for (const auto& d : devs) {  // else the default real mic (virtual mics skipped)
                        std::wstring n = d.name;
                        for (auto& ch : n) ch = static_cast<wchar_t>(towlower(ch));
                        const bool virt = n.find(L"broadcast") != std::wstring::npos || n.find(L"virtual") != std::wstring::npos;
                        const bool want = o.mic_name.empty() ? !virt : d.name.find(o.mic_name) != std::wstring::npos;
                        if (want && (t.device_id.empty() || d.is_default)) t.device_id = d.id;
                    }
                if (t.device_id.empty()) t.device_id = default_capture_id();
                if (t.device_id.empty()) t.missing = "no microphone is connected";
                return t;
            };
            auto pick_them = [o]() -> SourceTarget {
                SourceTarget t;
                if (!o.app_exe.empty()) {
                    if ((t.app_pid = find_root_process(o.app_exe)) == 0) t.missing = to_utf8(o.app_exe) + " is not running";
                    return t;
                }
                if (!o.speaker_id.empty())
                    for (const auto& d : list_render_devices())
                        if (d.id == o.speaker_id) t.device_id = d.id;
                if (t.device_id.empty()) t.device_id = default_render_id();
                if (t.device_id.empty()) t.missing = "no speakers or headphones are connected";
                return t;
            };
            struct Src {
                std::unique_ptr<LiveSource> live;
                std::unique_ptr<Segmenter> seg;
                bool is_them = false;
                std::int64_t fed = 0;   // samples given to the segmenter
                double fed_until = 0;   // wall time of the last one
            };
            EchoGuard guard;
            const bool use_guard = o.mic && o.them && o.echo_guard;
            std::vector<std::unique_ptr<Src>> srcs;
            auto add = [&](const char* label, SourceKind kind, LiveSource::Resolver resolve) {
                auto s = std::make_unique<Src>();
                Src* sp = s.get();
                const bool is_me = label == std::string("me");
                s->is_them = !is_me;
                s->live = std::make_unique<LiveSource>(label, kind, std::move(resolve));
                s->seg = std::make_unique<Segmenter>(label, make_best_vad(vad_model, note), [this, sp, is_me, use_guard, &guard](Segment&& seg) {
                    if (is_me && use_guard) {
                        const std::int64_t end = seg.start_sample + static_cast<std::int64_t>(seg.samples.size());
                        const double end_time = sp->fed_until - static_cast<double>(sp->fed - end) / kSampleRate;
                        const EchoVerdict v = guard.check(seg.samples.data(), seg.samples.size(), end_time);
                        if (v.echo) {
                            ++echoes_dropped_;
                            if (cb_.log) {
                                char b[160];
                                std::snprintf(b, sizeof(b), "echo guard: dropped a %.1f s mic segment (corr %.2f, %d ms after the speakers)",
                                              seg.duration_seconds(), v.correlation, v.lag_ms);
                                cb_.log(b);
                            }
                            return;
                        }
                    }
                    on_segment(std::move(seg));
                });
                std::string e;
                if (!s->live->start(now_s(), e)) {
                    err = std::string("Couldn't start ") + (is_me ? "the microphone" : "computer audio") + ": " + e;
                    return false;
                }
                srcs.push_back(std::move(s));
                return true;
            };
            bool ok = true;
            if (o.mic) ok = add("me", SourceKind::Microphone, pick_mic);
            if (ok && o.them) ok = add("them", o.app_exe.empty() ? SourceKind::SystemLoopback : SourceKind::AppLoopback, pick_them);
            if (!ok) {
                for (auto& s : srcs) s->live->stop();
                listening_ = false;
                pr.set_value(err);
                return;
            }
            pr.set_value("");
            // "Them" first in each round: a "me" segment closing in the same round is compared
            // with everything the speakers played up to now.
            std::stable_partition(srcs.begin(), srcs.end(), [](const auto& s) { return s->is_them; });
            std::vector<float> buf;
            std::vector<std::string> notes;
            while (!stop_) {
                std::this_thread::sleep_for(std::chrono::milliseconds(30));
                const double now = now_s();
                for (auto& s : srcs) {
                    buf.clear();
                    s->live->poll(now, buf, notes);
                    if (buf.empty()) continue;
                    if (use_guard && s->is_them) guard.add_reference(buf.data(), buf.size(), now);
                    s->fed += static_cast<std::int64_t>(buf.size());
                    s->fed_until = now;
                    s->seg->feed(buf.data(), buf.size());
                }
                for (const auto& n : notes) {
                    if (cb_.log) cb_.log(n);
                    if (cb_.notice) cb_.notice(n);
                }
                notes.clear();
                maybe_extract();
            }
            for (auto& s : srcs) {
                s->live->stop();
                s->seg->flush();
            }
        }
        listening_ = false;
        queue_extraction();  // the last part of the conversation
        if (cb_.stopped) cb_.stopped(reason);
    });
    error = fut.get();
    if (!error.empty()) {
        capture_.join();
        return false;
    }
    return true;
}

void Listener::stop() {
    stop_ = true;
    if (capture_.joinable() && capture_.get_id() != std::this_thread::get_id()) capture_.join();
}

void Listener::wait_idle() {
    if (capture_.joinable()) capture_.join();
    if (engine_) engine_->scheduler().drain();
}

void Listener::app_speaking(bool on) {
    const std::int64_t now = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count();
    if (on) {
        quiet_from_ = now;
        quiet_until_ = INT64_MAX;
    } else {
        quiet_until_ = now + 600'000'000;   // the tail of the voice still in the buffers
    }
}

void Listener::on_segment(Segment&& s) {
    const auto speech_end = Clock::now() - std::chrono::milliseconds(300);
    if (s.source == "them") {
        const std::int64_t end_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(speech_end.time_since_epoch()).count();
        const std::int64_t start_ns = end_ns - static_cast<std::int64_t>(s.duration_seconds() * 1e9);
        if (quiet_from_ != 0 && start_ns < quiet_until_ && end_ns > quiet_from_) return;   // our own reminder
    }
    if (denoiser_) denoiser_->process(s.samples);
    auto seg = std::make_shared<Segment>(std::move(s));
    const std::string session = this->session();
    auto& sched = engine_->scheduler();
    sched.submit_speech([this, seg, speech_end, session, &sched] {
        const engine::AsrResult r = engine_->whisper().transcribe(seg->samples.data(), seg->samples.size());
        if (r.text.empty()) return;
        if (is_noise(r.text)) return;  // you marked these words as noise
        laya::Line line;
        line.source = seg->source;
        line.session = session;
        line.start_s = seg->start_seconds();
        line.raw = r.text;
        const std::int64_t id = store_.add_line(line);
        // Who said it: a named voice, or "Speaker N" for a voice not named yet in this run.
        std::int64_t person = 0;
        std::string speaker;
        if (seg->source == "them" && voices_on_ && voice_ && voice_->ok()) {
            const auto e = voice_->embed(seg->samples.data(), seg->samples.size());
            if (!e.empty()) {
                const auto people = store_.people();
                std::vector<voice::Known> known;
                for (const auto& p : people)
                    if (!p.voice.empty()) known.push_back({p.id, p.voice});
                const voice::Match m = voice::best_match(known, e);
                std::string tag;
                if (m.id) {
                    person = m.id;
                    for (const auto& p : people)
                        if (p.id == m.id) speaker = p.name;
                } else {
                    if (clusters_session_ != session) {
                        clusters_.clear();
                        clusters_session_ = session;
                    }
                    tag = "Speaker " + std::to_string(clusters_.assign(e));
                    speaker = tag;
                }
                store_.set_line_voice(id, e, tag, person);
            }
        }
        {
            std::lock_guard lk(lines_mu_);
            lines_.push_back({id, seg->source, r.text});
        }
        {  // for "play" in the Live list: memory only, the last 30 minutes
            constexpr std::size_t kKeep = static_cast<std::size_t>(audio::kSampleRate) * 60 * 30;
            std::vector<std::int16_t> pcm(seg->samples.size());
            for (std::size_t i = 0; i < pcm.size(); ++i)
                pcm[i] = static_cast<std::int16_t>(std::clamp(seg->samples[i], -1.0f, 1.0f) * 32767.0f);
            std::lock_guard lk(audio_mu_);
            audio_samples_ += pcm.size();
            audio_.emplace_back(id, std::move(pcm));
            while (audio_samples_ > kKeep && audio_.size() > 1) {
                audio_samples_ -= audio_.front().second.size();
                audio_.pop_front();
            }
        }
        if (cb_.heard) cb_.heard({id, seg->source, seg->start_seconds(), r.text,
                                  std::chrono::duration<double>(Clock::now() - speech_end).count(), person, speaker});
        if (!engine_->llm()) return;
        const std::string raw = r.text;
        sched.submit_text([this, raw, id, &sched] {
            memory_->refresh();
            laya::Laya cleaner(*engine_->llm(), *memory_);
            const laya::CleanResult lr = cleaner.clean(raw, [&] { sched.run_urgent(); });
            if (!lr.ok) return;
            store_.set_clean(id, lr.clean, lr.was_correct, laya_version_);
            {
                std::lock_guard lk(lines_mu_);
                for (auto it = lines_.rbegin(); it != lines_.rend(); ++it)
                    if (it->id == id) {
                        it->text = lr.clean;
                        break;
                    }
            }
            if (cb_.cleaned) cb_.cleaned({id, lr.clean, lr.was_correct, lr.rules_used, lr.examples_used, lr.ms});
            if (memory_->whisper_words() != whisper_words_) {
                whisper_words_ = memory_->whisper_words();
                engine_->whisper().set_prompt(engine::slang_prompt(whisper_words_, paths().slang_file));
            }
        });
    });
}

void Listener::send_to_laya(std::int64_t line_id, const std::string& fixed, std::function<void(const laya::Lesson&)> done,
                            const std::string& note) {
    if (!engine_) return;
    engine_->scheduler().submit_text([this, line_id, fixed, done, note] {
        memory_->refresh();
        const laya::Lesson l = memory_->learn(line_id, fixed, note);
        if (memory_->whisper_words() != whisper_words_) {
            whisper_words_ = memory_->whisper_words();
            engine_->whisper().set_prompt(engine::slang_prompt(whisper_words_, paths().slang_file));
        }
        if (done) done(l);
    });
}

bool Listener::is_noise(const std::string& text) {
    const std::string words = laya::join(laya::norm_words(text));
    std::lock_guard lk(noise_mu_);
    const std::int64_t rev = store_.revision();
    if (rev != noise_rev_) {
        noise_.clear();
        for (const auto& n : store_.noise()) noise_.push_back(n.phrase);
        noise_rev_ = rev;
    }
    if (std::find(noise_.begin(), noise_.end(), words) == noise_.end()) return false;
    store_.add_noise_hit(words);
    ++noise_dropped_;
    return true;
}

bool Listener::line_audio(std::int64_t line_id, std::vector<std::int16_t>& out) {
    std::lock_guard lk(audio_mu_);
    for (auto it = audio_.rbegin(); it != audio_.rend(); ++it)
        if (it->first == line_id) {
            out = it->second;
            return true;
        }
    return false;
}

std::string Listener::mark_noise(std::int64_t line_id, const std::string& note) {
    const auto l = store_.line(line_id);
    if (!l || !store_.set_noise(line_id, note)) return "";
    const std::string words = laya::join(laya::norm_words(l->raw));
    std::lock_guard lk(lines_mu_);  // not part of this conversation's tasks either
    std::erase_if(lines_, [&](const tasks::SpokenLine& s) { return laya::join(laya::norm_words(s.text)) == words; });
    lines_at_last_check_ = std::min(lines_at_last_check_, lines_.size());
    return words;
}

void Listener::extract_tasks_now() { queue_extraction(); }

void Listener::set_session(const std::string& s) {
    std::vector<tasks::SpokenLine> old;
    std::string old_session;
    std::size_t checked = 0;
    {
        std::lock_guard lk(lines_mu_);
        old.swap(lines_);
        checked = lines_at_last_check_;
        lines_at_last_check_ = 0;
        old_session = session_;
        session_ = s;
    }
    if (!engine_ || !engine_->llm() || old.size() <= checked) return;
    auto& sched = engine_->scheduler();
    sched.submit_text([this, old = std::move(old), old_session, &sched] {
        const tasks::LocalTime now = tasks::now_local_time();
        tasks::Extractor ex(*engine_->llm());
        const tasks::ExtractResult r = ex.extract(old, now, [&] { sched.run_urgent(); });
        const int added = r.ok ? tasks::add_suggestions(planner_, r.tasks, old, old_session, now) : 0;
        if (cb_.tasks_found) cb_.tasks_found(added, r.ok ? "" : r.error);
    });
}

bool Listener::run_llm(std::function<void(engine::Llm&, const std::function<void()>&)> job) {
    if (!engine_ || !engine_->llm()) return false;
    auto& sched = engine_->scheduler();
    sched.submit_text([this, job = std::move(job), &sched] { job(*engine_->llm(), [&] { sched.run_urgent(); }); });
    return true;
}

void Listener::queue_extraction() {
    if (!engine_ || !engine_->llm()) return;
    {
        std::lock_guard lk(lines_mu_);
        if (lines_.size() == lines_at_last_check_) return;  // nothing new was said
    }
    if (extraction_queued_.exchange(true)) return;
    auto& sched = engine_->scheduler();
    sched.submit_text([this, &sched] {
        extraction_queued_ = false;
        std::vector<tasks::SpokenLine> lines;
        std::string session;
        {
            std::lock_guard lk(lines_mu_);
            lines = lines_;
            lines_at_last_check_ = lines_.size();
            session = session_;
        }
        const tasks::LocalTime now = tasks::now_local_time();
        tasks::Extractor ex(*engine_->llm());
        const tasks::ExtractResult r = ex.extract(lines, now, [&] { sched.run_urgent(); });
        const int added = r.ok ? tasks::add_suggestions(planner_, r.tasks, lines, session, now) : 0;
        if (cb_.tasks_found) cb_.tasks_found(added, r.ok ? "" : r.error);
    });
}

}  // namespace th::pipeline
