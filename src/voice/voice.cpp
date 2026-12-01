#include "voice/voice.h"

#include <array>
#include <cfloat>
#include <cmath>
#include <numbers>

#include "audio/fft.h"
#include "audio/model_paths.h"
#include "audio/onnx_session.h"

namespace th::voice {

namespace {

constexpr int kRate = 16000;
constexpr int kFrame = 400;    // 25 ms
constexpr int kShift = 160;    // 10 ms
constexpr int kFft = 512;
constexpr int kBins = 80;
constexpr float kLowHz = 20.0f;
constexpr float kPreemph = 0.97f;

float mel(float hz) { return 1127.0f * std::log(1.0f + hz / 700.0f); }

// Triangular mel filters over the first kFft/2 FFT bins (Kaldi leaves out the Nyquist bin).
const std::vector<std::array<float, kFft / 2>>& mel_banks() {
    static const auto banks = [] {
        std::vector<std::array<float, kFft / 2>> b(kBins);
        const float lo = mel(kLowHz), hi = mel(kRate / 2.0f);
        const float delta = (hi - lo) / (kBins + 1);
        for (int m = 0; m < kBins; ++m) {
            const float left = lo + m * delta, centre = left + delta, right = centre + delta;
            for (int i = 0; i < kFft / 2; ++i) {
                const float f = mel(static_cast<float>(i) * kRate / kFft);
                float w = 0;
                if (f > left && f < right) w = f <= centre ? (f - left) / (centre - left) : (right - f) / (right - centre);
                b[m][i] = w;
            }
        }
        return b;
    }();
    return banks;
}

const std::array<float, kFrame>& povey() {
    static const auto w = [] {
        std::array<float, kFrame> a{};
        for (int i = 0; i < kFrame; ++i)
            a[i] = static_cast<float>(std::pow(0.5 - 0.5 * std::cos(2 * std::numbers::pi * i / (kFrame - 1)), 0.85));
        return a;
    }();
    return w;
}

}  // namespace

std::vector<std::vector<float>> fbank(const float* samples, std::size_t n) {
    std::vector<std::vector<float>> out;
    if (n < static_cast<std::size_t>(kFrame)) return out;
    const std::size_t frames = 1 + (n - kFrame) / kShift;
    out.reserve(frames);
    audio::Fft fft(kFft);
    std::vector<float> buf(kFft);
    std::vector<audio::cfloat> spec(kFft / 2 + 1);
    const auto& banks = mel_banks();
    const auto& win = povey();
    for (std::size_t f = 0; f < frames; ++f) {
        const float* x = samples + f * kShift;
        double mean = 0;
        for (int i = 0; i < kFrame; ++i) mean += x[i] * 32768.0;
        mean /= kFrame;
        std::array<float, kFrame> fr{};
        for (int i = 0; i < kFrame; ++i) fr[i] = static_cast<float>(x[i] * 32768.0 - mean);
        for (int i = kFrame - 1; i > 0; --i) fr[i] -= kPreemph * fr[i - 1];
        fr[0] -= kPreemph * fr[0];
        std::fill(buf.begin(), buf.end(), 0.0f);
        for (int i = 0; i < kFrame; ++i) buf[i] = fr[i] * win[i];
        fft.rfft(buf.data(), spec.data());
        std::vector<float> row(kBins);
        for (int m = 0; m < kBins; ++m) {
            double e = 0;
            for (int i = 0; i < kFft / 2; ++i)
                if (banks[m][i] > 0) e += banks[m][i] * std::norm(spec[i]);
            row[m] = static_cast<float>(std::log(std::max(e, static_cast<double>(FLT_EPSILON))));
        }
        out.push_back(std::move(row));
    }
    // Mean subtraction per dimension over the segment (no variance step).
    std::vector<double> avg(kBins, 0.0);
    for (const auto& r : out)
        for (int m = 0; m < kBins; ++m) avg[m] += r[m];
    for (auto& a : avg) a /= static_cast<double>(out.size());
    for (auto& r : out)
        for (int m = 0; m < kBins; ++m) r[m] -= static_cast<float>(avg[m]);
    return out;
}

void normalize(std::vector<float>& v) {
    double s = 0;
    for (float x : v) s += static_cast<double>(x) * x;
    if (s <= 0) return;
    const float k = static_cast<float>(1.0 / std::sqrt(s));
    for (float& x : v) x *= k;
}

float cosine(const std::vector<float>& a, const std::vector<float>& b) {
    if (a.empty() || a.size() != b.size()) return 0;
    double ab = 0, aa = 0, bb = 0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        ab += static_cast<double>(a[i]) * b[i];
        aa += static_cast<double>(a[i]) * a[i];
        bb += static_cast<double>(b[i]) * b[i];
    }
    return aa > 0 && bb > 0 ? static_cast<float>(ab / std::sqrt(aa * bb)) : 0.0f;
}

Match best_match(const std::vector<Known>& people, const std::vector<float>& e, float threshold) {
    Match best;
    for (const auto& p : people) {
        const float s = cosine(p.voice, e);
        if (s >= threshold && s > best.score) best = {p.id, s};
    }
    return best;
}

int Clusters::assign(const std::vector<float>& e, float threshold) {
    int best = -1;
    float best_score = threshold;
    for (std::size_t i = 0; i < centres_.size(); ++i) {
        const float s = cosine(centres_[i], e);
        if (s >= best_score) {
            best_score = s;
            best = static_cast<int>(i);
        }
    }
    if (best < 0) {
        centres_.push_back(e);
        return static_cast<int>(centres_.size());
    }
    auto& c = centres_[best];
    if (c.size() == e.size())
        for (std::size_t i = 0; i < e.size(); ++i) c[i] += e[i];
    return best + 1;
}

Embedder::Embedder(const std::filesystem::path& model) {
    if (model.empty() || !std::filesystem::exists(model)) {
        note_ = "voice model not installed";
        return;
    }
    try {
        session_ = audio::make_session(model, audio::Device::Cpu, 2, note_);
    } catch (const std::exception& ex) {
        note_ = ex.what();
        session_.reset();
    }
}

Embedder::~Embedder() = default;

std::vector<float> Embedder::embed(const float* samples, std::size_t n) {
    if (!session_ || n < static_cast<std::size_t>(kMinSeconds * kRate)) return {};
    const auto feats = fbank(samples, n);
    if (feats.empty()) return {};
    std::vector<float> flat;
    flat.reserve(feats.size() * kBins);
    for (const auto& r : feats) flat.insert(flat.end(), r.begin(), r.end());
    const std::array<std::int64_t, 3> shape{1, static_cast<std::int64_t>(feats.size()), kBins};
    try {
        auto mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        Ort::Value in = Ort::Value::CreateTensor<float>(mem, flat.data(), flat.size(), shape.data(), shape.size());
        const char* in_names[] = {"feats"};
        const char* out_names[] = {"embs"};
        auto out = session_->Run(Ort::RunOptions{nullptr}, in_names, &in, 1, out_names, 1);
        const auto count = out[0].GetTensorTypeAndShapeInfo().GetElementCount();
        const float* p = out[0].GetTensorData<float>();
        std::vector<float> e(p, p + count);
        normalize(e);
        return e;
    } catch (const std::exception&) {
        return {};
    }
}

std::filesystem::path model_path() {
    const char* name = "wespeaker_en_voxceleb_resnet34_LM.onnx";
    for (const auto& dir : {audio::find_model_dir() / "speaker", audio::install_root() / "models" / "speaker"}) {
        std::error_code ec;
        if (std::filesystem::exists(dir / name, ec)) return dir / name;
    }
    return {};
}

}  // namespace th::voice
