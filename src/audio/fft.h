#pragma once
// Small mixed-radix complex FFT (radix 2/3/4/5, any size made of those factors), in the style of
// KISS FFT. Used for DeepFilterNet's 960-point STFT. Plans are built once; transforms don't allocate.

#include <complex>
#include <cstddef>
#include <vector>

namespace th::audio {

using cfloat = std::complex<float>;

class Fft {
public:
    explicit Fft(std::size_t n);  // n must factor into 2, 3, 5
    std::size_t size() const noexcept { return n_; }

    // Unnormalized: forward uses e^{-i}, inverse e^{+i} (inverse(forward(x)) == n * x).
    void forward(const cfloat* in, cfloat* out) noexcept { run(in, out, fwd_); }
    void inverse(const cfloat* in, cfloat* out) noexcept { run(in, out, inv_); }

    // Real helpers. rfft writes n/2+1 bins. irfft reads n/2+1 bins (imag of DC/Nyquist ignored).
    void rfft(const float* in, cfloat* out) noexcept;
    void irfft(const cfloat* in, float* out) noexcept;

private:
    void run(const cfloat* in, cfloat* out, const std::vector<cfloat>& tw) noexcept;
    void work(cfloat* out, const cfloat* f, std::size_t fstride, const int* factors, const std::vector<cfloat>& tw) noexcept;
    void butterfly(cfloat* out, std::size_t fstride, int m, int p, const std::vector<cfloat>& tw) noexcept;

    std::size_t n_;
    std::vector<int> factors_;  // pairs (p, m)
    std::vector<cfloat> fwd_, inv_;
    std::vector<cfloat> scratch_, a_, b_;
};

}  // namespace th::audio
