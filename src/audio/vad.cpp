#include "audio/vad.h"

#include <algorithm>
#include <cmath>

namespace th::audio {

float EnergyVad::speech_probability(const float* frame) noexcept {
    // Band-limit to roughly the speech band with two one-pole filters, then measure energy.
    constexpr float kHpA = 0.969f;  // ~80 Hz high-pass at 16 kHz (voices carry energy from ~85 Hz up)
    constexpr float kLpA = 0.26f;   // ~3.4 kHz low-pass at 16 kHz
    double full = 1e-12, band = 1e-12;
    for (std::size_t i = 0; i < kVadFrame; ++i) {
        const float x = frame[i];
        const float hp = kHpA * (hp_prev_out_ + x - hp_prev_in_);
        hp_prev_in_ = x;
        hp_prev_out_ = hp;
        lp_state_ += kLpA * (hp - lp_state_);
        full += static_cast<double>(x) * x;
        band += static_cast<double>(lp_state_) * lp_state_;
    }
    const float db = 10.0f * static_cast<float>(std::log10(band / kVadFrame));
    const float band_ratio = static_cast<float>(band / full);

    if (!initialised_) {
        noise_db_ = db;
        initialised_ = true;
    }
    // Noise floor: falls fast, rises slowly (so speech doesn't drag it up).
    noise_db_ = (db < noise_db_) ? 0.7f * noise_db_ + 0.3f * db : 0.998f * noise_db_ + 0.002f * db;
    noise_db_ = std::max(noise_db_, -80.0f);

    // 6 dB above the floor = unsure, 18 dB above = confident speech. Absolute gate at -55 dBFS.
    const float snr = db - noise_db_;
    float p = std::clamp((snr - 6.0f) / 12.0f, 0.0f, 1.0f);
    if (db < -55.0f) p = 0.0f;
    // Mostly-out-of-band energy (rumble, hiss, clicks) is unlikely to be speech.
    p *= std::clamp((band_ratio - 0.05f) / 0.25f, 0.0f, 1.0f);
    return p;
}

void EnergyVad::reset() noexcept {
    noise_db_ = -60.0f;
    initialised_ = false;
    hp_prev_in_ = hp_prev_out_ = lp_state_ = 0.0f;
}

std::unique_ptr<Vad> make_energy_vad() { return std::make_unique<EnergyVad>(); }

}  // namespace th::audio
