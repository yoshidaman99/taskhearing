#pragma once
// Streaming rational resampler (polyphase, Kaiser-windowed sinc). Mono float in, mono float out.
// All buffers are sized at construction; process() never allocates.

#include <cstddef>
#include <cstdint>
#include <vector>

namespace th::audio {

class Resampler {
public:
    // max_input_frames: the largest block process() will be given in one call (bigger blocks are
    // split internally).
    // 160 taps per phase gives a ~1.6 kHz transition band at 48 kHz input and > 50 dB alias
    // rejection, for ~2.6 M multiply-adds per second of output. Cheap enough to keep.
    Resampler(int in_rate, int out_rate, std::size_t max_input_frames = 48000, int taps_per_phase = 160);

    int in_rate() const noexcept { return in_rate_; }
    int out_rate() const noexcept { return out_rate_; }

    // Worst-case output size for n input frames (use to size the output buffer).
    std::size_t max_output(std::size_t n) const noexcept;

    // Resamples n frames from in; writes to out and returns the number of frames written.
    std::size_t process(const float* in, std::size_t n, float* out) noexcept;

    void reset() noexcept;

private:
    std::size_t process_block(const float* in, std::size_t n, float* out) noexcept;

    int in_rate_, out_rate_;
    int up_ = 1, down_ = 1;  // L and M
    int taps_ = 32;          // taps per phase (K)
    std::size_t max_block_;
    std::vector<float> coeffs_;  // [phase][k], phase-major, k reversed for a forward dot product
    std::vector<float> buf_;     // (taps_-1) history + up to max_block_ new samples
    std::int64_t pos_ = 0;       // position in upsampled units, relative to buf_[0]
    bool passthrough_ = false;
};

}  // namespace th::audio
