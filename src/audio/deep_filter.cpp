#include "audio/deep_filter.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace th::audio {
namespace {

constexpr int kFft = 960, kHop = 480, kBins = kFft / 2 + 1;
constexpr int kErb = 32, kDf = 96, kOrder = 5, kDfLookahead = 2, kConvLookahead = 2, kMinErbFreqs = 2;
constexpr float kAlpha = 0.99f;  // exp(-hop/sr / tau) rounded as libDF does (tau = 1 s)
constexpr int kLeftContext = 100;  // 1 s warm-up for the networks' recurrent layers per chunk
constexpr int kRightContext = 4;

// ERB band widths in FFT bins (libDF erb_fb).
std::array<int, kErb> erb_bands() {
    auto f2e = [](double f) { return 9.265 * std::log1p(f / (24.7 * 9.265)); };
    auto e2f = [](double e) { return 24.7 * 9.265 * (std::exp(e / 9.265) - 1.0); };
    const double lo = f2e(0.0), hi = f2e(DeepFilter::kRate / 2.0), step = (hi - lo) / kErb;
    const double width = static_cast<double>(DeepFilter::kRate) / kFft;
    std::array<int, kErb> erb{};
    int prev = 0, over = 0, total = 0;
    for (int i = 1; i <= kErb; ++i) {
        const int fb = static_cast<int>(std::lround(static_cast<float>(e2f(lo + i * step) / width)));
        int nb = fb - prev - over;
        if (nb < kMinErbFreqs) {
            over = kMinErbFreqs - nb;
            nb = kMinErbFreqs;
        } else {
            over = 0;
        }
        erb[static_cast<std::size_t>(i - 1)] = nb;
        prev = fb;
        total += nb;
    }
    erb[kErb - 1] += 1;
    erb[kErb - 1] -= (total + 1) - kBins;
    return erb;
}

}  // namespace

struct DeepFilter::Impl {
    std::unique_ptr<Ort::Session> enc, erb_dec, df_dec;
    Ort::MemoryInfo mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
    std::array<int, kErb> erb = erb_bands();
    std::array<int, kBins> band_of{};  // bin -> ERB band
    std::array<float, kFft> window{};
    Fft fft{kFft};

    // Per-segment buffers (grow only, reused between calls).
    std::vector<cfloat> spec, out;      // [T][kBins]
    std::vector<float> feat_erb;        // [T][kErb]
    std::vector<cfloat> feat_spec;      // [T][kDf]
    std::vector<float> gains;           // [T][kErb]   raw network output
    std::vector<float> coefs;           // [T][kDf][kOrder*2]
    std::vector<float> in_erb, in_spec;  // one chunk of network input
    std::vector<float> frame, time_buf;
};

DeepFilter::DeepFilter() : p_(std::make_unique<Impl>()) {
    auto& p = *p_;
    for (int i = 0; i < kFft; ++i) {
        const double s = std::sin(0.5 * 3.14159265358979323846 * (i + 0.5) / kHop);
        p.window[static_cast<std::size_t>(i)] = static_cast<float>(std::sin(0.5 * 3.14159265358979323846 * s * s));
    }
    int bin = 0;
    for (int b = 0; b < kErb; ++b)
        for (int j = 0; j < p.erb[static_cast<std::size_t>(b)]; ++j) p.band_of[static_cast<std::size_t>(bin++)] = b;
    p.frame.resize(kFft);
    p.time_buf.resize(kFft);
}

DeepFilter::~DeepFilter() = default;

std::unique_ptr<DeepFilter> DeepFilter::load(const std::filesystem::path& dir, Device device, std::string& error,
                                             std::string& note) {
    try {
        std::unique_ptr<DeepFilter> d(new DeepFilter());
        std::string n1, n2, n3;
        // The encoder carries most of the compute; the decoders are small. Same device for all three.
        d->p_->enc = make_session(dir / "enc.onnx", device, 2, n1);
        d->p_->erb_dec = make_session(dir / "erb_dec.onnx", device, 2, n2);
        d->p_->df_dec = make_session(dir / "df_dec.onnx", device, 2, n3);
        note = n1;
        return d;
    } catch (const std::exception& e) {
        error = e.what();
        return nullptr;
    }
}

void DeepFilter::set_attenuation_limit_db(float db) noexcept {
    const float lim = std::abs(db);
    atten_lim_ = lim >= 100.0f ? 0.0f : std::pow(10.0f, -lim / 20.0f);
}

void DeepFilter::run_networks(std::size_t frames) {
    auto& p = *p_;
    const std::size_t T = frames;
    const std::size_t C = static_cast<std::size_t>(kLeftContext + chunk_ + kRightContext);
    p.in_erb.assign(C * kErb, 0.0f);
    p.in_spec.assign(2 * C * kDf, 0.0f);
    const std::int64_t erb_shape[] = {1, 1, static_cast<std::int64_t>(C), kErb};
    const std::int64_t spec_shape[] = {1, 2, static_cast<std::int64_t>(C), kDf};
    static const char* enc_in[] = {"feat_erb", "feat_spec"};
    static const char* enc_out[] = {"e0", "e1", "e2", "e3", "emb", "c0", "lsnr"};
    static const char* erb_in[] = {"emb", "e3", "e2", "e1", "e0"};
    static const char* erb_out[] = {"m"};
    static const char* df_in[] = {"emb", "c0"};
    static const char* df_out[] = {"coefs"};

    std::size_t done = 0;
    while (done < T) {
        const std::size_t ws = done == 0 ? 0 : done - kLeftContext;
        const std::size_t keep_end = std::min(T, ws + C - kRightContext);
        // Fill the chunk (frames past the end stay zero).
        std::fill(p.in_erb.begin(), p.in_erb.end(), 0.0f);
        std::fill(p.in_spec.begin(), p.in_spec.end(), 0.0f);
        for (std::size_t i = 0; i < C && ws + i < T; ++i) {
            std::copy_n(&p.feat_erb[(ws + i) * kErb], kErb, &p.in_erb[i * kErb]);
            for (std::size_t f = 0; f < kDf; ++f) {
                const cfloat v = p.feat_spec[(ws + i) * kDf + f];
                p.in_spec[i * kDf + f] = v.real();
                p.in_spec[C * kDf + i * kDf + f] = v.imag();
            }
        }
        Ort::Value inputs[] = {
            Ort::Value::CreateTensor<float>(p.mem, p.in_erb.data(), p.in_erb.size(), erb_shape, 4),
            Ort::Value::CreateTensor<float>(p.mem, p.in_spec.data(), p.in_spec.size(), spec_shape, 4)};
        auto e = p.enc->Run(Ort::RunOptions{nullptr}, enc_in, inputs, 2, enc_out, 7);
        // e: 0 e0, 1 e1, 2 e2, 3 e3, 4 emb, 5 c0, 6 lsnr
        Ort::Value erb_args[] = {std::move(e[4]), std::move(e[3]), std::move(e[2]), std::move(e[1]), std::move(e[0])};
        auto m = p.erb_dec->Run(Ort::RunOptions{nullptr}, erb_in, erb_args, 5, erb_out, 1);
        Ort::Value df_args[] = {std::move(erb_args[0]), std::move(e[5])};
        auto c = p.df_dec->Run(Ort::RunOptions{nullptr}, df_in, df_args, 2, df_out, 1);

        const float* mg = m[0].GetTensorData<float>();  // [1,1,C,32]
        const float* cf = c[0].GetTensorData<float>();  // [1,C,96,10]
        for (std::size_t t = done; t < keep_end; ++t) {
            const std::size_t i = t - ws;
            std::copy_n(mg + i * kErb, kErb, &p.gains[t * kErb]);
            std::copy_n(cf + i * kDf * kOrder * 2, kDf * kOrder * 2, &p.coefs[t * kDf * kOrder * 2]);
        }
        done = keep_end;
    }
}

bool DeepFilter::enhance(const float* x, std::size_t n, std::vector<float>& y, std::string* error) {
    auto& p = *p_;
    y.assign(x, x + n);
    if (n == 0) return true;
    try {
        // libDF pads the input with one FFT length so the last samples get a full frame.
        const std::size_t T = (n + kFft) / kHop;
        p.spec.resize(T * kBins);
        p.out.resize(T * kBins);
        p.feat_erb.resize(T * kErb);
        p.feat_spec.resize(T * kDf);
        p.gains.resize(T * kErb);
        p.coefs.resize(T * kDf * kOrder * 2);

        // 1. STFT (analysis memory = previous hop) and features with running normalisation.
        std::array<float, kErb> mean_state{};
        std::array<float, kDf> unit_state{};
        for (int b = 0; b < kErb; ++b) mean_state[static_cast<std::size_t>(b)] = -60.0f + b * (-30.0f / (kErb - 1));
        for (int f = 0; f < kDf; ++f) unit_state[static_cast<std::size_t>(f)] = 0.001f + f * (-0.0009f / (kDf - 1));
        auto sample = [&](std::size_t i) -> float { return i < n ? x[i] : 0.0f; };
        for (std::size_t t = 0; t < T; ++t) {
            for (std::size_t i = 0; i < kFft; ++i) {
                // frame t covers [t*hop - hop, t*hop + hop)
                const std::ptrdiff_t s = static_cast<std::ptrdiff_t>(t * kHop) - kHop + static_cast<std::ptrdiff_t>(i);
                p.frame[i] = (s < 0 ? 0.0f : sample(static_cast<std::size_t>(s))) * p.window[i];
            }
            cfloat* sp = &p.spec[t * kBins];
            p.fft.rfft(p.frame.data(), sp);
            for (std::size_t k = 0; k < kBins; ++k) sp[k] *= 1.0f / kFft;

            std::size_t bin = 0;
            for (std::size_t b = 0; b < kErb; ++b) {
                const int w = p.erb[b];
                float acc = 0.0f;
                for (int j = 0; j < w; ++j, ++bin) acc += std::norm(sp[bin]);
                const float db = 10.0f * std::log10(acc / static_cast<float>(w) + 1e-10f);
                mean_state[b] = db * (1.0f - kAlpha) + mean_state[b] * kAlpha;
                p.feat_erb[t * kErb + b] = (db - mean_state[b]) / 40.0f;
            }
            for (std::size_t f = 0; f < kDf; ++f) {
                unit_state[f] = std::abs(sp[f]) * (1.0f - kAlpha) + unit_state[f] * kAlpha;
                p.feat_spec[t * kDf + f] = sp[f] / std::sqrt(unit_state[f]);
            }
        }

        // 2. Networks.
        run_networks(T);

        // 3. Apply gains (all bins) and the deep filter (lowest 96 bins). Network output for
        //    frame t + 2 belongs to spectrum frame t (the model looks 2 frames ahead).
        for (std::size_t t = 0; t < T; ++t) {
            const std::size_t r = t + kConvLookahead;
            const cfloat* sp = &p.spec[t * kBins];
            cfloat* o = &p.out[t * kBins];
            for (std::size_t k = kDf; k < kBins; ++k)
                o[k] = r < T ? sp[k] * p.gains[r * kErb + static_cast<std::size_t>(p.band_of[k])] : cfloat{};
            for (std::size_t f = 0; f < kDf; ++f) {
                cfloat acc{};
                if (r < T) {
                    const float* c = &p.coefs[(r * kDf + f) * kOrder * 2];
                    for (int k = 0; k < kOrder; ++k) {
                        const std::ptrdiff_t src = static_cast<std::ptrdiff_t>(t) - (kOrder - 1 - kDfLookahead) + k;
                        if (src < 0 || src >= static_cast<std::ptrdiff_t>(T)) continue;
                        acc += p.spec[static_cast<std::size_t>(src) * kBins + f] * cfloat{c[2 * k], c[2 * k + 1]};
                    }
                }
                o[f] = acc;
            }
            if (atten_lim_ > 0.0f)
                for (std::size_t k = 0; k < kBins; ++k) o[k] = o[k] * (1.0f - atten_lim_) + sp[k] * atten_lim_;
        }

        // 4. ISTFT with overlap-add. libDF's STFT delays by fft - hop samples; drop them.
        std::vector<float> overlap(kHop, 0.0f);
        const std::size_t delay = kFft - kHop;
        for (std::size_t t = 0; t < T; ++t) {
            p.fft.irfft(&p.out[t * kBins], p.time_buf.data());
            for (std::size_t i = 0; i < kFft; ++i) p.time_buf[i] *= p.window[i];
            for (std::size_t i = 0; i < kHop; ++i) {
                const std::size_t pos = t * kHop + i;  // position in the delayed output
                const float v = p.time_buf[i] + overlap[i];
                if (pos >= delay && pos - delay < n) y[pos - delay] = v;
                overlap[i] = p.time_buf[kHop + i];
            }
        }
        return true;
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        y.assign(x, x + n);
        return false;
    }
}

// ---------------------------------------------------------------------------------------------

Denoiser16k::Denoiser16k(std::unique_ptr<DeepFilter> df) : df_(std::move(df)) {
    // Measure the up+down resampling delay once with an impulse.
    Resampler up(16000, DeepFilter::kRate), down(DeepFilter::kRate, 16000);
    std::vector<float> imp(2000, 0.0f), a(up.max_output(imp.size())), b;
    imp[100] = 1.0f;
    a.resize(up.process(imp.data(), imp.size(), a.data()));
    b.resize(down.max_output(a.size()));
    b.resize(down.process(a.data(), a.size(), b.data()));
    const auto peak = std::max_element(b.begin(), b.end(), [](float l, float r) { return std::abs(l) < std::abs(r); });
    delay_ = static_cast<std::size_t>(std::distance(b.begin(), peak)) - 100;
}

bool Denoiser16k::process(std::vector<float>& samples, std::string* error) {
    if (samples.empty()) return true;
    Resampler up(16000, DeepFilter::kRate, 16000), down(DeepFilter::kRate, 16000, 48000);
    const std::size_t n = samples.size();
    samples.resize(n + delay_ + 32, 0.0f);  // flush the filters
    up_.resize(up.max_output(samples.size()));
    up_.resize(up.process(samples.data(), samples.size(), up_.data()));
    samples.resize(n);
    if (!df_->enhance(up_.data(), up_.size(), enh_, error)) return false;
    down_.resize(down.max_output(enh_.size()));
    down_.resize(down.process(enh_.data(), enh_.size(), down_.data()));
    for (std::size_t i = 0; i < n; ++i) samples[i] = i + delay_ < down_.size() ? down_[i + delay_] : 0.0f;
    return true;
}

}  // namespace th::audio
