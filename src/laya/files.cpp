#include "laya/files.h"

#include <windows.h>
#include <bcrypt.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <vector>

namespace fs = std::filesystem;

namespace th::laya {

std::string path_utf8(const fs::path& p) {
    const std::wstring w = p.wstring();
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<std::size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

fs::path utf8_path(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

fs::path data_root() {
    fs::path p;
    wchar_t* env = nullptr;
    std::size_t len = 0;
    if (_wdupenv_s(&env, &len, L"TASKHEARING_DATA") == 0 && env && *env) p = env;
    free(env);
    if (p.empty()) {
        env = nullptr;
        if (_wdupenv_s(&env, &len, L"LOCALAPPDATA") == 0 && env && *env) p = fs::path(env) / L"TaskHearing";
        free(env);
    }
    if (p.empty()) p = fs::current_path() / L"TaskHearingData";
    std::error_code ec;
    fs::create_directories(p, ec);
    return p;
}

std::string sha256_file(const fs::path& file, std::string& error) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE h = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) {
        error = "SHA-256 not available";
        return {};
    }
    std::string hex;
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        error = "cannot read " + file.string();
    } else if (BCryptCreateHash(alg, &h, nullptr, 0, nullptr, 0, 0) == 0) {
        std::vector<char> buf(8 << 20);
        while (in) {
            in.read(buf.data(), static_cast<std::streamsize>(buf.size()));
            const auto n = static_cast<ULONG>(in.gcount());
            if (n) BCryptHashData(h, reinterpret_cast<PUCHAR>(buf.data()), n, 0);
        }
        UCHAR digest[32];
        if (BCryptFinishHash(h, digest, sizeof(digest), 0) == 0) {
            char b[3];
            for (UCHAR d : digest) {
                std::snprintf(b, sizeof(b), "%02x", d);
                hex += b;
            }
        }
        BCryptDestroyHash(h);
    }
    BCryptCloseAlgorithmProvider(alg, 0);
    return hex;
}

ModelCheck check_root_model(const fs::path& model, const fs::path& manifest) {
    ModelCheck c;
    std::error_code ec;
    const auto size = fs::file_size(model, ec);
    if (ec) {
        c.note = "missing: " + model.string();
        return c;
    }
    const auto mtime = static_cast<long long>(fs::last_write_time(model, ec).time_since_epoch().count());
    const std::string key = path_utf8(fs::absolute(model));

    // The manifest keeps history: the last line for a path is the current one.
    std::string known_sha;
    unsigned long long known_size = 0;
    long long known_mtime = 0;
    {
        std::ifstream in(manifest);
        for (std::string line; std::getline(in, line);) {
            std::istringstream f(line);
            std::string sha, path;
            unsigned long long sz = 0;
            long long mt = 0;
            if (std::getline(f, sha, '\t') && (f >> sz) && (f >> mt) && f.get() == '\t' && std::getline(f, path) &&
                path == key) {
                known_sha = sha;
                known_size = sz;
                known_mtime = mt;
            }
        }
    }
    if (!known_sha.empty() && known_size == size && known_mtime == mtime) {
        c.sha256 = known_sha;
        c.note = "unchanged";
    } else {
        const auto t0 = std::chrono::steady_clock::now();
        std::string err;
        c.sha256 = sha256_file(model, err);
        if (c.sha256.empty()) {
            c.note = err;
            return c;
        }
        const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        char b[64];
        std::snprintf(b, sizeof(b), "hashed in %.1f s", s);
        c.note = b;
        if (!known_sha.empty() && known_sha != c.sha256)
            c.note = "CHANGED since it was first seen (was " + known_sha.substr(0, 12) + "); adapters trained on the old one won't load";
        fs::create_directories(manifest.parent_path(), ec);
        std::ofstream out(manifest, std::ios::app);
        out << c.sha256 << '\t' << size << '\t' << mtime << '\t' << key << '\n';
    }
    // The root is never written by the app; read-only guards against anything else doing it.
    const DWORD attrs = GetFileAttributesW(model.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_READONLY))
        SetFileAttributesW(model.c_str(), attrs | FILE_ATTRIBUTE_READONLY);
    c.ok = true;
    return c;
}

AdapterChoice active_adapter(const fs::path& adapters_root, const std::string& slot, const std::string& base_sha256) {
    AdapterChoice a;
    const fs::path dir = adapters_root / slot;
    std::ifstream act(dir / "active.txt");
    std::string ver;
    if (!(act >> ver) || ver.empty() || ver == "none") {
        a.note = "not trained yet";
        return a;
    }
    const fs::path file = dir / ver / "adapter.gguf";
    if (!fs::exists(file)) {
        a.note = ver + " is active but its file is missing; running without it";
        return a;
    }
    std::string trained_on;
    std::ifstream info(dir / ver / "info.txt");
    for (std::string line; std::getline(info, line);)
        if (line.rfind("base_sha256=", 0) == 0) trained_on = line.substr(12);
    if (trained_on != base_sha256) {
        a.note = ver + " was trained on a different base model (" + (trained_on.empty() ? "unknown" : trained_on.substr(0, 12)) +
                 "); kept on disk but not loaded";
        return a;
    }
    a.file = file;
    a.version = ver;
    a.note = ver + " (matches the base model)";
    return a;
}

}  // namespace th::laya
