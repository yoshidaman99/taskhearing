#include "audio/echo_guard.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "audio/vad.h"  // kSampleRate

namespace th::audio {

namespace {

constexpr int kHop = kSampleRate / 100;  // 10 ms
constexpr double kFrameSeconds = 0.01;

// RMS per 10 ms frame, then a 3-frame moving average (room reverb smears the echo by tens of ms).
std::vector<float> envelope(const float* x, std::size_t n) {
    std::vector<float> e(n / kHop);
    for (std::size_t f = 0; f < e.size(); ++f) {
        double s = 0;
        for (int i = 0; i < kHop; ++i) s += static_cast<double>(x[f * kHop + i]) * x[f * kHop + i];
        e[f] = static_cast<float>(std::sqrt(s / kHop));
    }
    return e;
}

void smooth(std::vector<float>& e) {
    if (e.size() < 3) return;
    std::vector<float> o(e.size());
    for (std::size_t i = 0; i < e.size(); ++i) {
        const std::size_t a = i ? i - 1 : 0, b = std::min(i + 1, e.size() - 1);
        o[i] = (e[a] + e[i] + e[b]) / 3.0f;
    }
    e.swap(o);
}

double pearson(const float* a, const float* b, std::size_t n) {
    double ma = 0, mb = 0;
    for (std::size_t i = 0; i < n; ++i) ma += a[i], mb += b[i];
    ma /= static_cast<double>(n);
    mb /= static_cast<double>(n);
    double sab = 0, saa = 0, sbb = 0;
    for (std::size_t i = 0; i < n; ++i) {
        const double da = a[i] - ma, db = b[i] - mb;
        sab += da * db;
        saa += da * da;
        sbb += db * db;
    }
    return (saa <= 1e-12 || sbb <= 1e-12) ? 0.0 : sab / std::sqrt(saa * sbb);
}

}  // namespace

EchoGuard::EchoGuard(EchoGuardConfig cfg) : cfg_(cfg) {}

void EchoGuard::reset() {
    std::lock_guard lock(mu_);
    env_.clear();
    env_end_time_ = 0;
    partial_sum_ = 0;
    partial_n_ = 0;
}

std::size_t EchoGuard::frames() const {
    std::lock_guard lock(mu_);
    return env_.size();
}

void EchoGuard::add_reference(const float* x, std::size_t n, double end_time) {
    std::lock_guard lock(mu_);
    for (std::size_t i = 0; i < n; ++i) {
        partial_sum_ += x[i] * x[i];
        if (++partial_n_ == kHop) {
            env_.push_back(std::sqrt(partial_sum_ / kHop));
            partial_sum_ = 0;
            partial_n_ = 0;
        }
    }
    // The last complete frame ends where the leftover partial frame begins.
    env_end_time_ = end_time - static_cast<double>(partial_n_) / kSampleRate;
    const auto keep = static_cast<std::size_t>(cfg_.keep_seconds / kFrameSeconds);
    while (env_.size() > keep) env_.pop_front();
}

EchoVerdict EchoGuard::check(const float* x, std::size_t n, double end_time) const {
    EchoVerdict v;
    std::vector<float> m = envelope(x, n);
    if (m.size() < 20) return v;  // under 200 ms: too short to judge
    smooth(m);

    std::vector<float> r;
    double r_end = 0;
    {
        std::lock_guard lock(mu_);
        r.assign(env_.begin(), env_.end());
        r_end = env_end_time_;
    }
    if (r.empty()) return v;
    smooth(r);
    // Before the first reference frame (listening had just started) the speakers' history counts
    // as silence, so a mic segment at the very start can still be matched at a positive delay.
    const auto pad = static_cast<std::size_t>(cfg_.max_lag_ms / 10) + m.size();
    r.insert(r.begin(), pad, 0.0f);

    // Reference frame index whose start lines up with the segment's first frame at lag 0.
    const double seg_start = end_time - m.size() * kFrameSeconds;
    const double r_start = r_end - r.size() * kFrameSeconds;  // r includes the padding
    const long base = std::lround((seg_start - r_start) / kFrameSeconds);
    double best = -2;
    long best_lag = 0;
    for (long lag = cfg_.min_lag_ms / 10; lag <= cfg_.max_lag_ms / 10; ++lag) {
        const long at = base - lag;  // the mic hears it `lag` later than the speakers played it
        if (at < 0 || at + static_cast<long>(m.size()) > static_cast<long>(r.size())) continue;
        const double c = pearson(m.data(), r.data() + at, m.size());
        if (c > best) {
            best = c;
            best_lag = lag;
        }
    }
    if (best < -1) return v;  // no overlap with the reference at all
    const long at = base - best_lag;
    double s = 0;
    for (std::size_t i = 0; i < m.size(); ++i) s += static_cast<double>(r[at + i]) * r[at + i];
    v.reference_level = static_cast<float>(std::sqrt(s / static_cast<double>(m.size())));
    v.correlation = static_cast<float>(best);
    v.lag_ms = static_cast<int>(best_lag * 10);
    v.echo = v.reference_level >= cfg_.min_reference && v.correlation >= cfg_.threshold;
    return v;
}

}  // namespace th::audio
