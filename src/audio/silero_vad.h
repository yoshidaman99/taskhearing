#pragma once
// Silero VAD v5 (ONNX, ~2 MB) behind the Vad interface.
//
// Each call takes one 512-sample frame at 16 kHz. The model also needs the last 64 samples of the
// previous frame in front of it (576 in total) and carries a [2,1,128] recurrent state between
// calls. Runs on the CPU: one frame costs well under a millisecond, cheaper than a GPU round trip.
// No allocation per frame: all tensors wrap buffers owned by this object.

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

#include "audio/vad.h"

namespace Ort {
struct Session;
}  // namespace Ort

namespace th::audio {

class SileroVad final : public Vad {
public:
    // Returns nullptr and fills `error` if the model can't be loaded.
    static std::unique_ptr<SileroVad> load(const std::filesystem::path& model, std::string& error);
    ~SileroVad() override;

    float speech_probability(const float* frame) noexcept override;
    void reset() noexcept override;

private:
    SileroVad() = default;
    static constexpr std::size_t kContext = 64;
    static constexpr std::size_t kState = 2 * 1 * 128;

    std::unique_ptr<Ort::Session> session_;
    std::array<float, kContext + kVadFrame> input_{};
    std::array<float, kState> state_{}, state_out_{};
    std::array<float, 1> prob_{};
    std::int64_t sr_ = kSampleRate;
    struct Tensors;
    std::unique_ptr<Tensors> t_;
};

// The default VAD: Silero if the model file exists, otherwise the energy VAD.
// `which` reports what was chosen (for logs).
std::unique_ptr<Vad> make_best_vad(const std::filesystem::path& silero_model, std::string& which);

}  // namespace th::audio
