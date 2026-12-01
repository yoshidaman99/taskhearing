#pragma once
// Face models on the CPU (ONNX Runtime): YuNet finds the face (OpenCV Zoo, MIT), Face Mesh V2
// finds 478 points on it (MediaPipe, Apache-2.0). Files in models\vision.

#include <array>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "vision/attention.h"
#include "vision/camera.h"

namespace Ort { struct Session; }

namespace th::vision {

struct FaceBox {
    float x = 0, y = 0, w = 0, h = 0;   // frame pixels
    float score = 0;
};

class FaceFinder {
public:
    // Loads both models from `dir` (models\vision). ok() false + note() if either is missing.
    explicit FaceFinder(const std::filesystem::path& dir);
    ~FaceFinder();
    bool ok() const { return det_ && mesh_; }
    const std::string& note() const { return note_; }

    std::optional<FaceBox> detect(const Frame& f);                 // the most confident face
    // 478 x (x, y, z) in frame pixels, or empty when the crop holds no face.
    std::vector<float> landmarks(const Frame& f, const FaceBox& box);
    // Both steps, then the features. nullopt = no face (you left, or the camera can't see you).
    std::optional<Features> look(const Frame& f);

private:
    std::unique_ptr<Ort::Session> det_, mesh_;
    std::string note_;
    std::vector<float> in_;   // reused input buffer
};

std::filesystem::path vision_dir();   // models\vision if both files are there, else ""

}  // namespace th::vision
