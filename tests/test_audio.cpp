// Unit tests for the audio core. No framework needed: each CHECK prints and counts failures.

#include <chrono>
#include <cmath>
#include <string>
#include <cstdio>
#include <filesystem>
#include <random>
#include <vector>

#include "audio/resampler.h"
#include "audio/ring_buffer.h"
#include "audio/deep_filter.h"
#include "audio/echo_guard.h"
#include "audio/fft.h"
#include "audio/segmenter.h"
#include "audio/silero_vad.h"
#include "audio/vad.h"
#include "audio/wav_writer.h"

using namespace th::audio;

static int g_failures = 0, g_checks = 0;
#define CHECK(cond, ...)                                              \
    do {                                                              \
        ++g_checks;                                                   \
        if (!(cond)) {                                                \
            ++g_failures;                                             \
            std::printf("  FAIL %s:%d  %s  ", __FILE__, __LINE__, #cond); \
            std::printf(__VA_ARGS__);                                 \
            std::printf("\n");                                        \
        }                                                             \
    } while (0)

static constexpr double kPi = 3.14159265358979323846;

static std::vector<float> sine(int rate, double hz, double seconds, float amp = 0.5f) {
    std::vector<float> v(static_cast<std::size_t>(rate * seconds));
    for (std::size_t i = 0; i < v.size(); ++i) v[i] = amp * static_cast<float>(std::sin(2 * kPi * hz * i / rate));
    return v;
}

static double rms(const float* x, std::size_t n) {
    double s = 0;
    for (std::size_t i = 0; i < n; ++i) s += static_cast<double>(x[i]) * x[i];
    return std::sqrt(s / static_cast<double>(n));
}

// Speech-like test signal: 150 Hz voice with harmonics to ~3 kHz, slowly modulated like syllables.
static void add_voice(std::vector<float>& v, double from_s, double to_s, float amp = 0.3f) {
    for (std::size_t i = static_cast<std::size_t>(from_s * kSampleRate); i < static_cast<std::size_t>(to_s * kSampleRate) && i < v.size(); ++i) {
        const double t = static_cast<double>(i) / kSampleRate;
        double s = 0;
        for (int h = 1; h <= 20; ++h) s += std::sin(2 * kPi * 150.0 * h * t) / h;
        const double env = 0.6 + 0.4 * std::sin(2 * kPi * 4.0 * t);  // 4 syllables/s
        v[i] += static_cast<float>(amp * env * s / 3.0);
    }
}

static std::vector<float> noise(double seconds, float amp, unsigned seed = 1) {
    std::mt19937 rng(seed);
    std::normal_distribution<float> d(0.0f, amp);
    std::vector<float> v(static_cast<std::size_t>(seconds * kSampleRate));
    for (auto& x : v) x = d(rng);
    return v;
}

static void test_ring() {
    std::printf("ring buffer\n");
    RingBuffer<float> rb(10);  // rounds to 16
    CHECK(rb.capacity() == 16, "cap %zu", rb.capacity());
    std::vector<float> a(12), b(16);
    for (int i = 0; i < 12; ++i) a[i] = static_cast<float>(i);
    CHECK(rb.push(a.data(), 12) == 12, "");
    CHECK(rb.pop(b.data(), 8) == 8 && b[7] == 7.0f, "");
    CHECK(rb.push(a.data(), 12) == 12, "wrap push");  // 4 left + 12 = 16, wraps around
    CHECK(rb.pop(b.data(), 16) == 16 && b[0] == 8.0f && b[4] == 0.0f && b[15] == 11.0f, "wrap order");
    CHECK(rb.push(a.data(), 12) == 12 && rb.push(a.data(), 12) == 4 && rb.dropped() == 8, "dropped %zu", rb.dropped());
}

static void test_resampler(int in_rate) {
    std::printf("resampler %d -> 16000\n", in_rate);
    Resampler r(in_rate, 16000, 4800);
    // 1 kHz passes at full level; feed in odd-sized chunks to exercise block boundaries.
    const auto in = sine(in_rate, 1000.0, 2.0);
    std::vector<float> out(r.max_output(in.size()) + 16);
    std::size_t produced = 0, pos = 0, chunk = 441;
    while (pos < in.size()) {
        const std::size_t n = std::min(chunk, in.size() - pos);
        produced += r.process(in.data() + pos, n, out.data() + produced);
        pos += n;
        chunk = chunk == 441 ? 1013 : 441;
    }
    const double expected_len = in.size() * 16000.0 / in_rate;
    CHECK(std::abs(static_cast<double>(produced) - expected_len) <= 2, "len %zu vs %.0f", produced, expected_len);
    const double level = rms(out.data() + 1000, produced - 2000);
    CHECK(std::abs(level - 0.5 / std::sqrt(2.0)) < 0.01, "1 kHz rms %.4f", level);
    // Zero crossings: 1 kHz for ~1.875 s -> ~3750 crossings.
    int zc = 0;
    for (std::size_t i = 1001; i < produced - 1000; ++i) zc += (out[i - 1] < 0) != (out[i] < 0);
    const double hz = zc / 2.0 / ((produced - 2001) / 16000.0);
    CHECK(std::abs(hz - 1000.0) < 3.0, "freq %.1f Hz", hz);

    // A 10 kHz tone is above the 8 kHz output Nyquist and must be removed, not aliased to 6 kHz.
    if (in_rate <= 20000) return;  // no 10 kHz tone exists at this input rate
    Resampler r2(in_rate, 16000, 48000);
    const auto hi = sine(in_rate, 10000.0, 1.0);
    std::vector<float> out2(r2.max_output(hi.size()));
    const std::size_t n2 = r2.process(hi.data(), hi.size(), out2.data());
    const double alias_db = 20 * std::log10(rms(out2.data() + 500, n2 - 1000) / (0.5 / std::sqrt(2.0)) + 1e-12);
    CHECK(alias_db < -50.0, "10 kHz leaks at %.1f dB", alias_db);
}

static std::vector<Segment> run_segmenter(const std::vector<float>& audio) {
    std::vector<Segment> segs;
    Segmenter s("me", make_energy_vad(), [&](Segment&& seg) { segs.push_back(std::move(seg)); });
    for (std::size_t i = 0; i < audio.size(); i += 160) s.feed(audio.data() + i, std::min<std::size_t>(160, audio.size() - i));
    s.flush();
    return segs;
}

static void test_segmenter() {
    std::printf("segmenter + energy VAD\n");
    auto audio = noise(9.0, 0.001f);   // quiet room (-60 dBFS)
    add_voice(audio, 1.0, 3.0);        // sentence 1
    add_voice(audio, 4.0, 5.5);        // sentence 2 after a 1 s pause
    add_voice(audio, 5.8, 6.4);        // continues after a 300 ms pause -> same segment
    const auto segs = run_segmenter(audio);
    CHECK(segs.size() == 2, "got %zu segments", segs.size());
    if (segs.size() == 2) {
        CHECK(std::abs(segs[0].start_seconds() - 0.68) < 0.15, "seg1 start %.2f (expect ~1.0 - 0.32 preroll)", segs[0].start_seconds());
        CHECK(segs[0].duration_seconds() > 2.2 && segs[0].duration_seconds() < 3.0, "seg1 dur %.2f", segs[0].duration_seconds());
        CHECK(std::abs(segs[1].start_seconds() - 3.68) < 0.15, "seg2 start %.2f", segs[1].start_seconds());
        CHECK(segs[1].start_seconds() + segs[1].duration_seconds() > 6.4, "seg2 must include the part after the short pause");
    }

    // Noise alone (fan hiss) must not create segments.
    const auto hiss = noise(6.0, 0.02f, 7);
    const auto none = run_segmenter(hiss);
    CHECK(none.empty(), "hiss made %zu segments", none.size());

    // One minute of non-stop talking is split into pieces of at most 25 s, with nothing lost.
    auto talk = noise(60.0, 0.001f, 3);
    add_voice(talk, 0.5, 59.5);
    const auto long_segs = run_segmenter(talk);
    double total = 0, longest = 0;
    for (const auto& s : long_segs) {
        total += s.duration_seconds();
        longest = std::max(longest, s.duration_seconds());
    }
    CHECK(long_segs.size() >= 3, "%zu pieces", long_segs.size());
    CHECK(longest <= 25.0 + 0.05, "longest %.2f s", longest);
    CHECK(total > 58.5, "kept %.1f of 59 s", total);
}

static void test_wav() {
    std::printf("wav round trip\n");
    const auto tone = sine(16000, 440.0, 0.5);
    const auto path = std::filesystem::temp_directory_path() / "th_test.wav";
    CHECK(write_wav_pcm16(path, tone.data(), tone.size(), 16000), "write");
    std::vector<float> back;
    int rate = 0;
    CHECK(read_wav_mono(path, back, rate) && rate == 16000 && back.size() == tone.size(), "read");
    double err = 0;
    for (std::size_t i = 0; i < back.size() && i < tone.size(); ++i) err = std::max(err, static_cast<double>(std::abs(back[i] - tone[i])));
    CHECK(err < 1.0 / 16000, "max error %.6f", err);
    std::filesystem::remove(path);
}

// Silero on a real recorded sentence and on loud hiss. Mirrors the Python check (106 of 240
// frames above 0.5 for read_0001, hiss max 0.12).
static void test_silero() {
    std::printf("silero vad\n");
    std::string err;
    auto vad = SileroVad::load(std::filesystem::path(TH_MODELS_DIR) / "audio" / "silero_vad.onnx", err);
    CHECK(vad != nullptr, "load failed: %s", err.c_str());
    if (!vad) return;
    std::vector<float> clip;
    int rate = 0;
    const auto wav = std::filesystem::path(TH_DATA_DIR) / "read" / "read_0001.wav";
    if (read_wav_mono(wav, clip, rate) && rate == kSampleRate) {
        int speech = 0, frames = 0;
        for (std::size_t i = 0; i + kVadFrame < clip.size(); i += kVadFrame, ++frames)
            speech += vad->speech_probability(clip.data() + i) > 0.5f;
        CHECK(speech > frames / 4, "only %d of %d frames speech", speech, frames);
    } else {
        std::printf("  (skipped real-speech check: %s not found)\n", wav.string().c_str());
    }
    vad->reset();
    const auto hiss = noise(3.0, 0.02f, 9);
    float worst = 0;
    for (std::size_t i = 0; i + kVadFrame < hiss.size(); i += kVadFrame) worst = std::max(worst, vad->speech_probability(hiss.data() + i));
    CHECK(worst < 0.5f, "hiss scored %.2f", worst);
    // Speed: one frame must be far below its 32 ms of audio.
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 300; ++i) vad->speech_probability(hiss.data() + (i % 80) * kVadFrame);
    const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / 300;
    std::printf("  %.0f us per 32 ms frame\n", us);
    CHECK(us < 3000, "%.0f us per frame", us);
}

static void test_fft() {
    std::printf("fft 960\n");
    Fft fft(960);
    std::vector<float> x(960);
    std::mt19937 rng(5);
    std::normal_distribution<float> d;
    for (auto& v : x) v = d(rng);
    std::vector<cfloat> X(481);
    fft.rfft(x.data(), X.data());
    double worst = 0;
    for (std::size_t k = 0; k < 481; k += 37) {  // spot-check against a direct DFT
        std::complex<double> ref{};
        for (std::size_t i = 0; i < 960; ++i) ref += static_cast<double>(x[i]) * std::polar(1.0, -2 * kPi * k * i / 960.0);
        worst = std::max(worst, std::abs(ref - std::complex<double>(X[k])));
    }
    CHECK(worst < 1e-3, "DFT mismatch %.2e", worst);
    std::vector<float> back(960);
    fft.irfft(X.data(), back.data());
    double rt = 0;
    for (std::size_t i = 0; i < 960; ++i) rt = std::max(rt, static_cast<double>(std::abs(back[i] / 960.0f - x[i])));
    CHECK(rt < 1e-5, "round trip error %.2e", rt);
}

static double si_sdr(const std::vector<float>& ref, const std::vector<float>& est) {
    double dot = 0, rr = 0;
    for (std::size_t i = 0; i < ref.size(); ++i) dot += static_cast<double>(ref[i]) * est[i], rr += static_cast<double>(ref[i]) * ref[i];
    const double a = dot / rr;
    double s = 0, e = 0;
    for (std::size_t i = 0; i < ref.size(); ++i) {
        const double t = a * ref[i];
        s += t * t;
        e += (est[i] - t) * (est[i] - t);
    }
    return 10 * std::log10(s / e);
}

// Real speech + white noise at 5 dB SNR must come out much cleaner (the Python prototype of the
// same pipeline reaches 17.6 dB SI-SDR on this clip).
static void test_deep_filter() {
    std::printf("deepfilternet3\n");
    std::vector<float> clean;
    int rate = 0;
    const auto wav = std::filesystem::path(TH_DATA_DIR) / "read" / "read_0001.wav";
    if (!read_wav_mono(wav, clean, rate) || rate != kSampleRate) {
        std::printf("  (skipped: %s not found)\n", wav.string().c_str());
        return;
    }
    std::string err, note;
    auto df = DeepFilter::load(std::filesystem::path(TH_MODELS_DIR) / "audio" / "dfn3", Device::Cpu, err, note);
    CHECK(df != nullptr, "load failed: %s", err.c_str());
    if (!df) return;
    double ps = 0;
    for (float v : clean) ps += static_cast<double>(v) * v;
    auto nz = noise(static_cast<double>(clean.size()) / kSampleRate + 1, 1.0f, 11);
    double pn = 0;
    for (std::size_t i = 0; i < clean.size(); ++i) pn += static_cast<double>(nz[i]) * nz[i];
    const float g = static_cast<float>(std::sqrt(ps / pn) / std::pow(10.0, 5.0 / 20));
    std::vector<float> noisy(clean.size());
    for (std::size_t i = 0; i < clean.size(); ++i) noisy[i] = clean[i] + g * nz[i];

    Denoiser16k den(std::move(df));
    auto enh = noisy;
    const auto t0 = std::chrono::steady_clock::now();
    CHECK(den.process(enh, &err), "process: %s", err.c_str());
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    const double before = si_sdr(clean, noisy), after = si_sdr(clean, enh);
    std::printf("  SI-SDR %.1f dB -> %.1f dB, %.2f s for %.1f s of audio (CPU)\n", before, after, secs,
                static_cast<double>(clean.size()) / kSampleRate);
    CHECK(after > before + 9.0, "only %.1f dB better", after - before);

    // Small chunks (many warm-up seams) must sound nearly the same as one big chunk.
    den.filter().set_chunk_frames(100);
    auto enh2 = noisy;
    den.process(enh2);
    const double seams = si_sdr(clean, enh2);
    CHECK(std::abs(seams - after) < 1.0, "chunked %.1f vs %.1f dB", seams, after);
    den.filter().set_chunk_frames(400);

    // Silence in, silence out (no hiss or artefacts added).
    std::vector<float> quiet(kSampleRate, 0.0f);
    den.process(quiet);
    CHECK(rms(quiet.data(), quiet.size()) < 1e-4, "silence became %.2e rms", rms(quiet.data(), quiet.size()));
}

// ---- Echo guard (Phase 9)

static std::vector<float> load16k(const std::filesystem::path& f, float target_rms) {
    std::vector<float> x;
    int rate = 0;
    if (!read_wav_mono(f, x, rate) || rate != kSampleRate) return {};
    const double r = rms(x.data(), x.size());
    for (auto& v : x) v = static_cast<float>(v * target_rms / r);
    return x;
}

// Speakers -> room -> mic: delay, a decaying random room response (~60 ms), quieter.
static std::vector<float> through_room(const std::vector<float>& far, int delay_ms, float gain) {
    std::mt19937 rng(11);
    std::normal_distribution<float> d(0.0f, 1.0f);
    std::vector<float> ir(960);
    double e = 0;
    for (std::size_t k = 0; k < ir.size(); ++k) {
        ir[k] = d(rng) * static_cast<float>(std::exp(-static_cast<double>(k) / 320.0));
        e += ir[k] * ir[k];
    }
    ir[0] += 2.0f;  // direct path
    e = std::sqrt(e + 4.0);
    const std::size_t delay = static_cast<std::size_t>(delay_ms) * kSampleRate / 1000;
    std::vector<float> out(far.size() + delay, 0.0f);
    for (std::size_t i = 0; i < far.size(); ++i) {
        if (far[i] == 0.0f) continue;
        for (std::size_t k = 0; k < ir.size() && i + delay + k < out.size(); ++k)
            out[i + delay + k] += static_cast<float>(gain * far[i] * ir[k] / e);
    }
    out.resize(far.size());
    return out;
}

static void test_echo_guard() {
    std::printf("echo guard\n");
    const auto far = load16k(std::filesystem::path(TH_TEST_DATA) / "meeting.wav", 0.08f);     // the other side
    // "You": a private recording, not in the public repo. Skipped like the Silero and DeepFilterNet
    // real-speech checks when it is missing; tests/echo_test.py covers the guard end to end.
    const auto me_path = std::filesystem::path(TH_DATA_DIR) / "read" / "read_0002.wav";
    if (!std::filesystem::exists(me_path)) {
        std::printf("  (skipped: %s not found)\n", me_path.string().c_str());
        return;
    }
    const auto me = load16k(me_path, 0.08f);
    CHECK(!far.empty() && !me.empty(), "test audio missing");
    if (far.empty() || me.empty()) return;

    const double T0 = 1000.0;  // wall-clock seconds at the first reference sample
    auto feed_reference = [&](EchoGuard& g, const std::vector<float>& ref) {
        for (std::size_t i = 0; i < ref.size(); i += 480) {
            const std::size_t n = std::min<std::size_t>(480, ref.size() - i);
            g.add_reference(ref.data() + i, n, T0 + static_cast<double>(i + n) / kSampleRate);
        }
    };
    // A "mic segment" = mic[from, to) in the same timeline, shifted by the clock offset.
    auto judge = [&](EchoGuard& g, const std::vector<float>& mic, double from_s, double to_s, double clock_offset_s) {
        const auto a = static_cast<std::size_t>(from_s * kSampleRate), b = static_cast<std::size_t>(to_s * kSampleRate);
        return g.check(mic.data() + a, b - a, T0 + to_s + clock_offset_s);
    };
    std::vector<float> room_noise = noise(far.size() / static_cast<double>(kSampleRate) + 1, 0.002f, 5);
    room_noise.resize(far.size());
    auto mix = [&](std::initializer_list<const std::vector<float>*> parts) {
        std::vector<float> m(room_noise);
        for (const auto* p : parts)
            for (std::size_t i = 0; i < m.size() && i < p->size(); ++i) m[i] += (*p)[i];
        return m;
    };

    EchoGuard g;
    feed_reference(g, far);
    CHECK(g.frames() > 3000, "%zu frames kept", g.frames());

    // 1. Speakers only, laptop speakers 150 ms -> echo.
    const auto echo150 = through_room(far, 150, 0.5f);
    const auto mic1 = mix({&echo150});
    for (double s : {2.0, 9.0, 20.0}) {
        const EchoVerdict v = judge(g, mic1, s, s + 4.0, 0.0);
        CHECK(v.echo, "echo at %.0f s missed: corr %.2f lag %d ms ref %.4f", s, v.correlation, v.lag_ms, v.reference_level);
        CHECK(std::abs(v.lag_ms - 150) <= 40, "lag %d ms, expected ~150", v.lag_ms);
        std::printf("  echo at %2.0f s: corr %.2f, lag %d ms\n", s, v.correlation, v.lag_ms);
    }
    // 1b. The very first words after listening starts: the echo segment begins at the first
    // reference frame, so the true delay needs reference from before it (counted as silence).
    {
        const EchoVerdict v0 = judge(g, mic1, 0.0, 3.0, 0.0);
        CHECK(v0.echo, "echo at 0 s missed: corr %.2f lag %d ms", v0.correlation, v0.lag_ms);
        std::printf("  echo at  0 s (listening just started): corr %.2f, lag %d ms\n", v0.correlation, v0.lag_ms);
    }
    // 2. Bluetooth speaker, 400 ms, and the two clocks 300 ms apart.
    const auto echo400 = through_room(far, 400, 0.4f);
    const auto mic2 = mix({&echo400});
    EchoVerdict v = judge(g, mic2, 9.0, 13.0, 0.3);
    CHECK(v.echo, "bluetooth echo + clock offset missed: corr %.2f lag %d", v.correlation, v.lag_ms);
    std::printf("  bluetooth 400 ms + clocks 300 ms apart: corr %.2f, lag %d ms\n", v.correlation, v.lag_ms);

    // 3. You talk, speakers silent -> kept.
    std::vector<float> silent(far.size(), 0.0f);
    EchoGuard quiet;
    feed_reference(quiet, silent);
    std::vector<float> me_long(far.size(), 0.0f);
    std::copy(me.begin(), me.end(), me_long.begin() + 2 * kSampleRate);
    const auto mic3 = mix({&me_long});
    v = judge(quiet, mic3, 2.0, 2.0 + me.size() / static_cast<double>(kSampleRate), 0.0);
    CHECK(!v.echo, "own voice with silent speakers dropped: corr %.2f ref %.4f", v.correlation, v.reference_level);

    // 4. You talk while the speakers play something else, with headphones (no echo) -> kept.
    v = judge(g, mic3, 2.0, 2.0 + me.size() / static_cast<double>(kSampleRate), 0.0);
    CHECK(!v.echo, "own voice over unrelated speaker sound dropped: corr %.2f lag %d", v.correlation, v.lag_ms);
    std::printf("  own voice vs other speaker sound: corr %.2f\n", v.correlation);

    // 5. Double-talk: you talk over the other side, and the mic hears both -> kept.
    const auto quieter_echo = through_room(far, 150, 0.25f);
    const auto mic5 = mix({&me_long, &quieter_echo});
    v = judge(g, mic5, 2.0, 2.0 + me.size() / static_cast<double>(kSampleRate), 0.0);
    CHECK(!v.echo, "double-talk dropped: corr %.2f lag %d", v.correlation, v.lag_ms);
    std::printf("  double-talk corr %.2f (echo at >= 0.70)\n", v.correlation);
    // ...also when the speakers are as loud in the mic as the speakers-only case (worst case).
    const auto mic5b = mix({&me_long, &echo150});
    v = judge(g, mic5b, 2.0, 2.0 + me.size() / static_cast<double>(kSampleRate), 0.0);
    CHECK(!v.echo, "double-talk over loud speakers dropped: corr %.2f lag %d", v.correlation, v.lag_ms);
    std::printf("  double-talk, loud speakers: corr %.2f\n", v.correlation);

    // 6. A segment from before the guard heard anything -> not judged as echo.
    EchoGuard empty;
    v = judge(empty, mic1, 2.0, 6.0, 0.0);
    CHECK(!v.echo, "empty guard said echo");
}

int main() {
    test_echo_guard();
    test_ring();
    test_resampler(48000);
    test_resampler(44100);
    test_resampler(16000);
    test_segmenter();
    test_wav();
    test_silero();
    test_fft();
    test_deep_filter();
    std::printf("\n%d/%d checks passed\n", g_checks - g_failures, g_checks);
    return g_failures == 0 ? 0 : 1;
}
