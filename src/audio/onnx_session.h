#pragma once
// Shared ONNX Runtime setup for the small audio models (Silero VAD, DeepFilterNet3).
//
// Everything stays on this machine: ONNX Runtime has no telemetry in this build path and models
// load from local files only.

#include <filesystem>
#include <memory>
#include <string>

#include <onnxruntime_cxx_api.h>

namespace th::audio {

enum class Device {
    Cpu,         // best for tiny per-frame models (no GPU dispatch cost)
    IntegratedGpu,  // DirectML on the Intel iGPU, keeps the NVIDIA card free for Whisper/LLM
};

struct GpuAdapter {
    int dxgi_index = -1;  // DirectML device_id
    std::wstring name;
};

// The first integrated (Intel/AMD, non-NVIDIA) GPU, or dxgi_index -1 if there is none.
GpuAdapter find_integrated_gpu();

// One process-wide ONNX Runtime environment (must outlive every session).
Ort::Env& ort_env();

// Loads a model. On IntegratedGpu, falls back to CPU (and says so in `note`) if DirectML fails.
std::unique_ptr<Ort::Session> make_session(const std::filesystem::path& model, Device device, int cpu_threads,
                                           std::string& note);

}  // namespace th::audio
