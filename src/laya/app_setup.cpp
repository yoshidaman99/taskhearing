#include "laya/app_setup.h"

#include "audio/model_paths.h"
#include "laya/files.h"

namespace fs = std::filesystem;

namespace th::laya {

AppPaths app_paths() {
    AppPaths p;
    p.audio_models = audio::find_model_dir();
    p.project = audio::install_root();
    p.data = data_root();
    p.db = p.data / "data" / "taskhearing.db";
    p.adapters = p.data / "adapters";
    p.manifest = p.data / "models" / "manifest.tsv";
    std::error_code ec;
    fs::create_directories(p.data / "logs", ec);
    p.log = p.data / "logs" / "engine.log";
    p.slang_file = p.project / "bakeoff" / "data" / "slang_terms.txt";
    // Root models: where find_model_dir() found them (installed: next to the program), then the
    // data folder's copy (older installs), then the Phase 0 download folder (source checkout).
    p.engine_models = p.audio_models;
    for (const fs::path& c : {p.audio_models, p.data / "models" / "base", p.project / "bakeoff" / "models"})
        if (fs::exists(c / "whisper-turbo-q5")) {
            p.engine_models = c;
            break;
        }
    return p;
}

engine::EngineConfig make_engine_config(const AppPaths& p, const std::function<void(const std::string&)>& log,
                                        std::map<std::string, std::string>* versions) {
    engine::EngineConfig cfg;
    cfg.models_dir = p.engine_models;
    cfg.slang_file = p.slang_file;
    cfg.log_file = p.log;
    const fs::path whisper = p.engine_models / "whisper-turbo-q5" / "ggml-large-v3-turbo-q5_0.bin";
    if (fs::exists(whisper)) {
        const ModelCheck w = check_root_model(whisper, p.manifest);
        log("Root model " + whisper.filename().string() + ": " + (w.ok ? w.sha256.substr(0, 12) + " (" + w.note + ")" : w.note));
    }
    const fs::path manifest = p.manifest, adapters = p.adapters;
    cfg.adapter_for = [manifest, adapters, log, versions](const std::string& slot, const fs::path& base) -> fs::path {
        static std::map<fs::path, ModelCheck> checked;  // hash each root once per run
        auto it = checked.find(base);
        if (it == checked.end()) {
            it = checked.emplace(base, check_root_model(base, manifest)).first;
            log("Root model " + base.filename().string() + ": " +
                (it->second.ok ? it->second.sha256.substr(0, 12) + " (" + it->second.note + ")" : it->second.note));
        }
        if (!it->second.ok) return {};
        const AdapterChoice a = active_adapter(adapters, slot, it->second.sha256);
        if (versions) (*versions)[slot] = a.version;
        if (!a.file.empty() || a.note != "not trained yet") log("  Laya slot '" + slot + "': " + a.note);
        return a.file;
    };
    return cfg;
}

}  // namespace th::laya
