#pragma once
// Who is speaking: voiceprints for the "Them" stream (computer audio).
//
// Model: WeSpeaker ResNet34-LM (VoxCeleb, CC BY 4.0), ONNX, run on the CPU. Input: 80-dim Kaldi
// fbank of 16 kHz audio at int16 scale (the model's normalize_samples = 0), 25 ms frames every
// 10 ms, Povey window, mean subtracted per segment. Output: a 256-dim embedding, compared by
// cosine. Everything stays on this computer; nothing here writes audio anywhere.

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace Ort { struct Session; }

namespace th::voice {

inline constexpr float kMatchScore = 0.60f;     // same person as a named voice (sherpa-onnx default)
inline constexpr float kClusterScore = 0.50f;   // same unnamed voice within a run
inline constexpr double kMinSeconds = 1.0;      // shorter speech gives unreliable voiceprints

// Kaldi-compatible log-mel filterbank. `samples` are 16 kHz floats in [-1, 1]; they are scaled to
// the int16 range first. Returns frames x 80, mean-subtracted per dimension. Empty if under 25 ms.
std::vector<std::vector<float>> fbank(const float* samples, std::size_t n);

float cosine(const std::vector<float>& a, const std::vector<float>& b);
void normalize(std::vector<float>& v);

// A named voice to match against: id and the direction of their voice (any length; normalized
// when compared).
struct Known {
    std::int64_t id = 0;
    std::vector<float> voice;
};

struct Match {
    std::int64_t id = 0;   // 0 = nobody scored kMatchScore or more
    float score = 0;
};
Match best_match(const std::vector<Known>& people, const std::vector<float>& embedding, float threshold = kMatchScore);

// Unnamed voices in one run, grouped as they arrive ("Speaker 1", "Speaker 2", ...).
class Clusters {
public:
    // The speaker number for this voice: an existing group if it scores kClusterScore or more
    // with its centre, else a new one.
    int assign(const std::vector<float>& embedding, float threshold = kClusterScore);
    void clear() { centres_.clear(); }
    std::size_t size() const { return centres_.size(); }

private:
    std::vector<std::vector<float>> centres_;   // sums of unit vectors
};

// The ONNX model. Loads lazily; empty() if the file is missing or failed to load.
class Embedder {
public:
    explicit Embedder(const std::filesystem::path& model);
    ~Embedder();
    bool ok() const { return session_ != nullptr; }
    const std::string& note() const { return note_; }
    // A unit-length voiceprint for 16 kHz speech, or empty if too short / the model isn't loaded.
    std::vector<float> embed(const float* samples, std::size_t n);

private:
    std::unique_ptr<Ort::Session> session_;
    std::string note_;
};

// The model file, if it is installed (models\speaker\...).
std::filesystem::path model_path();

}  // namespace th::voice
