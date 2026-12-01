// th_audio_check: Phase 9 checks of the live audio sources. Nothing is recorded or saved: only
// sample counts and device names are looked at.
//
//   th_audio_check reconnect          mic + computer audio for 12 s; at 4 s both act as if they were
//                                     unplugged. PASS if both come back by themselves within 4 s and
//                                     each timeline stays complete (silence fills the gap).
//   th_audio_check watch [SECONDS]    prints what happens while you plug and unplug a headset or
//                                     switch the Windows default device (default 60 s)
//   th_audio_check speakers [SECONDS] [WAV]
//                                     plays a recorded meeting out loud on the default output while
//                                     the mic listens, and runs every mic segment through the echo
//                                     guard. Use speakers, not headphones. PASS if the mic picked the
//                                     meeting up and the guard caught at least 80% of it. Talk now
//                                     and then: your own segments should show as "kept"

#include <windows.h>
#include <mmsystem.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "audio/echo_guard.h"
#include "audio/live_source.h"
#include "audio/model_paths.h"
#include "audio/segmenter.h"
#include "audio/silero_vad.h"
#include "audio/vad.h"
#include "audio/wasapi_capture.h"

using namespace th::audio;
using Clock = std::chrono::steady_clock;

namespace {

double now_s() { return std::chrono::duration<double>(Clock::now().time_since_epoch()).count(); }

SourceTarget mic() {
    SourceTarget t;
    t.device_id = default_capture_id();
    if (t.device_id.empty()) t.missing = "no microphone is connected";
    return t;
}

SourceTarget speakers() {
    SourceTarget t;
    t.device_id = default_render_id();
    if (t.device_id.empty()) t.missing = "no speakers or headphones are connected";
    return t;
}

struct Run {
    std::unique_ptr<LiveSource> src;
    std::int64_t samples = 0;
    double back_at = -1;
};

int speakers_test(double seconds, const std::wstring& wav) {
    if (GetFileAttributesW(wav.c_str()) == INVALID_FILE_ATTRIBUTES) {
        std::printf("FAIL: %s not found\n", to_utf8(wav).c_str());
        return 1;
    }
    LiveSource me("me", SourceKind::Microphone, mic), them("them", SourceKind::SystemLoopback, speakers);
    EchoGuard guard;
    struct Row { double at, len; EchoVerdict v; };
    std::vector<Row> rows;
    std::int64_t fed = 0;
    double fed_until = 0, t0 = 0;
    std::string note;
    const auto vad_model = find_model_dir() / "audio" / "silero_vad.onnx";
    Segmenter seg("me", make_best_vad(vad_model, note), [&](Segment&& s) {
        const std::int64_t end = s.start_sample + static_cast<std::int64_t>(s.samples.size());
        const double end_time = fed_until - static_cast<double>(fed - end) / kSampleRate;
        const EchoVerdict v = guard.check(s.samples.data(), s.samples.size(), end_time);
        rows.push_back({end_time - s.duration_seconds() - t0, s.duration_seconds(), v});
        std::printf("  mic %5.1f s  %4.1f s long  %-6s corr %.2f, %4d ms after the speakers\n", rows.back().at, s.duration_seconds(),
                    v.echo ? "echo" : "kept", v.correlation, v.lag_ms);
    });
    t0 = now_s();
    std::string err;
    if (!me.start(t0, err) || !them.start(t0, err)) {
        std::printf("FAIL: couldn't start: %s\n", err.c_str());
        return 1;
    }
    std::printf("Microphone: %s\nPlaying on: %s  (use speakers, not headphones; volume at a normal level)\n",
                to_utf8(me.device_name()).c_str(), to_utf8(them.device_name()).c_str());
    PlaySoundW(wav.c_str(), nullptr, SND_FILENAME | SND_ASYNC | SND_LOOP | SND_NODEFAULT);
    std::vector<float> buf;
    std::vector<std::string> notes;
    double ref_energy = 0;
    std::int64_t ref_n = 0;
    while (now_s() - t0 < seconds) {
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        const double now = now_s();
        buf.clear();
        them.poll(now, buf, notes);  // speakers first, like the listener
        for (float x : buf) ref_energy += static_cast<double>(x) * x;
        ref_n += static_cast<std::int64_t>(buf.size());
        if (!buf.empty()) guard.add_reference(buf.data(), buf.size(), now);
        buf.clear();
        me.poll(now, buf, notes);
        fed += static_cast<std::int64_t>(buf.size());
        fed_until = now;
        if (!buf.empty()) seg.feed(buf.data(), buf.size());
        for (const auto& n : notes) std::printf("  %s\n", n.c_str());
        notes.clear();
    }
    PlaySoundW(nullptr, nullptr, 0);
    seg.flush();
    me.stop();
    them.stop();

    const double ref_rms = ref_n ? std::sqrt(ref_energy / ref_n) : 0;
    int echo = 0;
    double echo_s = 0, total_s = 0;
    for (const auto& r : rows) {
        total_s += r.len;
        if (r.v.echo) ++echo, echo_s += r.len;
    }
    std::printf("Computer audio level %.4f; mic segments %zu (%.1f s), caught as echo %d (%.1f s)\n", ref_rms,
                rows.size(), total_s, echo, echo_s);
    if (ref_rms < 0.003) {
        std::printf("FAIL: nothing was heard on computer audio (is the volume muted?)\n");
        return 1;
    }
    if (rows.size() < 3) {
        std::printf("FAIL: the mic did not pick the meeting up (%zu segments). On headphones there is no echo to "
                    "catch: switch the output to speakers and turn the volume up a little\n", rows.size());
        return 1;
    }
    // Your own talking shows as "kept" too, so judge by time: most of what the mic heard was the meeting.
    const double share = echo_s / total_s;
    std::printf("%s: %.0f%% of what the mic heard was caught as echo (need 80%%; your own words count as kept)\n",
                share >= 0.8 ? "PASS" : "FAIL", share * 100);
    return share >= 0.8 ? 0 : 1;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    const std::wstring cmd = argc > 1 ? argv[1] : L"";
    const bool watch = cmd == L"watch";
    if (cmd == L"speakers") {
        const double secs = argc > 2 ? _wtof(argv[2]) : 45.0;
        const std::wstring wav = argc > 3 ? std::wstring(argv[3]) : (install_root() / "tests" / "data" / "meeting.wav").wstring();
        return speakers_test(secs > 5 ? secs : 45.0, wav);
    }
    if (!watch && cmd != L"reconnect") {
        std::fprintf(stderr, "usage: th_audio_check reconnect | watch [SECONDS] | speakers [SECONDS] [WAV]\n");
        return 2;
    }
    const double seconds = watch ? (argc > 2 ? _wtof(argv[2]) : 60.0) : 12.0;
    const double fail_at = 4.0;

    Run runs[2];
    runs[0].src = std::make_unique<LiveSource>("me", SourceKind::Microphone, mic);
    runs[1].src = std::make_unique<LiveSource>("them", SourceKind::SystemLoopback, speakers);
    const double t0 = now_s();
    for (auto& r : runs) {
        std::string err;
        if (!r.src->start(t0, err)) {
            std::printf("FAIL: couldn't start: %s\n", err.c_str());
            return 1;
        }
    }
    std::printf("Microphone:     %s\nComputer audio: %s\n", to_utf8(runs[0].src->device_name()).c_str(),
                to_utf8(runs[1].src->device_name()).c_str());

    bool failed_sent = false;
    std::vector<float> buf;
    std::vector<std::string> notes;
    while (now_s() - t0 < seconds) {
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        const double now = now_s();
        if (!watch && !failed_sent && now - t0 >= fail_at) {
            failed_sent = true;
            std::printf("[%5.1f s] simulating: both devices unplugged\n", now - t0);
            for (auto& r : runs)
                if (r.src->capture()) r.src->capture()->simulate_failure();
        }
        for (auto& r : runs) {
            buf.clear();
            const int before = r.src->reconnects();
            r.src->poll(now, buf, notes);
            r.samples += static_cast<std::int64_t>(buf.size());
            if (r.src->reconnects() > before && r.back_at < 0) r.back_at = now - t0;
        }
        for (const auto& n : notes) std::printf("[%5.1f s] %s\n", now - t0, n.c_str());
        notes.clear();
    }
    const double elapsed = now_s() - t0;
    for (auto& r : runs) r.src->stop();
    if (watch) return 0;

    int bad = 0;
    const char* names[2] = {"microphone", "computer audio"};
    for (int i = 0; i < 2; ++i) {
        const double have = runs[i].samples / static_cast<double>(kSampleRate);
        const bool back = runs[i].back_at > 0 && runs[i].back_at - fail_at <= 4.0;
        // The ring may still hold up to ~150 ms (loopback trails the clock by that much).
        const bool complete = have > elapsed - 0.5 && have < elapsed + 0.2;
        std::printf("  %s  %s came back%s; timeline %.2f s of %.2f s\n", back && complete ? "ok  " : "FAIL", names[i],
                    runs[i].back_at > 0 ? (" after " + std::to_string(runs[i].back_at - fail_at).substr(0, 4) + " s").c_str() : " never",
                    have, elapsed);
        bad += !(back && complete);
    }
    std::printf(bad ? "FAIL\n" : "PASS\n");
    return bad ? 1 : 0;
}
