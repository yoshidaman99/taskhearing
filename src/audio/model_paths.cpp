#include "audio/model_paths.h"

#include <windows.h>

#include <cstdlib>
#include <string>

namespace th::audio {

namespace fs = std::filesystem;

namespace {

fs::path exe_dir() {
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        const DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (n < buf.size()) {
            buf.resize(n);
            break;
        }
        buf.resize(buf.size() * 2);
    }
    return fs::path(buf).parent_path();
}

// The source checkout the exe was built in (a folder above it with models\audio), if any.
fs::path dev_root() {
    std::error_code ec;
    for (auto dir = exe_dir(); !dir.empty(); dir = dir.parent_path()) {
        if (fs::is_directory(dir / "models" / "audio", ec)) return dir;
        if (dir == dir.parent_path()) break;
    }
    return {};
}

fs::path env_path(const wchar_t* name) {
    wchar_t* v = nullptr;
    std::size_t n = 0;
    fs::path p;
    if (_wdupenv_s(&v, &n, name) == 0 && v && *v) p = v;
    free(v);
    return p;
}

}  // namespace

fs::path install_root() {
    const fs::path dev = dev_root();
    return dev.empty() ? exe_dir() : dev;
}

fs::path find_model_dir() {
    if (const fs::path dev = dev_root(); !dev.empty()) return dev / "models";
    // Installed (0.9.1+): TaskHearing-Setup puts them next to the program, so they are always there
    // and for every Windows user. Older installs had them in the data folder.
    std::error_code ec;
    if (fs::is_directory(exe_dir() / "models" / "base" / "audio", ec)) return exe_dir() / "models" / "base";
    fs::path data = env_path(L"TASKHEARING_DATA");
    if (data.empty()) {
        const fs::path local = env_path(L"LOCALAPPDATA");
        if (!local.empty()) data = local / L"TaskHearing";
    }
    if (!data.empty()) return data / "models" / "base";
    return exe_dir() / "models";
}

}  // namespace th::audio
