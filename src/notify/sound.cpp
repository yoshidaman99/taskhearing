#include "notify/sound.h"

#include <windows.h>
#include <mmsystem.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <random>
#include <vector>

namespace th::notify {

namespace {

constexpr int kRate = 44100;
constexpr double kPi = 3.14159265358979323846;

// Bell-like note: a sine with a soft attack, exponential decay and a quiet octave overtone.
void add_note(std::vector<float>& buf, double start_s, double freq, double len_s, float amp) {
    const auto first = static_cast<std::size_t>(start_s * kRate);
    const auto n = static_cast<std::size_t>(len_s * kRate);
    if (buf.size() < first + n) buf.resize(first + n, 0.0f);
    for (std::size_t i = 0; i < n; ++i) {
        const double t = static_cast<double>(i) / kRate;
        const double env = std::min(1.0, t / 0.008) * std::exp(-t * 5.5);
        const double v = std::sin(2 * kPi * freq * t) + 0.25 * std::sin(2 * kPi * 2 * freq * t);
        buf[first + i] += static_cast<float>(amp * env * v);
    }
}

std::vector<std::int16_t> to_pcm(const std::vector<float>& f) {
    std::vector<std::int16_t> out(f.size());
    for (std::size_t i = 0; i < f.size(); ++i)
        out[i] = static_cast<std::int16_t>(std::lround(std::clamp(f[i], -1.0f, 1.0f) * 32000.0f));
    return out;
}

// One waveOut device playing one buffer (optionally looped).
struct Voice {
    HWAVEOUT h = nullptr;
    WAVEHDR hdr{};
    std::vector<std::int16_t> pcm;

    bool play(std::vector<std::int16_t> data, bool loop) {
        stop();
        pcm = std::move(data);
        WAVEFORMATEX wf{};
        wf.wFormatTag = WAVE_FORMAT_PCM;
        wf.nChannels = 1;
        wf.nSamplesPerSec = kRate;
        wf.wBitsPerSample = 16;
        wf.nBlockAlign = 2;
        wf.nAvgBytesPerSec = kRate * 2;
        if (waveOutOpen(&h, WAVE_MAPPER, &wf, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) {
            h = nullptr;
            return false;
        }
        hdr = {};
        hdr.lpData = reinterpret_cast<LPSTR>(pcm.data());
        hdr.dwBufferLength = static_cast<DWORD>(pcm.size() * sizeof(std::int16_t));
        if (loop) {
            hdr.dwFlags = WHDR_BEGINLOOP | WHDR_ENDLOOP;
            hdr.dwLoops = 0xFFFFFFFF;
        }
        waveOutPrepareHeader(h, &hdr, sizeof(hdr));
        waveOutWrite(h, &hdr, sizeof(hdr));
        return true;
    }
    bool busy() const { return h && !(hdr.dwFlags & WHDR_DONE); }
    void stop() {
        if (!h) return;
        waveOutReset(h);
        waveOutUnprepareHeader(h, &hdr, sizeof(hdr));
        waveOutClose(h);
        h = nullptr;
    }
    ~Voice() { stop(); }
};

}  // namespace

struct Sounds::Impl {
    std::mutex mu;
    Voice chime, ambient, tick;
    bool ambient_on = false;
};

Sounds::Sounds() : impl_(std::make_unique<Impl>()) {}
Sounds::~Sounds() = default;

void Sounds::chime(bool gentle) {
    std::vector<float> f;
    if (gentle) {
        add_note(f, 0.0, 659.25, 1.2, 0.18f);           // E5
    } else {
        add_note(f, 0.0, 783.99, 0.9, 0.22f);           // G5
        add_note(f, 0.12, 1046.50, 1.3, 0.20f);         // C6
    }
    std::lock_guard lk(impl_->mu);
    impl_->chime.play(to_pcm(f), false);
}

void Sounds::ting(bool countdown) {
    std::vector<float> f;
    if (countdown) {
        // C7, a short light tick (last 10 seconds): fast decay so it is gone before the next one.
        const std::size_t n = kRate * 15 / 100;
        f.resize(n);
        for (std::size_t i = 0; i < n; ++i) {
            const double t = static_cast<double>(i) / kRate;
            const double env = std::min(1.0, t / 0.003) * std::exp(-t * 40.0);
            f[i] = static_cast<float>(0.13 * env * std::sin(2 * kPi * 2093.0 * t));
        }
    } else {
        add_note(f, 0.0, 1318.51, 0.9, 0.14f);          // E6 + a soft octave: "1 minute left"
        add_note(f, 0.0, 2637.02, 0.5, 0.04f);
    }
    std::lock_guard lk(impl_->mu);
    impl_->tick.play(to_pcm(f), false);
}

void Sounds::set_ambient(bool on, float volume) {
    std::lock_guard lk(impl_->mu);
    impl_->ambient_on = on;
    if (!on) {
        impl_->ambient.stop();
        return;
    }
    // 8 s of brown noise (integrated white noise), cross-faded at the ends so the loop has no click.
    const std::size_t n = 8 * kRate, fade = kRate / 2;
    std::vector<float> f(n);
    std::mt19937 rng(7);
    std::uniform_real_distribution<float> u(-1.0f, 1.0f);
    float b = 0;
    for (auto& x : f) {
        b = (b + 0.02f * u(rng)) / 1.02f;
        x = b * 3.5f;
    }
    for (std::size_t i = 0; i < fade; ++i) {
        const float w = static_cast<float>(i) / fade;
        f[n - fade + i] = f[n - fade + i] * (1 - w) + f[i] * w;
    }
    f.resize(n - fade);
    for (auto& x : f) x *= volume;
    impl_->ambient.play(to_pcm(f), true);
}

bool Sounds::ambient() const { return impl_->ambient_on; }

}  // namespace th::notify
