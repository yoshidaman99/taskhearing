#pragma once
// Phase 7: the offline trainer for the "laya" and "tasks" LoRA adapters (PLAN.md 4.3).
//
//   export   your corrections + reviewed Inbox suggestions + the seed sets -> exact prompts
//            (same chat format and instructions the app uses, so training matches use)
//   worker   trainer\train_lora.py: QLoRA on the GPU (<= 4 GB), then GGUF for llama.cpp
//   gate     gate.h: the candidate must not be worse than what runs now on held-out cases
//   registry every version is kept: adapters\<slot>\vNNN\{adapter.gguf, info.txt, result.json};
//            active.txt says which one runs, history.tsv records every switch (rollback)
//
// The root model is never changed: an adapter is a separate file, loaded only on the exact base
// it was trained on (files.h).

#include <atomic>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "laya/app_setup.h"
#include "laya/store.h"
#include "tasks/json.h"
#include "tasks/planner.h"

namespace th::train {

namespace fs = std::filesystem;

struct Paths {
    fs::path adapters;    // %LOCALAPPDATA%\TaskHearing\adapters
    fs::path work;        // %LOCALAPPDATA%\TaskHearing\train (exports, worker output, logs)
    fs::path python;      // python.exe with torch + peft + bitsandbytes
    fs::path worker;      // trainer\train_lora.py
    fs::path llama_cpp;   // for convert_lora_to_gguf.py
    fs::path base_hf;     // the training copy of the base model (Hugging Face format)
    fs::path seed_dir;    // trainer\seed
    fs::path holdout;     // bakeoff\data\llm_cases.jsonl (never trained on)
};
Paths train_paths(const laya::AppPaths& p);
// "" when everything training needs is there, else what is missing (shown in Settings).
std::string check_ready(const Paths& p);

// ---- training data ----
struct ExportStats {
    int seed = 0, user = 0, weighted = 0, skipped_holdout = 0;
};
// Laya: seed pairs + every line you fixed (weight 10) + lines you marked correct (weight 1).
// Training exports are plain text: run_worker wipes its input when it returns (whatever happened);
// wipe_exports clears any *_train.jsonl a crash left in the work folder.
void wipe_export(const fs::path& file);
void wipe_exports(const Paths& p);

bool export_laya(laya::Store& store, const Paths& p, const fs::path& out, ExportStats& st, std::string& error);
// Tasks: seed conversations + Inbox suggestions you accepted (as edited) or rejected.
bool export_tasks(laya::Store& store, tasks::Planner& planner, const Paths& p, const fs::path& out, ExportStats& st,
                  std::string& error);
// How much of your own data there is now (auto-train compares with the active version).
int user_examples(laya::Store& store, tasks::Planner* planner, const std::string& slot);

std::vector<tasks::Json> load_jsonl(const fs::path& file);
std::string json_escape(const std::string& s);  // as a quoted JSON string, matching the app's grammars

// ---- worker ----
struct WorkerOptions {
    double epochs = 3;
    int rank = 16;
    int max_steps = 0;     // 0 = all (tests use a few)
    int vram_mb = 4096;
};
struct WorkerProgress {
    std::string stage;     // "Training", "Converting for llama.cpp", ...
    int step = 0, total = 0;
    double loss = 0;
};
struct WorkerResult {
    bool ok = false;
    std::string error;
    tasks::Json result;    // the worker's result.json (steps, losses, peak VRAM, minutes)
    fs::path adapter;      // out\adapter.gguf
};
// Runs the Python worker and waits. Killed with the app (job object) or when *cancel turns true.
WorkerResult run_worker(const Paths& p, const fs::path& data, const fs::path& out, const WorkerOptions& o,
                        const std::function<void(const WorkerProgress&)>& progress, const std::atomic<bool>* cancel);

// ---- registry ----
struct Version {
    std::string name;                          // "v001"
    bool active = false;
    std::map<std::string, std::string> info;   // info.txt: base_sha256, created, status, scores...
};
std::vector<Version> versions(const fs::path& adapters, const std::string& slot);   // newest first
std::string active_version(const fs::path& adapters, const std::string& slot);      // "none" if none
std::string next_version(const fs::path& adapters, const std::string& slot);
fs::path adapter_file(const fs::path& adapters, const std::string& slot, const std::string& version);
// Copies the worker output into adapters\<slot>\<version>\ with info.txt (not active yet).
bool install(const fs::path& adapters, const std::string& slot, const std::string& version, const fs::path& worker_out,
             const std::map<std::string, std::string>& info, std::string& error);
bool set_info(const fs::path& adapters, const std::string& slot, const std::string& version, const std::string& key,
              const std::string& value);
// Points active.txt at `version` ("none" = no adapter) and appends to history.tsv.
bool set_active(const fs::path& adapters, const std::string& slot, const std::string& version, const std::string& reason,
                std::string& error);
std::map<std::string, std::string> read_info(const fs::path& file);

}  // namespace th::train
