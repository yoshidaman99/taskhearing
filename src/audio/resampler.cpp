#include "audio/resampler.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace th::audio {
namespace {

constexpr double kPi = 3.14159265358979323846;

double bessel_i0(double x) {
    double sum = 1.0, term = 1.0;
    for (int k = 1; k < 50; ++k) {
        term *= (x / (2.0 * k)) * (x / (2.0 * k));
        sum += term;
        if (term < 1e-12 * sum) break;
    }
    return sum;
}

}  // namespace

Resampler::Resampler(int in_rate, int out_rate, std::size_t max_input_frames, int taps_per_phase)
    : in_rate_(in_rate), out_rate_(out_rate), taps_(taps_per_phase), max_block_(max_input_frames) {
    const int g = std::gcd(in_rate, out_rate);
    up_ = out_rate / g;
    down_ = in_rate / g;
    passthrough_ = (up_ == 1 && down_ == 1);

    // Prototype low-pass at the upsampled rate. Cut-off just below the lower Nyquist, so speech
    // up to ~7.2 kHz survives at 16 kHz output and nothing aliases.
    const int n = taps_ * up_;
    const double cutoff = 0.5 / std::max(up_, down_) * 0.90;  // cycles per upsampled sample
    const double beta = 8.0;
    const double i0b = bessel_i0(beta);
    std::vector<double> proto(n);
    const double mid = (n - 1) / 2.0;
    for (int i = 0; i < n; ++i) {
        const double t = i - mid;
        const double sinc = (t == 0.0) ? 2.0 * cutoff : std::sin(2.0 * kPi * cutoff * t) / (kPi * t);
        const double r = (2.0 * i) / (n - 1) - 1.0;
        const double win = bessel_i0(beta * std::sqrt(std::max(0.0, 1.0 - r * r))) / i0b;
        proto[i] = sinc * win * up_;  // * up_ restores the gain lost by zero-stuffing
    }

    // Polyphase split: phase p uses proto[p + k*up_], k = 0..taps-1. Stored reversed in k so the
    // inner loop is a forward dot product over the input history.
    coeffs_.resize(static_cast<std::size_t>(n));
    for (int p = 0; p < up_; ++p)
        for (int k = 0; k < taps_; ++k)
            coeffs_[static_cast<std::size_t>(p) * taps_ + (taps_ - 1 - k)] = static_cast<float>(proto[p + k * up_]);

    buf_.assign(static_cast<std::size_t>(taps_ - 1) + max_block_, 0.0f);
    reset();
}

void Resampler::reset() noexcept {
    std::fill(buf_.begin(), buf_.end(), 0.0f);
    pos_ = static_cast<std::int64_t>(taps_ - 1) * up_;
}

std::size_t Resampler::max_output(std::size_t n) const noexcept {
    return n * static_cast<std::size_t>(up_) / static_cast<std::size_t>(down_) + 2;
}

std::size_t Resampler::process(const float* in, std::size_t n, float* out) noexcept {
    if (passthrough_) {
        std::copy_n(in, n, out);
        return n;
    }
    std::size_t written = 0;
    while (n > 0) {
        const std::size_t chunk = std::min(n, max_block_);
        written += process_block(in, chunk, out + written);
        in += chunk;
        n -= chunk;
    }
    return written;
}

std::size_t Resampler::process_block(const float* in, std::size_t n, float* out) noexcept {
    const std::size_t hist = static_cast<std::size_t>(taps_ - 1);
    std::copy_n(in, n, buf_.begin() + static_cast<std::ptrdiff_t>(hist));
    const std::int64_t len = static_cast<std::int64_t>(hist + n);

    std::size_t written = 0;
    while (true) {
        const std::int64_t idx = pos_ / up_;  // newest input sample this output depends on
        if (idx >= len) break;
        const int phase = static_cast<int>(pos_ % up_);
        const float* h = coeffs_.data() + static_cast<std::size_t>(phase) * taps_;
        const float* x = buf_.data() + (idx - (taps_ - 1));
        float acc = 0.0f;
        for (int k = 0; k < taps_; ++k) acc += h[k] * x[k];
        out[written++] = acc;
        pos_ += down_;
    }

    // Keep the last taps-1 samples as history for the next block.
    std::copy(buf_.begin() + static_cast<std::ptrdiff_t>(n), buf_.begin() + static_cast<std::ptrdiff_t>(n + hist),
              buf_.begin());
    pos_ -= static_cast<std::int64_t>(n) * up_;
    return written;
}

}  // namespace th::audio
