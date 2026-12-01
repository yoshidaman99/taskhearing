// th_train: Phase 7 trainer for the "laya" and "tasks" LoRA adapters (the app's Settings ->
// Training does the same thing with buttons).
//
//   th_train status                         ready to train? versions per slot
//   th_train export laya|tasks FILE.jsonl   the exact training prompts (seed + your data)
//   th_train run laya|tasks [--steps N] [--epochs E] [--rank R] [--force]
//                                           export -> train (GPU, <= 4 GB) -> gate -> keep the
//                                           version; make it active only if the gate passed
//   th_train list [laya|tasks]              every version with its scores
//   th_train activate laya|tasks vNNN|none  switch / roll back (a running app swaps it live)
//   th_train gate laya|tasks vNNN           score a kept version against the active one
//
// --data DIR uses another data folder (default %LOCALAPPDATA%\TaskHearing).
// Close the app (or stop listening) before `run`: training needs the GPU the app uses.

#include <windows.h>

#include <cstdio>
#include <string>
#include <vector>

#include "engine/engine.h"
#include "laya/app_setup.h"
#include "laya/files.h"
#include "laya/store.h"
#include "tasks/planner.h"
#include "train/gate.h"
#include "train/train.h"

namespace fs = std::filesystem;
using namespace th;

namespace {

std::string utf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<std::size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

int usage() {
    std::fprintf(stderr,
                 "usage: th_train status | export laya|tasks FILE | run laya|tasks [--steps N] [--epochs E] [--rank R] [--force]\n"
                 "       | list [slot] | activate slot vNNN|none | gate slot vNNN        [--data DIR]\n");
    return 2;
}

bool valid_slot(const std::string& s) { return s == "laya" || s == "tasks"; }

void print_versions(const train::Paths& tp, const std::string& slot) {
    const auto vs = train::versions(tp.adapters, slot);
    std::printf("%s: active %s\n", slot.c_str(), train::active_version(tp.adapters, slot).c_str());
    for (const auto& v : vs) {
        auto get = [&](const char* k) {
            auto it = v.info.find(k);
            return it == v.info.end() ? std::string("-") : it->second;
        };
        std::printf("  %s %s  %-8s  %s  score %s (before %s)  %s examples, loss %s, %s min\n", v.active ? "*" : " ", v.name.c_str(),
                    get("status").c_str(), get("created").c_str(), get("score").c_str(), get("score_before").c_str(),
                    get("examples").c_str(), get("final_loss").c_str(), get("minutes").c_str());
    }
}

struct Loaded {
    std::unique_ptr<engine::Engine> engine;
    std::string base_sha, error;
};

// The language model with the adapters active now; only Qwen3.5-4B has trained adapters.
Loaded load_llm(const laya::AppPaths& paths) {
    Loaded l;
    auto log = [](const std::string& s) { std::printf("  %s\n", s.c_str()); };
    engine::EngineConfig cfg = laya::make_engine_config(paths, log, nullptr);
    cfg.load_whisper = false;
    l.engine = std::make_unique<engine::Engine>();
    if (!l.engine->start(cfg, log, l.error) || !l.engine->llm()) {
        if (l.error.empty()) l.error = "no language model loaded";
        return l;
    }
    const fs::path model = l.engine->status().llm_model;
    if (model.filename().string().find("Qwen3.5-4B") == std::string::npos) {
        l.error = "the GPU profile loaded " + model.filename().string() +
                  "; adapters are trained for Qwen3.5-4B (Max profile). Free some GPU memory and try again.";
        return l;
    }
    const laya::ModelCheck c = laya::check_root_model(model, paths.manifest);
    if (!c.ok) {
        l.error = "root model check failed: " + c.note;
        return l;
    }
    l.base_sha = c.sha256;
    return l;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    std::setvbuf(stdout, nullptr, _IONBF, 0);  // progress shows at once, also when redirected
    std::vector<std::string> args;
    int steps = 0, rank = 16;
    double epochs = 3;
    bool force = false;
    for (int i = 1; i < argc; ++i) {
        const std::wstring a = argv[i];
        if (a == L"--data" && i + 1 < argc) _wputenv_s(L"TASKHEARING_DATA", argv[++i]);
        else if (a == L"--steps" && i + 1 < argc) steps = _wtoi(argv[++i]);
        else if (a == L"--epochs" && i + 1 < argc) epochs = _wtof(argv[++i]);
        else if (a == L"--rank" && i + 1 < argc) rank = _wtoi(argv[++i]);
        else if (a == L"--force") force = true;
        else args.push_back(utf8(a));
    }
    if (args.empty()) return usage();
    const laya::AppPaths paths = laya::app_paths();
    const train::Paths tp = train::train_paths(paths);
    const std::string cmd = args[0];

    if (cmd == "status") {
        const std::string missing = train::check_ready(tp);
        std::printf("Python:      %s\nWorker:      %s\nBase (HF):   %s\nHeld out:    %s\nReady:       %s\n\n",
                    laya::path_utf8(tp.python).c_str(), laya::path_utf8(tp.worker).c_str(), laya::path_utf8(tp.base_hf).c_str(),
                    laya::path_utf8(tp.holdout).c_str(), missing.empty() ? "yes" : missing.c_str());
        print_versions(tp, "laya");
        print_versions(tp, "tasks");
        return 0;
    }
    if (cmd == "list") {
        for (const char* s : {"laya", "tasks"})
            if (args.size() < 2 || args[1] == s) print_versions(tp, s);
        return 0;
    }
    if (args.size() < 2 || !valid_slot(args[1])) return usage();
    const std::string slot = args[1];

    if (cmd == "activate") {
        if (args.size() < 3) return usage();
        std::string err;
        if (!train::set_active(tp.adapters, slot, args[2], "chosen by hand (th_train activate)", err)) {
            std::fprintf(stderr, "%s\n", err.c_str());
            return 1;
        }
        std::printf("%s is now %s. A running app switches to it within a few seconds.\n", slot.c_str(), args[2].c_str());
        return 0;
    }

    laya::Store store;
    tasks::Planner planner;
    std::string err;
    if (!store.open(paths.db, err) || !planner.open(paths.db, err)) {
        std::fprintf(stderr, "Couldn't open your data: %s\n", err.c_str());
        return 1;
    }
    auto do_export = [&](const fs::path& file, train::ExportStats& st) {
        return slot == "laya" ? train::export_laya(store, tp, file, st, err) : train::export_tasks(store, planner, tp, file, st, err);
    };

    if (cmd == "export") {
        if (args.size() < 3) return usage();
        train::ExportStats st;
        if (!do_export(laya::utf8_path(args[2]), st)) {
            std::fprintf(stderr, "%s\n", err.c_str());
            return 1;
        }
        std::printf("%d seed + %d yours = %d weighted examples (%d held-out lines left out) -> %s\n", st.seed, st.user, st.weighted,
                    st.skipped_holdout, args[2].c_str());
        return 0;
    }

    const auto holdout = train::load_jsonl(tp.holdout);
    const auto corrections = slot == "laya" ? store.corrections() : std::vector<laya::Line>{};

    if (cmd == "gate") {
        if (args.size() < 3) return usage();
        Loaded l = load_llm(paths);
        if (!l.error.empty()) {
            std::fprintf(stderr, "%s\n", l.error.c_str());
            return 1;
        }
        const train::GateResult g =
            train::run_gate(*l.engine->llm(), slot, train::adapter_file(tp.adapters, slot, args[2]), holdout, corrections);
        if (!g.ran) {
            std::fprintf(stderr, "%s\n", g.error.c_str());
            return 1;
        }
        std::printf("%s %s vs active %s: %s\n", slot.c_str(), args[2].c_str(), train::active_version(tp.adapters, slot).c_str(),
                    g.summary.c_str());
        return g.pass ? 0 : 3;
    }

    if (cmd == "run") {
        if (const std::string missing = train::check_ready(tp); !missing.empty()) {
            std::fprintf(stderr, "Not ready: %s\n", missing.c_str());
            return 1;
        }
        const fs::path data = tp.work / (slot + "_train.jsonl"), out = tp.work / (slot + "_out");
        train::ExportStats st;
        if (!do_export(data, st)) {
            std::fprintf(stderr, "%s\n", err.c_str());
            return 1;
        }
        std::printf("[1/3] %d seed + %d of yours (%d weighted)\n[2/3] Training on the GPU (the app must not be listening)\n", st.seed,
                    st.user, st.weighted);
        train::WorkerOptions o;
        o.epochs = epochs;
        o.rank = rank;
        o.max_steps = steps;
        int last_pct = -1;
        const train::WorkerResult w = train::run_worker(tp, data, out, o, [&](const train::WorkerProgress& p) {
            if (p.total == 0) {
                std::printf("      %s\n", p.stage.c_str());
            } else if (const int pct = 100 * p.step / p.total; pct / 10 != last_pct / 10 || p.step == p.total) {
                last_pct = pct;
                std::printf("      step %d/%d  loss %.3f\n", p.step, p.total, p.loss);
            }
        }, nullptr);
        if (!w.ok) {
            std::fprintf(stderr, "Training failed: %s\n", w.error.c_str());
            return 1;
        }
        std::printf("[3/3] Quality gate (held-out cases%s)\n", corrections.empty() ? "" : " + your fixes");
        Loaded l = load_llm(paths);
        if (!l.error.empty()) {
            std::fprintf(stderr, "%s\n", l.error.c_str());
            return 1;
        }
        const train::GateResult g = train::run_gate(*l.engine->llm(), slot, w.adapter, holdout, corrections);
        if (!g.ran) {
            std::fprintf(stderr, "Gate failed to run: %s\n", g.error.c_str());
            return 1;
        }
        std::printf("      %s\n", g.summary.c_str());
        const train::Recorded r =
            train::record_candidate(tp.adapters, slot, out, w.result, g, l.base_sha, train::user_examples(store, &planner, slot), force);
        if (!r.ok) {
            std::fprintf(stderr, "Couldn't keep the new version: %s\n", r.error.c_str());
            return 1;
        }
        std::printf("Kept as %s/%s%s\n", slot.c_str(), r.version.c_str(),
                    r.activated ? " and made active (a running app switches to it live)" : " (not active: rollback-safe)");
        return r.activated ? 0 : 3;
    }
    return usage();
}
