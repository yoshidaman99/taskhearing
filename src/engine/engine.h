#pragma once
// The GPU engine: Whisper + Qwen preloaded in one process on one CUDA context, a GPU scheduler,
// the 4 GB VRAM budget and a watchdog.
//
// Profiles (PLAN.md 2.3):
//   Max  = Whisper turbo q5 + Qwen3.5-4B IQ4_XS   (~3.4 GB measured in Phase 0)
//   Safe = Whisper turbo q5 + Qwen3-1.7B Q5_K_M   (~2.6 GB)
// Auto picks Max only if it stays under the cap AND leaves at least 400 MB of the card free for
// Windows and other apps; otherwise Safe, and it says why.

#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <thread>

#include "engine/asr_whisper.h"
#include "engine/gpu_scheduler.h"
#include "engine/llm_qwen.h"
#include "engine/vram.h"

namespace th::engine {

enum class Profile { Auto, Max, Safe, AsrOnly };

struct EngineConfig {
    std::filesystem::path models_dir;      // contains the model folders listed in engine.cpp
    std::filesystem::path slang_file;      // optional Whisper hint list
    // LoRA file for a slot ("laya", "tasks") on the chosen base model; empty path = no adapter.
    // Laya's registry decides (it only returns adapters trained on this exact base).
    std::function<std::filesystem::path(const std::string& slot, const std::filesystem::path& base_model)> adapter_for;
    std::filesystem::path log_file;        // llama/whisper library log (empty = discard)
    Profile profile = Profile::Auto;
    double vram_cap_mb = 4096;
    double windows_headroom_mb = 400;
    int llm_ctx = 4096;
    bool load_whisper = true;              // false: language model only (th_laya)
};

struct EngineStatus {
    std::string profile;          // "Max", "Safe", "ASR only"
    std::string why;              // reason for the profile choice
    double whisper_mb = 0, llm_mb = 0, total_mb = 0;  // measured at load (this process)
    double load_s = 0;
    std::filesystem::path llm_model;      // empty in ASR-only mode
};

class Engine {
public:
    using Log = std::function<void(const std::string&)>;

    Engine() = default;
    ~Engine();
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    // Loads and warms up every model. Progress lines go to `log`.
    bool start(const EngineConfig& cfg, const Log& log, std::string& error);
    const EngineStatus& status() const { return status_; }

    GpuScheduler& scheduler() { return *sched_; }
    Whisper& whisper() { return whisper_; }
    Llm* llm() { return llm_ ? llm_.get() : nullptr; }  // null in ASR-only mode
    VramMeter& vram() { return vram_; }

    // Watchdog: every period, calls `on_tick` with "GPU 3.4 / 4.0 GB"-style text and whether this
    // process is over the cap.
    void start_watchdog(std::function<void(const std::string&, bool over)> on_tick, int period_ms = 5000);

private:
    EngineConfig cfg_;
    EngineStatus status_;
    VramMeter vram_;
    Whisper whisper_;
    std::unique_ptr<Llm> llm_;
    std::unique_ptr<GpuScheduler> sched_;
    std::atomic<bool> stop_{false};
    std::thread watchdog_;
};

}  // namespace th::engine
