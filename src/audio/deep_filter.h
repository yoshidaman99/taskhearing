#pragma once
// DeepFilterNet3 noise removal (3 small ONNX networks, 48 kHz, ~2 M parameters).
//
// The exported networks keep no recurrent state between calls, so instead of the frame-by-frame
// streaming loop of the original Rust code, a whole speech segment is processed at once:
//   STFT (960 / 480, Vorbis window) -> ERB + complex features (running normalisation)
//   -> encoder -> ERB gain decoder + deep-filter decoder (outputs aligned 2 frames ahead)
//   -> gains on all bins, 5-tap complex deep filter on the lowest 96 bins -> ISTFT.
// The networks run in fixed-size overlapping chunks (1 s warm-up context per chunk), so memory
// stays ~25 MB whatever the segment length and the GPU sees a single input shape.
//
// Denoiser16k wraps it for the 16 kHz pipeline: 16 kHz -> 48 kHz -> DeepFilterNet3 -> 16 kHz,
// with the resamplers' delay removed so the output lines up sample for sample with the input.

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "audio/fft.h"
#include "audio/onnx_session.h"
#include "audio/resampler.h"

namespace th::audio {

class DeepFilter {
public:
    static constexpr int kRate = 48000;

    // `dir` holds enc.onnx, erb_dec.onnx, df_dec.onnx. `note` reports where it runs.
    static std::unique_ptr<DeepFilter> load(const std::filesystem::path& dir, Device device, std::string& error,
                                            std::string& note);
    ~DeepFilter();

    // Max noise reduction in dB (100 = unlimited). Lower values keep a little of the background,
    // which can sound more natural; speech recognition is usually happiest around 20-30 dB.
    void set_attenuation_limit_db(float db) noexcept;
    // Frames per network call (core, without the warm-up context). Mainly for tests.
    void set_chunk_frames(int frames) noexcept { chunk_ = frames; }

    // 48 kHz mono in, same length out. Returns false (and copies the input) on failure.
    bool enhance(const float* x, std::size_t n, std::vector<float>& y, std::string* error = nullptr);

private:
    DeepFilter();
    void run_networks(std::size_t frames);

    struct Impl;
    std::unique_ptr<Impl> p_;
    int chunk_ = 400;  // 4 s
    float atten_lim_ = 0.0f;
};

class Denoiser16k {
public:
    explicit Denoiser16k(std::unique_ptr<DeepFilter> df);
    // In-place on a 16 kHz segment. Returns false if denoising failed (audio left untouched).
    bool process(std::vector<float>& samples, std::string* error = nullptr);
    DeepFilter& filter() noexcept { return *df_; }

private:
    std::unique_ptr<DeepFilter> df_;
    std::size_t delay_ = 0;  // round-trip resampler delay in 16 kHz samples
    std::vector<float> up_, enh_, down_;
};

}  // namespace th::audio
