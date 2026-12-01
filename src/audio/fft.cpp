#include "audio/fft.h"

#include <cmath>
#include <stdexcept>

namespace th::audio {

Fft::Fft(std::size_t n) : n_(n) {
    std::size_t rest = n;
    int max_p = 1;
    for (int p : {4, 2, 3, 5}) {
        while (rest % static_cast<std::size_t>(p) == 0) {
            rest /= static_cast<std::size_t>(p);
            factors_.push_back(p);
            factors_.push_back(static_cast<int>(rest));
            max_p = std::max(max_p, p);
        }
    }
    if (rest != 1 || n == 0) throw std::invalid_argument("FFT size must factor into 2, 3 and 5");
    fwd_.resize(n);
    inv_.resize(n);
    for (std::size_t k = 0; k < n; ++k) {
        const double ph = -2.0 * 3.14159265358979323846 * static_cast<double>(k) / static_cast<double>(n);
        fwd_[k] = {static_cast<float>(std::cos(ph)), static_cast<float>(std::sin(ph))};
        inv_[k] = std::conj(fwd_[k]);
    }
    scratch_.resize(static_cast<std::size_t>(max_p));
    a_.resize(n);
    b_.resize(n);
}

void Fft::run(const cfloat* in, cfloat* out, const std::vector<cfloat>& tw) noexcept {
    work(out, in, 1, factors_.data(), tw);
}

void Fft::work(cfloat* out, const cfloat* f, std::size_t fstride, const int* factors,
               const std::vector<cfloat>& tw) noexcept {
    const int p = factors[0];
    const int m = factors[1];
    cfloat* const beg = out;
    cfloat* const end = out + static_cast<std::ptrdiff_t>(p) * m;
    if (m == 1) {
        for (; out != end; ++out, f += fstride) *out = *f;
    } else {
        for (; out != end; out += m, f += fstride) work(out, f, fstride * static_cast<std::size_t>(p), factors + 2, tw);
    }
    butterfly(beg, fstride, m, p, tw);
}

void Fft::butterfly(cfloat* out, std::size_t fstride, int m, int p, const std::vector<cfloat>& tw) noexcept {
    for (int u = 0; u < m; ++u) {
        int k = u;
        for (int q = 0; q < p; ++q, k += m) scratch_[static_cast<std::size_t>(q)] = out[k];
        k = u;
        for (int q1 = 0; q1 < p; ++q1, k += m) {
            std::size_t twidx = 0;
            cfloat acc = scratch_[0];
            for (int q = 1; q < p; ++q) {
                twidx += fstride * static_cast<std::size_t>(k);
                twidx %= n_;
                acc += scratch_[static_cast<std::size_t>(q)] * tw[twidx];
            }
            out[k] = acc;
        }
    }
}

void Fft::rfft(const float* in, cfloat* out) noexcept {
    for (std::size_t i = 0; i < n_; ++i) a_[i] = {in[i], 0.0f};
    forward(a_.data(), b_.data());
    for (std::size_t k = 0; k <= n_ / 2; ++k) out[k] = b_[k];
}

void Fft::irfft(const cfloat* in, float* out) noexcept {
    const std::size_t h = n_ / 2;
    a_[0] = {in[0].real(), 0.0f};
    for (std::size_t k = 1; k < h; ++k) {
        a_[k] = in[k];
        a_[n_ - k] = std::conj(in[k]);
    }
    a_[h] = {in[h].real(), 0.0f};
    inverse(a_.data(), b_.data());
    for (std::size_t i = 0; i < n_; ++i) out[i] = b_[i].real();
}

}  // namespace th::audio
