#pragma once
// Voice activity detection. Frames are 512 samples at 16 kHz (32 ms), the size Silero VAD uses,
// so the Silero implementation (needs ONNX Runtime) can drop in behind the same interface.

#include <cstddef>
#include <memory>

namespace th::audio {

inline constexpr int kSampleRate = 16000;
inline constexpr std::size_t kVadFrame = 512;

class Vad {
public:
    virtual ~Vad() = default;
    // Probability (0..1) that this 512-sample frame contains speech.
    virtual float speech_probability(const float* frame) noexcept = 0;
    virtual void reset() noexcept = 0;
};

// Fallback VAD with no model: tracks the noise floor and scores frames by how far their energy
// rises above it, weighted by how much of that energy sits in the speech band (~300-3400 Hz).
class EnergyVad final : public Vad {
public:
    float speech_probability(const float* frame) noexcept override;
    void reset() noexcept override;

private:
    float noise_db_ = -60.0f;
    bool initialised_ = false;
    float hp_prev_in_ = 0.0f, hp_prev_out_ = 0.0f;  // high-pass state
    float lp_state_ = 0.0f;                         // low-pass state
};

std::unique_ptr<Vad> make_energy_vad();

}  // namespace th::audio
