// th_listen: Phase 2 test tool. Live transcript from the mic ("me") and computer audio ("them"),
// with every model preloaded on the GPU, the GPU scheduler, the VRAM budget and the watchdog.
//
//   th_listen                         mic + all computer audio until Ctrl+C
//   th_listen --app brave.exe         mic + only Brave
//   th_listen --wav clip.wav          play a 16 kHz WAV through the same pipeline at real-time speed
//   th_listen --no-laya               transcript only (Laya cleanup is on whenever Qwen is loaded)
//   th_listen --profile safe          force the Safe profile (Qwen3-1.7B); max / auto / asr
//   th_listen --no-save               don't store the sentences (default: saved for Laya)
//
// Each line shows the delay from the end of speech to the text appearing, and the Whisper time.
// Every sentence is stored (raw + Laya's clean version) with a number; fix one from another
// terminal with  th_laya fix <number> "what I really said"  and Laya uses it from the next line.

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "audio/deep_filter.h"
#include "audio/model_paths.h"
#include "audio/process_util.h"
#include "audio/segmenter.h"
#include "audio/silero_vad.h"
#include "audio/wasapi_capture.h"
#include "audio/wav_writer.h"
#include "engine/engine.h"
#include "laya/app_setup.h"
#include "laya/laya.h"
#include "laya/memory.h"
#include "laya/store.h"

namespace fs = std::filesystem;
using namespace th::audio;
using namespace th::engine;
using Clock = std::chrono::steady_clock;

namespace {

std::atomic<bool> g_stop{false};
BOOL WINAPI on_ctrl(DWORD) {
    g_stop = true;
    return TRUE;
}

std::mutex g_print;
template <class... A>
void say(const char* f, A... a) {
    std::lock_guard lock(g_print);
    std::printf(f, a...);
    std::fflush(stdout);
}

struct Stats {
    std::mutex m;
    std::vector<double> delay_s, asr_ms, laya_ms;
    double peak_mb = 0;
};

double median(std::vector<double> v) {
    if (v.empty()) return 0;
    std::sort(v.begin(), v.end());
    return v[v.size() / 2];
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    std::wstring mic_name, app_exe, wav, batch_dir, batch_out;
    bool use_mic = true, use_them = true, laya = true, trimmed = true, save = true;
    double seconds = 0;
    std::uint32_t app_pid = 0;
    Profile profile = Profile::Auto;
    for (int i = 1; i < argc; ++i) {
        const std::wstring a = argv[i];
        auto next = [&]() -> std::wstring { return i + 1 < argc ? argv[++i] : L""; };
        if (a == L"--mic") mic_name = next();
        else if (a == L"--no-mic") use_mic = false;
        else if (a == L"--app") app_exe = next();
        else if (a == L"--pid") app_pid = static_cast<std::uint32_t>(_wtoi(next().c_str()));
        else if (a == L"--no-them") use_them = false;
        else if (a == L"--wav") wav = next();
        else if (a == L"--laya") laya = true;
        else if (a == L"--no-laya") laya = false;
        else if (a == L"--no-save") save = false;
        else if (a == L"--encoder") trimmed = next() != L"full";
        else if (a == L"--batch") batch_dir = next();
        else if (a == L"--batch-out") batch_out = next();
        else if (a == L"--seconds") seconds = _wtof(next().c_str());
        else if (a == L"--profile") {
            const std::wstring p = next();
            profile = p == L"max" ? Profile::Max : p == L"safe" ? Profile::Safe : p == L"asr" ? Profile::AsrOnly : Profile::Auto;
        } else {
            std::printf("th_listen [--mic NAME | --no-mic] [--app EXE | --pid N | --no-them] [--wav FILE] [--no-laya] [--no-save]\n"
                        "          [--profile auto|max|safe|asr] [--seconds N] [--encoder trim|full]\n"
                        "          [--batch DIR --batch-out FILE.jsonl]   transcribe every WAV in DIR whole\n");
            return 2;
        }
    }

    // 1. Preload everything (this is what happens when the app opens, before Start).
    const th::laya::AppPaths paths = th::laya::app_paths();
    const fs::path audio_models = paths.audio_models;
    auto log = [](const std::string& s) { say("%s\n", s.c_str()); };
    std::map<std::string, std::string> versions;
    EngineConfig cfg = th::laya::make_engine_config(paths, log, &versions);
    cfg.profile = profile;
    Engine engine;
    std::string err;
    if (!engine.start(cfg, log, err)) {
        std::fprintf(stderr, "Engine failed: %s\n", err.c_str());
        return 1;
    }
    engine.whisper().set_trimmed_encoder(trimmed);
    say("Whisper encoder: %s\n", trimmed ? "trimmed to the segment length" : "full 30 s window");

    // Laya's memory: every sentence is stored; your fixes (th_laya fix) apply from the next line.
    th::laya::Store db;
    if (!db.open(save ? paths.db : fs::path(":memory:"), err)) {
        std::fprintf(stderr, "%s\n", err.c_str());
        return 1;
    }
    th::laya::Memory memory(db);
    memory.refresh();
    std::vector<std::string> whisper_words = memory.whisper_words();
    engine.whisper().set_prompt(slang_prompt(whisper_words, paths.slang_file));  // GPU thread is idle now
    const std::string session = th::laya::now_local();
    const std::string laya_version = versions.count("laya") ? versions["laya"] : "none";
    say("Laya memory: %zu fixes, %zu rules, %zu of your words given to Whisper. Saving to %s\n", memory.examples(),
        memory.rule_count(), whisper_words.size(), save ? paths.db.string().c_str() : "(not saved)");

    if (!batch_dir.empty()) {  // accuracy/speed measurement on recorded clips, no denoise or VAD
        std::vector<fs::path> files;
        for (const auto& e : fs::directory_iterator(batch_dir))
            if (e.path().extension() == ".wav") files.push_back(e.path());
        std::sort(files.begin(), files.end());
        std::FILE* out = nullptr;
        if (!batch_out.empty() && _wfopen_s(&out, batch_out.c_str(), L"w") != 0) out = nullptr;
        std::vector<double> ms;
        for (const auto& f : files) {
            std::vector<float> x;
            int rate = 0;
            if (!read_wav_mono(f, x, rate) || rate != kSampleRate) continue;
            const AsrResult r = engine.whisper().transcribe(x.data(), x.size());
            ms.push_back(r.ms);
            std::string esc;
            for (char c : r.text) {
                if (c == '"' || c == '\\') esc += '\\';
                esc += c;
            }
            say("%s  %5.0f ms  %s\n", f.filename().string().c_str(), r.ms, r.text.c_str());
            if (out) std::fprintf(out, "{\"file\":\"%s\",\"ms\":%.1f,\"text\":\"%s\"}\n", f.filename().string().c_str(), r.ms, esc.c_str());
        }
        if (out) std::fclose(out);
        say("\n%zu files, median %.0f ms per file\n", ms.size(), median(ms));
        return 0;
    }

    if (laya && !engine.llm()) {
        say("(--laya ignored: no language model loaded in this profile)\n");
        laya = false;
    }
    std::string note;
    auto df = DeepFilter::load(audio_models / "audio" / "dfn3", Device::Cpu, err, note);
    std::unique_ptr<Denoiser16k> denoiser = df ? std::make_unique<Denoiser16k>(std::move(df)) : nullptr;
    say("Noise removal: %s\n\n", denoiser ? "DeepFilterNet3 (CPU)" : "off");

    Stats stats;
    stats.peak_mb = engine.status().total_mb;
    engine.start_watchdog([&](const std::string& s, bool over) {
        {
            std::lock_guard lock(stats.m);
            stats.peak_mb = std::max(stats.peak_mb, engine.vram().process_mb());
        }
        say("  [%s%s]\n", s.c_str(), over ? "  OVER CAP" : "");
    });

    // 2. Speech segments -> denoise (CPU) -> Whisper (GPU, high priority) -> optional Laya (low).
    SegmenterConfig seg_cfg;
    const double hangover_s = seg_cfg.end_frames * static_cast<double>(kVadFrame) / kSampleRate;
    GpuScheduler& sched = engine.scheduler();
    auto on_segment = [&](Segment&& s) {
        // The segmenter closes a segment `hangover_s` after the last speech.
        const auto speech_end = Clock::now() - std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(hangover_s));
        if (denoiser) denoiser->process(s.samples);
        auto seg = std::make_shared<Segment>(std::move(s));
        sched.submit_speech([&, seg, speech_end] {
            const AsrResult r = engine.whisper().transcribe(seg->samples.data(), seg->samples.size());
            const double delay = std::chrono::duration<double>(Clock::now() - speech_end).count();
            {
                std::lock_guard lock(stats.m);
                stats.peak_mb = std::max(stats.peak_mb, engine.vram().process_mb());
                if (!r.text.empty()) {
                    stats.delay_s.push_back(delay);
                    stats.asr_ms.push_back(r.ms);
                }
            }
            if (r.text.empty()) return;
            th::laya::Line line;
            line.source = seg->source;
            line.session = session;
            line.start_s = seg->start_seconds();
            line.raw = r.text;  // what was actually heard is never thrown away
            const std::int64_t id = db.add_line(line);
            say("%-4s %6.1fs  #%lld  %s\n      (delay %.2f s, whisper %.0f ms)\n", seg->source.c_str(), seg->start_seconds(),
                static_cast<long long>(id), r.text.c_str(), delay, r.ms);
            if (!laya) return;
            const std::string raw = r.text;
            sched.submit_text([&, raw, id] {
                th::laya::Laya cleaner(*engine.llm(), memory);
                const th::laya::CleanResult lr = cleaner.clean(raw, [&] { sched.run_urgent(); });
                if (!lr.ok) {
                    say("      Laya failed: %s\n", lr.error.c_str());
                    return;
                }
                db.set_clean(id, lr.clean, lr.was_correct, laya_version);
                {
                    std::lock_guard lock(stats.m);
                    stats.laya_ms.push_back(lr.ms);
                }
                std::string used;
                if (lr.rules_used || lr.examples_used)
                    used = "  [memory: " + std::to_string(lr.rules_used) + " rules, " + std::to_string(lr.examples_used) +
                           " past fixes" + (lr.enforced.empty() ? "" : ", " + std::to_string(lr.enforced.size()) + " applied in code") + "]";
                say("      Laya %s #%lld %s   (%.0f ms, %.0f tok/s)%s\n", lr.was_correct ? "OK " : "FIX", static_cast<long long>(id),
                    lr.clean.c_str(), lr.ms, lr.tok_per_s, used.c_str());
                // New words from your fixes go to Whisper too (we are on the GPU thread here).
                if (memory.whisper_words() != whisper_words) {
                    whisper_words = memory.whisper_words();
                    engine.whisper().set_prompt(slang_prompt(whisper_words, paths.slang_file));
                }
            });
        });
    };

    SetConsoleCtrlHandler(on_ctrl, TRUE);
    const auto t_start = Clock::now();
    if (!wav.empty()) {
        // Real-time playback of a file through the same path (for repeatable delay measurements).
        std::vector<float> x;
        int rate = 0;
        if (!read_wav_mono(wav, x, rate) || rate != kSampleRate) {
            std::fprintf(stderr, "Need a 16 kHz mono WAV.\n");
            return 1;
        }
        x.resize(x.size() + kSampleRate, 0.0f);  // 1 s of silence so the last sentence closes
        Segmenter seg("file", make_best_vad(audio_models / "audio" / "silero_vad.onnx", note), on_segment, seg_cfg);
        say("Playing %s (%.1f s) at real-time speed...\n\n", fs::path(wav).filename().string().c_str(), x.size() / 16000.0);
        constexpr std::size_t kBlock = 480;  // 30 ms, like the capture loop
        for (std::size_t i = 0; i < x.size() && !g_stop; i += kBlock) {
            seg.feed(x.data() + i, std::min(kBlock, x.size() - i));
            std::this_thread::sleep_until(t_start + std::chrono::microseconds(static_cast<long long>((i + kBlock) * 1e6 / kSampleRate)));
        }
        seg.flush();
    } else {
        struct Src {
            std::unique_ptr<WasapiCapture> cap;
            std::unique_ptr<Segmenter> seg;
        };
        std::vector<Src> srcs;
        auto add = [&](const char* label, CaptureConfig c) {
            Src s;
            s.cap = std::make_unique<WasapiCapture>(c);
            s.seg = std::make_unique<Segmenter>(label, make_best_vad(audio_models / "audio" / "silero_vad.onnx", note),
                                                on_segment, seg_cfg);
            if (!s.cap->start(err)) {
                std::fprintf(stderr, "Couldn't start %s: %s\n", label, err.c_str());
                return false;
            }
            say("%-4s <- %s\n", label, to_utf8(s.cap->device_name()).c_str());
            srcs.push_back(std::move(s));
            return true;
        };
        if (use_mic) {
            CaptureConfig c;
            c.kind = SourceKind::Microphone;
            for (const auto& d : list_capture_devices()) {  // same rule as th_record: skip virtual mics
                std::wstring n = d.name;
                for (auto& ch : n) ch = static_cast<wchar_t>(towlower(ch));
                const bool virt = n.find(L"broadcast") != std::wstring::npos || n.find(L"virtual") != std::wstring::npos;
                const bool want = mic_name.empty() ? !virt : d.name.find(mic_name) != std::wstring::npos;
                if (want && (c.device_id.empty() || d.is_default)) c.device_id = d.id;
            }
            if (!add("me", c)) return 1;
        }
        if (use_them) {
            CaptureConfig c;
            c.kind = app_exe.empty() && app_pid == 0 ? SourceKind::SystemLoopback : SourceKind::AppLoopback;
            c.app_pid = app_pid;
            if (!app_exe.empty() && (c.app_pid = find_root_process(app_exe)) == 0) {
                std::fprintf(stderr, "'%s' is not running.\n", to_utf8(app_exe).c_str());
                return 1;
            }
            if (!add("them", c)) return 1;
        }
        say("\nListening. Ctrl+C to stop.\n\n");
        std::vector<float> block(kSampleRate);
        while (!g_stop) {
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
            for (auto& s : srcs) {
                std::size_t n;
                while ((n = s.cap->output().pop(block.data(), block.size())) > 0) s.seg->feed(block.data(), n);
                if (s.cap->failed()) g_stop = true;
            }
            if (seconds > 0 && std::chrono::duration<double>(Clock::now() - t_start).count() >= seconds) g_stop = true;
        }
        for (auto& s : srcs) {
            s.cap->stop();
            s.seg->flush();
        }
    }

    sched.drain();
    std::lock_guard lock(stats.m);
    say("\n--- summary ---\n");
    say("lines: %zu   delay end-of-speech -> text: median %.2f s, worst %.2f s   (goal < 1.5 s)\n", stats.delay_s.size(),
        median(stats.delay_s), stats.delay_s.empty() ? 0.0 : *std::max_element(stats.delay_s.begin(), stats.delay_s.end()));
    say("whisper per segment: median %.0f ms\n", median(stats.asr_ms));
    if (!stats.laya_ms.empty()) say("Laya per line: median %.0f ms\n", median(stats.laya_ms));
    say("GPU use by this program: peak %.0f MB (cap %.0f MB), profile %s\n", stats.peak_mb, cfg.vram_cap_mb,
        engine.status().profile.c_str());
    return 0;
}
