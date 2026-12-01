#pragma once
// Shared start-up for the tools: where everything is, the root-model checks, and which Laya
// adapter version goes into each LoRA slot.

#include <filesystem>
#include <functional>
#include <map>
#include <string>

#include "engine/engine.h"

namespace th::laya {

struct AppPaths {
    std::filesystem::path project;       // source tree (bakeoff data, models\audio)
    std::filesystem::path audio_models;  // Silero, DeepFilterNet3
    std::filesystem::path engine_models; // Whisper / Qwen folders
    std::filesystem::path data;          // %LOCALAPPDATA%\TaskHearing (your data)
    std::filesystem::path db, adapters, manifest, log, slang_file;
};
AppPaths app_paths();

// Engine settings for these paths. Each root model is SHA-256 checked (and set read-only), and a
// slot gets an adapter only if it was trained on that exact root. `versions` receives the Laya
// version per slot ("none" before training).
engine::EngineConfig make_engine_config(const AppPaths& p, const std::function<void(const std::string&)>& log,
                                        std::map<std::string, std::string>* versions);

}  // namespace th::laya
