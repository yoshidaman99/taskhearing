#include "vision/face.h"

#include <algorithm>
#include <cmath>

#include "audio/model_paths.h"
#include "audio/onnx_session.h"

namespace th::vision {

namespace {

constexpr const char* kDetFile = "face_detection_yunet_2023mar.onnx";
constexpr const char* kMeshFile = "face_landmarks.onnx";
constexpr int kDet = 640;    // YuNet input (fixed)
constexpr int kMesh = 256;   // Face Mesh input

// Bilinear sample of channel c (0 B, 1 G, 2 R) at (x, y); 0 outside the frame.
float sample(const Frame& f, float x, float y, int c) {
    if (x < 0 || y < 0 || x > f.w - 1 || y > f.h - 1) return 0;
    const int x0 = static_cast<int>(x), y0 = static_cast<int>(y);
    const int x1 = std::min(x0 + 1, f.w - 1), y1 = std::min(y0 + 1, f.h - 1);
    const float fx = x - x0, fy = y - y0;
    auto at = [&](int xx, int yy) { return static_cast<float>(f.bgra[(static_cast<std::size_t>(yy) * f.w + xx) * 4 + c]); };
    return (at(x0, y0) * (1 - fx) + at(x1, y0) * fx) * (1 - fy) + (at(x0, y1) * (1 - fx) + at(x1, y1) * fx) * fy;
}

}  // namespace

std::filesystem::path vision_dir() {
    for (const auto& dir : {audio::find_model_dir() / "vision", audio::install_root() / "models" / "vision"}) {
        std::error_code ec;
        if (std::filesystem::exists(dir / kDetFile, ec) && std::filesystem::exists(dir / kMeshFile, ec)) return dir;
    }
    return {};
}

FaceFinder::FaceFinder(const std::filesystem::path& dir) {
    if (dir.empty()) {
        note_ = "The face models are not installed (models\\vision).";
        return;
    }
    try {
        std::string n;
        det_ = audio::make_session(dir / kDetFile, audio::Device::Cpu, 1, n);
        mesh_ = audio::make_session(dir / kMeshFile, audio::Device::Cpu, 1, n);
    } catch (const std::exception& e) {
        note_ = e.what();
        det_.reset();
        mesh_.reset();
    }
}

FaceFinder::~FaceFinder() = default;

std::optional<FaceBox> FaceFinder::detect(const Frame& f) {
    if (!det_ || f.w <= 0 || f.h <= 0) return std::nullopt;
    // Scale the frame into the top-left of a 640x640 square (BGR, 0..255, planar).
    const float scale = static_cast<float>(kDet) / std::max(f.w, f.h);
    in_.assign(3 * kDet * kDet, 0.0f);
    const int sw = static_cast<int>(f.w * scale), sh = static_cast<int>(f.h * scale);
    for (int y = 0; y < sh; ++y)
        for (int x = 0; x < sw; ++x) {
            const float fx = (x + 0.5f) / scale - 0.5f, fy = (y + 0.5f) / scale - 0.5f;
            for (int c = 0; c < 3; ++c) in_[static_cast<std::size_t>(c) * kDet * kDet + y * kDet + x] = sample(f, fx, fy, c);
        }
    const std::array<std::int64_t, 4> shape{1, 3, kDet, kDet};
    try {
        auto mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        Ort::Value in = Ort::Value::CreateTensor<float>(mem, in_.data(), in_.size(), shape.data(), shape.size());
        const char* in_names[] = {"input"};
        const char* out_names[] = {"cls_8", "cls_16", "cls_32", "obj_8", "obj_16", "obj_32", "bbox_8", "bbox_16", "bbox_32"};
        auto out = det_->Run(Ort::RunOptions{nullptr}, in_names, &in, 1, out_names, 9);
        FaceBox best;
        const int strides[3] = {8, 16, 32};
        for (int k = 0; k < 3; ++k) {
            const int s = strides[k], cols = kDet / s;
            const float* cls = out[k].GetTensorData<float>();
            const float* obj = out[3 + k].GetTensorData<float>();
            const float* box = out[6 + k].GetTensorData<float>();
            const std::size_t n = out[k].GetTensorTypeAndShapeInfo().GetElementCount();
            for (std::size_t i = 0; i < n; ++i) {
                const float score = std::sqrt(std::clamp(cls[i], 0.0f, 1.0f) * std::clamp(obj[i], 0.0f, 1.0f));
                if (score <= best.score) continue;
                const int r = static_cast<int>(i) / cols, c = static_cast<int>(i) % cols;
                const float cx = (c + box[i * 4]) * s, cy = (r + box[i * 4 + 1]) * s;
                const float w = std::exp(box[i * 4 + 2]) * s, h = std::exp(box[i * 4 + 3]) * s;
                best = {(cx - w / 2) / scale, (cy - h / 2) / scale, w / scale, h / scale, score};
            }
        }
        if (best.score < 0.6f) return std::nullopt;
        return best;
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

std::vector<float> FaceFinder::landmarks(const Frame& f, const FaceBox& b) {
    if (!mesh_) return {};
    // A square around the face, 1.6 x its size (Face Mesh wants some forehead and chin).
    const float side = std::max(b.w, b.h) * 1.6f;
    const float x0 = b.x + b.w / 2 - side / 2, y0 = b.y + b.h / 2 - side / 2, k = side / kMesh;
    in_.assign(static_cast<std::size_t>(kMesh) * kMesh * 3, 0.0f);
    for (int y = 0; y < kMesh; ++y)
        for (int x = 0; x < kMesh; ++x) {
            const float fx = x0 + (x + 0.5f) * k, fy = y0 + (y + 0.5f) * k;
            float* px = &in_[(static_cast<std::size_t>(y) * kMesh + x) * 3];
            px[0] = sample(f, fx, fy, 2) / 255.0f;   // RGB, 0..1
            px[1] = sample(f, fx, fy, 1) / 255.0f;
            px[2] = sample(f, fx, fy, 0) / 255.0f;
        }
    const std::array<std::int64_t, 4> shape{1, kMesh, kMesh, 3};
    try {
        auto mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        Ort::Value in = Ort::Value::CreateTensor<float>(mem, in_.data(), in_.size(), shape.data(), shape.size());
        const char* in_names[] = {"input_12"};
        const char* out_names[] = {"Identity", "Identity_1"};
        auto out = mesh_->Run(Ort::RunOptions{nullptr}, in_names, &in, 1, out_names, 2);
        const float presence = 1.0f / (1.0f + std::exp(-out[1].GetTensorData<float>()[0]));
        if (presence < 0.5f) return {};
        const float* p = out[0].GetTensorData<float>();
        const std::size_t n = std::min<std::size_t>(out[0].GetTensorTypeAndShapeInfo().GetElementCount(), 478 * 3);
        if (n < 478 * 3) return {};
        std::vector<float> pts(478 * 3);
        for (int i = 0; i < 478; ++i) {
            pts[i * 3] = x0 + p[i * 3] * k;
            pts[i * 3 + 1] = y0 + p[i * 3 + 1] * k;
            pts[i * 3 + 2] = p[i * 3 + 2] * k;
        }
        return pts;
    } catch (const std::exception&) {
        return {};
    }
}

std::optional<Features> FaceFinder::look(const Frame& f) {
    const auto box = detect(f);
    if (!box) return std::nullopt;
    const auto pts = landmarks(f, *box);
    if (pts.empty()) return std::nullopt;
    return features_from_mesh(pts.data());
}

}  // namespace th::vision
