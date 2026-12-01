#pragma once
// Where Laya lives, and how she and the root model are kept safe across app updates (PLAN.md 4.4).
//
//   %LOCALAPPDATA%\TaskHearing\          your data; the program and its updates never write here
//     data\taskhearing.db                transcripts (raw + clean), your fixes, rules, vocabulary
//     adapters\<slot>\active.txt         which trained version is in use ("v003"); missing = none
//     adapters\<slot>\v003\adapter.gguf  every trained version is kept (Phase 7 writes them)
//     adapters\<slot>\v003\info.txt      base_sha256=... of the root model it was trained on
//     models\manifest.tsv                SHA-256 of every root model ever loaded
//
// Root models are checked by SHA-256 (hashed once, then re-hashed only if size or date change)
// and set read-only. An adapter is loaded only on the exact root it was trained on, so a changed
// or swapped base model can never silently run with the wrong Laya.
// TASKHEARING_DATA overrides the data folder (tests, portable use).

#include <filesystem>
#include <string>

namespace th::laya {

std::filesystem::path data_root();  // created if missing

struct ModelCheck {
    bool ok = false;
    std::string sha256;
    std::string note;  // "hashed in 1.8 s", "unchanged", "CHANGED since ...", or the error
};
ModelCheck check_root_model(const std::filesystem::path& model, const std::filesystem::path& manifest);

struct AdapterChoice {
    std::filesystem::path file;   // empty = run the slot without an adapter
    std::string version = "none";
    std::string note;
};
AdapterChoice active_adapter(const std::filesystem::path& adapters_root, const std::string& slot,
                             const std::string& base_sha256);

std::string sha256_file(const std::filesystem::path& file, std::string& error);

// UTF-8 <-> path (C++20 made u8string/u8path awkward).
std::string path_utf8(const std::filesystem::path& p);
std::filesystem::path utf8_path(const std::string& s);

}  // namespace th::laya
