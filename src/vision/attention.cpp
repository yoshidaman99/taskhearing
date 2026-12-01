#include "vision/attention.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace th::vision {

namespace {

struct P {
    float x, y;
};
P pt(const float* xyz, int i) { return {xyz[i * 3], xyz[i * 3 + 1]}; }
float dist(P a, P b) { return std::hypot(a.x - b.x, a.y - b.y); }

// Where `p` sits along a -> b, as -0.5..0.5 (0 = halfway).
float along(P a, P b, P p) {
    const float dx = b.x - a.x, dy = b.y - a.y, len2 = dx * dx + dy * dy;
    if (len2 < 1e-6f) return 0;
    return ((p.x - a.x) * dx + (p.y - a.y) * dy) / len2 - 0.5f;
}

float percentile(std::vector<float> v, double q) {
    if (v.empty()) return 0;
    std::sort(v.begin(), v.end());
    const double pos = q * (v.size() - 1);
    const auto i = static_cast<std::size_t>(pos);
    const double f = pos - i;
    return i + 1 < v.size() ? static_cast<float>(v[i] * (1 - f) + v[i + 1] * f) : v[i];
}

}  // namespace

std::optional<Features> features_from_mesh(const float* xyz) {
    // Face Mesh indices: face edges 234 / 454, forehead 10, chin 152, nose tip 1;
    // eye corners 33-133 (one eye) and 362-263 (the other), lids 159/145 and 386/374,
    // irises 468 and 473.
    const P left = pt(xyz, 234), right = pt(xyz, 454), top = pt(xyz, 10), chin = pt(xyz, 152), nose = pt(xyz, 1);
    const float face_w = dist(left, right), face_h = dist(top, chin);
    if (face_w < 4 || face_h < 4) return std::nullopt;
    Features f;
    f.yaw = along(left, right, nose);
    const P e1a = pt(xyz, 33), e1b = pt(xyz, 133), e2a = pt(xyz, 362), e2b = pt(xyz, 263);
    const P eyes{(e1a.x + e1b.x + e2a.x + e2b.x) / 4, (e1a.y + e1b.y + e2a.y + e2b.y) / 4};
    f.pitch = (nose.y - eyes.y) / face_h;
    const P i1 = pt(xyz, 468), i2 = pt(xyz, 473);
    f.iris_x = (along(e1a, e1b, i1) + along(e2a, e2b, i2)) / 2;
    const P l1t = pt(xyz, 159), l1b = pt(xyz, 145), l2t = pt(xyz, 386), l2b = pt(xyz, 374);
    f.iris_y = (along(l1t, l1b, i1) + along(l2t, l2b, i2)) / 2;
    const float w1 = dist(e1a, e1b), w2 = dist(e2a, e2b);
    f.open = (w1 > 0 && w2 > 0) ? (dist(l1t, l1b) / w1 + dist(l2t, l2b) / w2) / 2 : 0;
    return f;
}

float GazeModel::distance(const Features& f) const {
    const auto v = f.v();
    double s = 0;
    for (int i = 0; i < 4; ++i) {
        const double z = (v[i] - mu[i]) / std::max(sd[i], 1e-3f);
        s += z * z;
    }
    return static_cast<float>(std::sqrt(s / 4));
}

bool GazeModel::looking(const Features& f) const { return f.open >= 0.09f && distance(f) <= threshold; }

std::string GazeModel::to_string() const {
    char b[256];
    std::snprintf(b, sizeof b, "v1 %.4f %.4f %.4f %.4f %.4f %.4f %.4f %.4f %.4f %d %d %d %.3f", mu[0], mu[1], mu[2], mu[3], sd[0], sd[1],
                  sd[2], sd[3], threshold, trained ? 1 : 0, look_samples, away_samples, accuracy);
    return b;
}

std::optional<GazeModel> GazeModel::from_string(const std::string& s) {
    std::istringstream in(s);
    std::string tag;
    GazeModel m;
    int tr = 0;
    in >> tag;
    if (tag != "v1") return std::nullopt;
    for (auto& x : m.mu) in >> x;
    for (auto& x : m.sd) in >> x;
    in >> m.threshold >> tr >> m.look_samples >> m.away_samples >> m.accuracy;
    if (in.fail()) return std::nullopt;
    m.trained = tr != 0;
    return m;
}

std::optional<GazeModel> fit(const std::vector<Features>& look, const std::vector<Features>& away, std::string& note) {
    if (look.size() < 15) {
        note = "Not enough of your face was seen while you looked at the dots. Check the camera can see you and try again.";
        return std::nullopt;
    }
    GazeModel m;
    m.trained = true;
    m.look_samples = static_cast<int>(look.size());
    m.away_samples = static_cast<int>(away.size());
    // Floors: a very still calibration would otherwise make the tiniest move count as "away".
    const std::array<float, 4> floor{0.035f, 0.025f, 0.04f, 0.06f};
    for (int i = 0; i < 4; ++i) {
        double s = 0, s2 = 0;
        for (const auto& f : look) s += f.v()[i];
        const double mean = s / look.size();
        for (const auto& f : look) s2 += (f.v()[i] - mean) * (f.v()[i] - mean);
        m.mu[i] = static_cast<float>(mean);
        m.sd[i] = std::max(floor[i], static_cast<float>(std::sqrt(s2 / look.size())));
    }
    std::vector<float> dl, da;
    for (const auto& f : look) dl.push_back(m.distance(f));
    for (const auto& f : away)
        if (f.open >= 0.09f) da.push_back(m.distance(f));   // closed eyes are "away" anyway

    // Threshold: the one that best separates the two (balanced accuracy), never below the 90th
    // percentile of your looking samples so normal movement stays "looking".
    const float minimum = std::max(1.2f, percentile(dl, 0.90) * 1.1f);
    float best_t = std::max(minimum, percentile(dl, 0.98) * 1.3f), best_acc = -1;
    if (!da.empty()) {
        std::vector<float> cand = dl;
        cand.insert(cand.end(), da.begin(), da.end());
        cand.push_back(minimum);
        for (float t : cand) {
            if (t < minimum) continue;
            int tl = 0, ta = 0;
            for (float d : dl) tl += d <= t;
            for (float d : da) ta += d > t;
            const float acc = 0.5f * tl / dl.size() + 0.5f * ta / da.size();
            if (acc > best_acc + 1e-6f) {
                best_acc = acc;
                best_t = t;
            }
        }
        // Put it halfway to the next away sample above it, for a margin.
        float next = 1e9f;
        for (float d : da)
            if (d > best_t) next = std::min(next, d);
        if (next < 1e9f) best_t = (best_t + next) / 2;
    }
    m.threshold = best_t;
    int ok = 0, total = 0;
    for (const auto& f : look) ok += m.looking(f), ++total;
    for (const auto& f : away) ok += !m.looking(f), ++total;
    m.accuracy = total ? static_cast<float>(ok) / total : 0;
    char b[200];
    if (away.empty())
        std::snprintf(b, sizeof b, "Trained on %d looks at the screen. No look-away samples, so it uses a safe margin.", m.look_samples);
    else
        std::snprintf(b, sizeof b, "Trained: it tells looking from looking away %d%% of the time on your samples.",
                      static_cast<int>(m.accuracy * 100 + 0.5f));
    note = b;
    return m;
}

Tracker::Event Tracker::update(double t, bool looking) {
    if (looking) {
        last_look_ = t;
        if (back_since_ < 0) back_since_ = t;
        // Looked back long enough to end the away spell.
        if (away_since_ >= 0 && t - back_since_ >= debounce_s) away_since_ = -1;
        if (alert_ && t - back_since_ >= back_s) {
            alert_ = false;
            return Event::Clear;
        }
    } else {
        last_away_ = t;
        if (away_since_ < 0) away_since_ = t;
        // Looked away long enough to end the looking spell (a blink doesn't).
        if (back_since_ >= 0 && t - away_since_ >= debounce_s) back_since_ = -1;
        if (!alert_ && t - away_since_ >= grace_s) {
            alert_ = true;
            back_since_ = -1;
            return Event::Alert;
        }
    }
    return Event::None;
}

void Tracker::reset() {
    alert_ = false;
    away_since_ = back_since_ = last_look_ = last_away_ = -1;
}

}  // namespace th::vision
