// Voice recognition tests (CPU): fbank shape and normalisation, cosine, matching a named voice,
// grouping unnamed voices, and (if the model is installed) the embedding itself.

#include <windows.h>

#include <cmath>
#include <cstdio>
#include <numbers>
#include <random>
#include <vector>

#include "vision/face.h"
#include "voice/voice.h"

using namespace th::voice;

static int g_failures = 0, g_checks = 0;
#define CHECK(cond, ...)                                                  \
    do {                                                                  \
        ++g_checks;                                                       \
        if (!(cond)) {                                                    \
            ++g_failures;                                                 \
            std::printf("  FAIL %s:%d  %s  ", __FILE__, __LINE__, #cond); \
            std::printf(__VA_ARGS__);                                     \
            std::printf("\n");                                            \
        }                                                                 \
    } while (0)

// A buzzy "voice": a few harmonics of f0 with a little noise.
static std::vector<float> voice_like(double f0, double seconds, unsigned seed) {
    std::mt19937 rng(seed);
    std::normal_distribution<float> noise(0.0f, 0.01f);
    std::vector<float> x(static_cast<std::size_t>(seconds * 16000));
    for (std::size_t i = 0; i < x.size(); ++i) {
        const double t = i / 16000.0;
        double v = 0;
        for (int h = 1; h <= 6; ++h) v += std::sin(2 * std::numbers::pi * f0 * h * t) / h;
        x[i] = static_cast<float>(0.2 * v) + noise(rng);
    }
    return x;
}

static void test_fbank() {
    std::printf("fbank\n");
    const auto x = voice_like(140, 1.0, 1);
    const auto f = fbank(x.data(), x.size());
    CHECK(f.size() == 98, "%zu frames for 1 s (Kaldi snip_edges: 1 + (16000-400)/160)", f.size());
    CHECK(!f.empty() && f[0].size() == 80, "80 mel bins");
    double worst = 0;
    for (int m = 0; m < 80; ++m) {
        double s = 0;
        for (const auto& r : f) s += r[m];
        worst = std::max(worst, std::abs(s / f.size()));
    }
    CHECK(worst < 1e-3, "mean subtracted per bin (worst %.5f)", worst);
    CHECK(fbank(x.data(), 399).empty(), "under one frame: nothing");
}

static void test_matching() {
    std::printf("matching\n");
    std::vector<float> a{1, 0, 0}, b{0, 1, 0}, c{0.9f, 0.1f, 0};
    CHECK(std::abs(cosine(a, a) - 1.0f) < 1e-6, "same = 1");
    CHECK(std::abs(cosine(a, b)) < 1e-6, "orthogonal = 0");
    CHECK(cosine(a, {}) == 0, "empty = 0");
    std::vector<float> n{3, 4};
    normalize(n);
    CHECK(std::abs(n[0] - 0.6f) < 1e-6 && std::abs(n[1] - 0.8f) < 1e-6, "normalize");

    // A named voice stored as a sum of samples still matches by direction.
    const std::vector<Known> people{{7, {2.7f, 0.3f, 0}}, {9, {0, 3, 0}}};
    const Match m = best_match(people, c);
    CHECK(m.id == 7 && m.score > 0.99f, "matches Sam (%lld, %.3f)", static_cast<long long>(m.id), m.score);
    const Match none = best_match(people, {0, 0, 1});
    CHECK(none.id == 0, "a stranger matches nobody");

    Clusters cl;
    CHECK(cl.assign(a) == 1, "first voice: Speaker 1");
    CHECK(cl.assign(b) == 2, "second voice: Speaker 2");
    CHECK(cl.assign(c) == 1, "first voice again: Speaker 1");
    CHECK(cl.size() == 2, "two groups");
}

static void test_model() {
    std::printf("model\n");
    const auto path = model_path();
    if (path.empty()) {
        std::printf("  (voice model not installed; skipped)\n");
        return;
    }
    Embedder e(path);
    CHECK(e.ok(), "loads: %s", e.note().c_str());
    if (!e.ok()) return;
    const auto x = voice_like(120, 2.0, 1);
    const auto v = e.embed(x.data(), x.size());
    CHECK(v.size() == 256, "256-dim (%zu)", v.size());
    double s = 0;
    for (float f : v) s += f * f;
    CHECK(std::abs(s - 1.0) < 1e-3, "unit length (%.4f)", s);
    const auto again = e.embed(x.data(), x.size());
    CHECK(cosine(v, again) > 0.999f, "same audio, same voiceprint");
    const auto short_one = e.embed(x.data(), 8000);
    CHECK(short_one.empty(), "half a second is too short");
}

// The focus guard's face models (never the camera): they load, and a blank picture has no face.
static void test_face_models() {
    std::printf("face models\n");
    const auto dir = th::vision::vision_dir();
    if (dir.empty()) {
        std::printf("  (face models not installed; skipped)\n");
        return;
    }
    th::vision::FaceFinder ff(dir);
    CHECK(ff.ok(), "load: %s", ff.note().c_str());
    if (!ff.ok()) return;
    th::vision::Frame f;
    f.w = 640;
    f.h = 480;
    f.bgra.assign(static_cast<std::size_t>(f.w) * f.h * 4, 128);
    CHECK(!ff.detect(f), "a grey picture: no face");
    CHECK(!ff.look(f), "so nothing to look at");
    CHECK(ff.landmarks(f, {200, 120, 200, 240, 1.0f}).empty(), "Face Mesh sees no face in grey");
}

int main() {
    SetConsoleOutputCP(CP_UTF8);
    test_fbank();
    test_matching();
    test_model();
    test_face_models();
    std::printf("%d/%d checks passed\n", g_checks - g_failures, g_checks);
    return g_failures ? 1 : 0;
}
