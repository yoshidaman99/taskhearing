#include "laya/db.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#include <dpapi.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <vector>

#include "sqlite3mc_amalgamation.h"
#include "laya/files.h"

namespace th::laya {

namespace fs = std::filesystem;

namespace {

const char kEntropy[] = "TaskHearing database key v1";

std::string to_hex(const unsigned char* p, std::size_t n) {
    static const char* d = "0123456789abcdef";
    std::string s;
    for (std::size_t i = 0; i < n; ++i) {
        s += d[p[i] >> 4];
        s += d[p[i] & 15];
    }
    return s;
}

bool read_file(const fs::path& f, std::vector<unsigned char>& out) {
    std::ifstream in(f, std::ios::binary);
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return !out.empty();
}

bool unwrap(const std::vector<unsigned char>& blob, std::string& hex, std::string& error) {
    DATA_BLOB in{static_cast<DWORD>(blob.size()), const_cast<BYTE*>(blob.data())};
    DATA_BLOB ent{static_cast<DWORD>(sizeof(kEntropy) - 1), reinterpret_cast<BYTE*>(const_cast<char*>(kEntropy))};
    DATA_BLOB out{};
    if (!CryptUnprotectData(&in, nullptr, &ent, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) {
        error = "the database key cannot be unlocked by this Windows user (error " + std::to_string(GetLastError()) + ")";
        return false;
    }
    if (out.cbData != 32) {
        SecureZeroMemory(out.pbData, out.cbData);
        LocalFree(out.pbData);
        error = "the database key file is damaged";
        return false;
    }
    hex = to_hex(out.pbData, out.cbData);
    SecureZeroMemory(out.pbData, out.cbData);
    LocalFree(out.pbData);
    return true;
}

// Applies the key to a fresh connection (SQLCipher 4 format, raw 256-bit key: no slow key stretch).
bool apply_key(sqlite3* db, const std::string& hex, bool rekey) {
    sqlite3mc_config(db, "cipher", CODEC_TYPE_SQLCIPHER);
    sqlite3mc_config_cipher(db, "sqlcipher", "legacy", 4);
    const std::string raw = "x'" + hex + "'";
    const int rc = rekey ? sqlite3_rekey_v2(db, "main", raw.data(), static_cast<int>(raw.size()))
                         : sqlite3_key_v2(db, "main", raw.data(), static_cast<int>(raw.size()));
    return rc == SQLITE_OK;
}

// The plain copy kept during the one-time encryption: overwritten before it is deleted.
void wipe_file(const fs::path& f) {
    std::error_code ec;
    const auto n = fs::file_size(f, ec);
    if (!ec) {
        std::ofstream o(f, std::ios::binary | std::ios::in | std::ios::out);
        const std::vector<char> zeros(1 << 16, 0);
        for (std::uintmax_t done = 0; o && done < n; done += zeros.size())
            o.write(zeros.data(), static_cast<std::streamsize>(std::min<std::uintmax_t>(zeros.size(), n - done)));
        o.flush();
    }
    fs::remove(f, ec);
}

std::string fnv_hex(const std::vector<unsigned char>& b) {
    std::uint64_t h = 1469598103934665603ULL;
    for (unsigned char c : b) h = (h ^ c) * 1099511628211ULL;
    char s[17];
    std::snprintf(s, sizeof(s), "%016llx", static_cast<unsigned long long>(h));
    return s;
}

const wchar_t kKeyReg[] = L"Software\\TaskHearing\\DatabaseKeys";

// Tests set TH_KEY_REGISTRY=off so their throwaway keys stay out of your registry.
bool registry_on() { return GetEnvironmentVariableW(L"TH_KEY_REGISTRY", nullptr, 0) == 0; }

// Every key that ever unlocked (or was made for) a database here is kept twice: data\keys\ and the
// registry (HKCU, survives a lost data folder). Both hold only the DPAPI-wrapped blob, which only
// this Windows login can unwrap. A key is never deleted: a database encrypted with it stays
// readable, whatever happens to taskhearing.key.
void keep_key_copy(const fs::path& dir, const std::vector<unsigned char>& blob) {
    if (blob.empty()) return;
    const std::string id = fnv_hex(blob);
    std::error_code ec;
    const fs::path kd = dir / "keys";
    fs::create_directories(kd, ec);
    const fs::path f = kd / ("taskhearing-" + id + ".key");
    if (!fs::exists(f, ec)) {
        std::ofstream o(f, std::ios::binary);
        o.write(reinterpret_cast<const char*>(blob.data()), static_cast<std::streamsize>(blob.size()));
    }
    HKEY k = nullptr;
    if (registry_on() && RegCreateKeyExW(HKEY_CURRENT_USER, kKeyReg, 0, nullptr, 0, KEY_SET_VALUE | KEY_QUERY_VALUE, nullptr, &k, nullptr) == ERROR_SUCCESS) {
        const std::wstring name(id.begin(), id.end());
        if (RegQueryValueExW(k, name.c_str(), nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS)
            RegSetValueExW(k, name.c_str(), 0, REG_BINARY, blob.data(), static_cast<DWORD>(blob.size()));
        RegCloseKey(k);
    }
}

// All saved key blobs: data\keys\*.key, data\backups\**\*.key, then the registry.
std::vector<std::vector<unsigned char>> key_copies(const fs::path& dir) {
    std::vector<std::vector<unsigned char>> out;
    auto add = [&](std::vector<unsigned char> b) {
        if (!b.empty() && std::find(out.begin(), out.end(), b) == out.end()) out.push_back(std::move(b));
    };
    std::error_code ec;
    for (const fs::path sub : {dir / "keys", dir / "backups"}) {
        if (!fs::is_directory(sub, ec)) continue;
        for (auto it = fs::recursive_directory_iterator(sub, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
            if (it->path().extension() != ".key") continue;
            std::vector<unsigned char> b;
            if (read_file(it->path(), b)) add(std::move(b));
        }
    }
    HKEY k = nullptr;
    if (registry_on() && RegOpenKeyExW(HKEY_CURRENT_USER, kKeyReg, 0, KEY_QUERY_VALUE, &k) == ERROR_SUCCESS) {
        for (DWORD i = 0;; ++i) {
            wchar_t name[128];
            DWORD nlen = 128, type = 0, size = 0;
            if (RegEnumValueW(k, i, name, &nlen, nullptr, &type, nullptr, &size) != ERROR_SUCCESS) break;
            if (type != REG_BINARY || size == 0 || size > 4096) continue;
            std::vector<unsigned char> b(size);
            nlen = 128;
            if (RegEnumValueW(k, i, name, &nlen, nullptr, &type, b.data(), &size) == ERROR_SUCCESS) add(std::move(b));
        }
        RegCloseKey(k);
    }
    return out;
}

bool non_empty(const fs::path& f) {
    std::error_code ec;
    return fs::exists(f, ec) && fs::file_size(f, ec) > 0;
}

// Opens `name` with `hex` and checks that the key really reads it; nullptr if not.
sqlite3* try_unlock(const std::string& name, const std::string& hex) {
    sqlite3* db = nullptr;
    const int flags = SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX;
    if (sqlite3_open_v2(name.c_str(), &db, flags, nullptr) != SQLITE_OK || !apply_key(db, hex, false) ||
        sqlite3_exec(db, "SELECT count(*) FROM sqlite_master;", nullptr, nullptr, nullptr) != SQLITE_OK) {
        sqlite3_close(db);
        return nullptr;
    }
    return db;
}

}  // namespace

bool is_plain_sqlite(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    char h[16] = {};
    in.read(h, 16);
    return in.gcount() == 16 && std::memcmp(h, "SQLite format 3", 16) == 0;
}

bool database_key(const fs::path& dir, std::string& hex, std::string& error) {
    std::error_code ec;
    fs::create_directories(dir, ec);
    const fs::path key_file = dir / "taskhearing.key";
    std::vector<unsigned char> blob;
    if (read_file(key_file, blob)) {
        if (!unwrap(blob, hex, error)) return false;
        keep_key_copy(dir, blob);
        return true;
    }

    // Never make a new key next to an existing database: a new key cannot read it, and anything
    // written with the new key would sit beside data nobody can open. open_database looks for a
    // saved copy of the right key instead.
    const fs::path db = dir / "taskhearing.db";
    if ((non_empty(db) && !is_plain_sqlite(db)) || non_empty(dir / "taskhearing.db-wal")) {
        error = "taskhearing.key is missing from " + path_utf8(dir) + " but a database is there";
        return false;
    }

    // First use: a new random key, wrapped for this Windows user. CREATE_NEW so two programs
    // starting together (app + Brave helper) cannot both write one.
    unsigned char key[32];
    if (BCryptGenRandom(nullptr, key, sizeof(key), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
        error = "no random numbers for the database key";
        return false;
    }
    DATA_BLOB in{sizeof(key), key};
    DATA_BLOB ent{static_cast<DWORD>(sizeof(kEntropy) - 1), reinterpret_cast<BYTE*>(const_cast<char*>(kEntropy))};
    DATA_BLOB out{};
    const BOOL ok = CryptProtectData(&in, L"TaskHearing database key", &ent, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out);
    SecureZeroMemory(key, sizeof(key));
    if (!ok) {
        error = "Windows couldn't protect the database key (error " + std::to_string(GetLastError()) + ")";
        return false;
    }
    HANDLE h = CreateFileW(key_file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        LocalFree(out.pbData);
        if (GetLastError() == ERROR_FILE_EXISTS) {  // the other program won: use its key
            for (int i = 0; i < 50 && !read_file(key_file, blob); ++i) Sleep(20);
            return read_file(key_file, blob) && unwrap(blob, hex, error);
        }
        error = "couldn't write " + path_utf8(key_file);
        return false;
    }
    DWORD written = 0;
    const BOOL wrote = WriteFile(h, out.pbData, out.cbData, &written, nullptr) && written == out.cbData;
    FlushFileBuffers(h);
    CloseHandle(h);
    blob.assign(out.pbData, out.pbData + out.cbData);
    LocalFree(out.pbData);
    if (!wrote) {
        fs::remove(key_file, ec);
        error = "couldn't write " + path_utf8(key_file);
        return false;
    }
    keep_key_copy(dir, blob);
    return unwrap(blob, hex, error);
}

sqlite3* open_database(const fs::path& file, std::string& error) {
    const int flags = SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX;
    sqlite3* db = nullptr;
    if (file == ":memory:") {
        if (sqlite3_open_v2(":memory:", &db, flags, nullptr) != SQLITE_OK) {
            error = "couldn't open an in-memory database";
            sqlite3_close(db);
            return nullptr;
        }
        return db;
    }
    std::error_code ec;
    const fs::path dir = file.parent_path();
    fs::create_directories(dir, ec);
    const std::string name = path_utf8(file);
    std::string hex, key_error;
    const bool have_key = database_key(dir, hex, key_error);

    // The key file doesn't open this database (lost, replaced, or never there): try every saved
    // copy. The one that works becomes taskhearing.key again; the other one stays in data\keys.
    auto recover = [&]() -> sqlite3* {
        for (const auto& blob : key_copies(dir)) {
            std::string h, e;
            if (!unwrap(blob, h, e) || h == hex) continue;
            sqlite3* d = try_unlock(name, h);
            SecureZeroMemory(h.data(), h.size());
            if (!d) continue;
            const fs::path kf = dir / "taskhearing.key";
            std::vector<unsigned char> old;
            if (read_file(kf, old)) keep_key_copy(dir, old);
            const fs::path tmp = dir / "taskhearing.key.tmp";
            {
                std::ofstream o(tmp, std::ios::binary | std::ios::trunc);
                o.write(reinterpret_cast<const char*>(blob.data()), static_cast<std::streamsize>(blob.size()));
            }
            if (!MoveFileExW(tmp.c_str(), kf.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) fs::remove(tmp, ec);
            return d;
        }
        return nullptr;
    };

    if (!have_key) {
        if (sqlite3* d = recover()) return d;
        error = key_error + "; no saved copy of its key opens it";
        return nullptr;
    }

    // An older plain database: encrypt it in place once (a copy is kept until that worked).
    if (is_plain_sqlite(file)) {
        const fs::path backup = file.string() + ".plain-backup";
        fs::copy_file(file, backup, fs::copy_options::overwrite_existing, ec);
        sqlite3* plain = nullptr;
        bool ok = sqlite3_open_v2(name.c_str(), &plain, flags, nullptr) == SQLITE_OK &&
                  sqlite3_exec(plain, "PRAGMA journal_mode=DELETE;", nullptr, nullptr, nullptr) == SQLITE_OK &&
                  apply_key(plain, hex, true);
        sqlite3_close(plain);
        ok = ok && !is_plain_sqlite(file);
        if (!ok) {
            error = "couldn't encrypt the existing database (it is unchanged; a copy is in " + path_utf8(backup) + ")";
            return nullptr;
        }
        wipe_file(backup);
    }

    if (sqlite3_open_v2(name.c_str(), &db, flags, nullptr) != SQLITE_OK || !apply_key(db, hex, false)) {
        error = "couldn't open " + name + ": " + (db ? sqlite3_errmsg(db) : "out of memory");
        sqlite3_close(db);
        return nullptr;
    }
    // A wrong or lost key shows up on the first read.
    if (sqlite3_exec(db, "SELECT count(*) FROM sqlite_master;", nullptr, nullptr, nullptr) != SQLITE_OK) {
        error = "couldn't unlock " + name + " (" + sqlite3_errmsg(db) + "); was taskhearing.key replaced or lost?";
        sqlite3_close(db);
        db = recover();
    }
    SecureZeroMemory(hex.data(), hex.size());
    return db;
}

bool backup_database(const fs::path& file, const fs::path& out, std::string& error) {
    sqlite3* src = open_database(file, error);
    if (!src) return false;
    std::string hex;
    if (!database_key(file.parent_path(), hex, error)) {
        sqlite3_close(src);
        return false;
    }
    // Move what is only in the -wal log into the database file too (nobody waits for it).
    sqlite3_exec(src, "PRAGMA wal_checkpoint(PASSIVE);", nullptr, nullptr, nullptr);
    std::error_code ec;
    fs::create_directories(out.parent_path(), ec);
    const fs::path tmp = out.string() + ".tmp";
    fs::remove(tmp, ec);
    sqlite3* dst = nullptr;
    bool ok = sqlite3_open_v2(path_utf8(tmp).c_str(), &dst, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr) == SQLITE_OK &&
              apply_key(dst, hex, false);
    SecureZeroMemory(hex.data(), hex.size());
    if (ok) {
        sqlite3_backup* b = sqlite3_backup_init(dst, "main", src, "main");
        ok = b && sqlite3_backup_step(b, -1) == SQLITE_DONE;
        if (b) sqlite3_backup_finish(b);
        if (!ok) error = std::string("backup failed: ") + sqlite3_errmsg(dst);
    } else {
        error = "couldn't create " + path_utf8(tmp);
    }
    sqlite3_close(dst);
    sqlite3_close(src);
    if (ok) {
        // The key that opens the copy, beside it.
        std::vector<unsigned char> blob;
        if (read_file(file.parent_path() / "taskhearing.key", blob)) {
            std::ofstream o(out.string() + ".key", std::ios::binary | std::ios::trunc);
            o.write(reinterpret_cast<const char*>(blob.data()), static_cast<std::streamsize>(blob.size()));
        }
        ok = MoveFileExW(tmp.c_str(), out.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
        if (!ok) error = "couldn't write " + path_utf8(out);
    }
    if (!ok) fs::remove(tmp, ec);
    return ok;
}

bool backup_daily(const fs::path& file, int keep, std::string& error) {
    std::error_code ec;
    if (!non_empty(file)) return true;  // nothing to keep yet
    SYSTEMTIME t;
    GetLocalTime(&t);
    char day[16];
    std::snprintf(day, sizeof(day), "%04u-%02u-%02u", t.wYear, t.wMonth, t.wDay);
    const fs::path dir = file.parent_path() / "backups";
    const fs::path out = dir / (std::string("taskhearing-daily-") + day + ".db");
    if (fs::exists(out, ec)) return true;
    if (!backup_database(file, out, error)) return false;
    std::vector<fs::path> daily;
    for (auto& e : fs::directory_iterator(dir, ec)) {
        const std::string n = e.path().filename().string();
        if (n.rfind("taskhearing-daily-", 0) == 0 && e.path().extension() == ".db") daily.push_back(e.path());
    }
    std::sort(daily.begin(), daily.end());  // dates sort as text
    for (std::size_t i = 0; i + static_cast<std::size_t>(keep) < daily.size(); ++i) {
        fs::remove(daily[i], ec);
        fs::remove(daily[i].string() + ".key", ec);
    }
    return true;
}

}  // namespace th::laya
