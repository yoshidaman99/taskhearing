#include "engine/engine.h"

#include <ggml-backend.h>
#include <llama.h>
#include <whisper.h>

#include <chrono>
#include <cstdio>
#include <fstream>

namespace th::engine {

namespace {

struct ModelSpec {
    const char* name;
    const char* rel_path;
    double est_mb;  // VRAM incl. context/buffers, from the Phase 0 measurements
    bool thinking;
};

const ModelSpec kWhisper{"Whisper large-v3-turbo q5_0", "whisper-turbo-q5/ggml-large-v3-turbo-q5_0.bin", 900, false};
const ModelSpec kQwenMax{"Qwen3.5-4B IQ4_XS", "qwen3.5-4b/Qwen3.5-4B-IQ4_XS.gguf", 2500, true};
const ModelSpec kQwenSafe{"Qwen3-1.7B Q5_K_M", "qwen3-1.7b/Qwen3-1.7B-Q5_K_M.gguf", 1700, true};
constexpr double kGpuContextMb = 300;  // CUDA context; Vulkan's is smaller, so this is safe for both
// Setup installs one of two GPU engines (same API, so the app runs on either): CUDA for NVIDIA
// RTX/GTX 16 with driver 580+, Vulkan for everything else. Which one is here shows in the log.
constexpr const char* kNoGpu =
    "No GPU found for the AI models. NVIDIA needs driver 580 or newer; AMD and Intel need a current "
    "graphics driver. If you changed graphics cards, run TaskHearing Setup again.";

// Library logs go to a file (they are very chatty); only errors reach the console.
std::FILE* g_log = nullptr;
void ggml_log(ggml_log_level level, const char* text, void*) {
    if (g_log) {
        std::fputs(text, g_log);
        std::fflush(g_log);
    }
    if (level == GGML_LOG_LEVEL_ERROR) std::fputs(text, stderr);
}

std::string fmt(const char* f, double a, double b = 0, double c = 0) {
    char buf[256];
    std::snprintf(buf, sizeof(buf), f, a, b, c);
    return buf;
}

}  // namespace

Engine::~Engine() {
    stop_ = true;
    if (watchdog_.joinable()) watchdog_.join();
    sched_.reset();  // finish queued GPU work before the models go away
    llm_.reset();
}

bool Engine::start(const EngineConfig& cfg, const Log& log, std::string& error) {
    cfg_ = cfg;
    const auto t0 = std::chrono::steady_clock::now();
    if (!g_log && !cfg.log_file.empty() && _wfopen_s(&g_log, cfg.log_file.c_str(), L"w") != 0) g_log = nullptr;
    llama_log_set(ggml_log, nullptr);
    whisper_log_set(ggml_log, nullptr);
    llama_backend_init();

    const VramInfo before = vram_.read();
    if (before.device_total_mb <= 0) {
        error = kNoGpu;
        return false;
    }
    log(fmt("GPU: %.0f MB free of %.0f MB before loading", before.device_free_mb, before.device_total_mb));
    log("GPU engine: " + vram_.backend() + " on " + vram_.device());

    // Pick the profile.
    const ModelSpec* llm_spec = nullptr;
    const double need_max = kGpuContextMb + kWhisper.est_mb + kQwenMax.est_mb;
    const double need_safe = kGpuContextMb + kWhisper.est_mb + kQwenSafe.est_mb;
    switch (cfg.profile) {
        case Profile::Max:
            llm_spec = &kQwenMax;
            status_.why = "chosen by you";
            break;
        case Profile::Safe:
            llm_spec = &kQwenSafe;
            status_.why = "chosen by you";
            break;
        case Profile::AsrOnly:
            status_.why = "chosen by you";
            break;
        case Profile::Auto:
            if (need_max <= cfg.vram_cap_mb && need_max + cfg.windows_headroom_mb <= before.device_free_mb) {
                llm_spec = &kQwenMax;
                status_.why = fmt("needs ~%.0f MB, %.0f MB free", need_max, before.device_free_mb);
            } else if (need_safe + cfg.windows_headroom_mb <= before.device_free_mb) {
                llm_spec = &kQwenSafe;
                status_.why = fmt("Max needs ~%.0f MB but only %.0f MB is free (other apps use the rest); Safe needs ~%.0f MB",
                                  need_max, before.device_free_mb, need_safe);
            } else {
                status_.why = fmt("only %.0f MB free; loading speech recognition only", before.device_free_mb);
            }
            break;
    }
    status_.profile = llm_spec == &kQwenMax ? "Max" : llm_spec == &kQwenSafe ? "Safe" : "ASR only";
    log("Profile: " + status_.profile + " (" + status_.why + ")");

    // Load. Everything is allocated now; nothing grows later.
    const double base_mb = vram_.process_mb();
    if (cfg.load_whisper) {
        log(std::string("Loading listener: ") + kWhisper.name + " ...");
        if (!whisper_.load(cfg.models_dir / kWhisper.rel_path, error)) return false;
        if (!cfg.slang_file.empty()) whisper_.set_prompt(slang_prompt_from_file(cfg.slang_file));
        whisper_.warm_up();
        status_.whisper_mb = vram_.process_mb() - base_mb;
        log(fmt("  listener ready, %.0f MB", status_.whisper_mb));
    }
    const double after_whisper = vram_.process_mb();

    if (llm_spec) {
        log(std::string("Loading Laya + tasks: ") + llm_spec->name + " ...");
        llm_ = std::make_unique<Llm>();
        status_.llm_model = cfg.models_dir / llm_spec->rel_path;
        if (!llm_->load(status_.llm_model, cfg.llm_ctx, llm_spec->thinking, error)) return false;
        for (const char* slot : {"laya", "tasks"}) {
            const std::filesystem::path file = cfg.adapter_for ? cfg.adapter_for(slot, status_.llm_model) : std::filesystem::path();
            if (!file.empty() && !llm_->add_adapter(slot, file, error)) return false;
            log(std::string("  LoRA slot '") + slot + "': " + (llm_->has_adapter(slot) ? "loaded" : "empty (not trained yet)"));
        }
        llm_->warm_up();
        status_.llm_mb = vram_.process_mb() - after_whisper;
        log(fmt("  Laya + tasks ready, %.0f MB", status_.llm_mb));
    }

    status_.total_mb = vram_.process_mb();
    status_.load_s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    log(fmt("Ready in %.1f s. GPU use by this program: %.0f MB (cap %.0f MB)", status_.load_s, status_.total_mb,
            cfg.vram_cap_mb));
    if (status_.total_mb > cfg.vram_cap_mb) log("WARNING: over the VRAM cap; use --profile safe");
    sched_ = std::make_unique<GpuScheduler>();
    return true;
}

void Engine::start_watchdog(std::function<void(const std::string&, bool)> on_tick, int period_ms) {
    watchdog_ = std::thread([this, on_tick = std::move(on_tick), period_ms] {
        while (!stop_) {
            for (int waited = 0; waited < period_ms && !stop_; waited += 100)
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            if (stop_) break;
            const VramInfo v = vram_.read();
            char buf[128];
            std::snprintf(buf, sizeof(buf), "GPU %.2f / %.1f GB (card: %.1f GB free)", v.process_mb / 1024.0,
                          cfg_.vram_cap_mb / 1024.0, v.device_free_mb / 1024.0);
            on_tick(buf, v.process_mb > cfg_.vram_cap_mb);
        }
    });
}

}  // namespace th::engine
