// th_db: look inside your encrypted database (Phase 8). Only works as the Windows user who owns it,
// because the key is unwrapped with DPAPI.
//
//   th_db status                 where the files are, encrypted or not, can the key be unlocked
//   th_db sql "SELECT ..."       run one statement; rows as JSON lines (tests, support)
//
// --data DIR uses another data folder (default %LOCALAPPDATA%\TaskHearing).

#include <windows.h>

#include <cstdio>
#include <string>

#include <sqlite3.h>

#include "laya/db.h"
#include "laya/files.h"

namespace fs = std::filesystem;
using namespace th::laya;

namespace {

std::string utf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<std::size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

std::string json_str(const char* v) {
    if (!v) return "null";
    std::string o = "\"";
    for (const char* p = v; *p; ++p) {
        const auto c = static_cast<unsigned char>(*p);
        if (c == '"' || c == '\\') o += '\\', o += static_cast<char>(c);
        else if (c == '\n') o += "\\n";
        else if (c < 0x20) o += ' ';
        else o += static_cast<char>(c);
    }
    return o + "\"";
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    std::string cmd, arg;
    for (int i = 1; i < argc; ++i) {
        const std::wstring a = argv[i];
        if (a == L"--data" && i + 1 < argc) _wputenv_s(L"TASKHEARING_DATA", argv[++i]);
        else if (cmd.empty()) cmd = utf8(a);
        else arg = utf8(a);
    }
    const fs::path db = data_root() / "data" / "taskhearing.db";
    if (cmd == "status") {
        std::printf("Database: %s\n", path_utf8(db).c_str());
        if (!fs::exists(db)) {
            std::printf("Not created yet.\n");
            return 0;
        }
        std::printf("On disk:  %s\n", is_plain_sqlite(db) ? "PLAIN (an older build; encrypted the next time the app opens it)"
                                                         : "encrypted (SQLCipher 4 format, AES-256)");
        std::string err;
        sqlite3* d = open_database(db, err);
        std::printf("Key:      %s\n", d ? "unlocked by this Windows user" : err.c_str());
        sqlite3_close(d);
        return d ? 0 : 1;
    }
    if (cmd == "sql" && !arg.empty()) {
        std::string err;
        sqlite3* d = open_database(db, err);
        if (!d) {
            std::fprintf(stderr, "%s\n", err.c_str());
            return 1;
        }
        sqlite3_busy_timeout(d, 5000);
        sqlite3_stmt* st = nullptr;
        if (sqlite3_prepare_v2(d, arg.c_str(), -1, &st, nullptr) != SQLITE_OK) {
            std::fprintf(stderr, "%s\n", sqlite3_errmsg(d));
            sqlite3_close(d);
            return 1;
        }
        int rc;
        while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
            std::string row = "[";
            for (int i = 0; i < sqlite3_column_count(st); ++i) {
                if (i) row += ",";
                const int t = sqlite3_column_type(st, i);
                if (t == SQLITE_INTEGER) row += std::to_string(sqlite3_column_int64(st, i));
                else if (t == SQLITE_FLOAT) row += std::to_string(sqlite3_column_double(st, i));
                else row += json_str(reinterpret_cast<const char*>(sqlite3_column_text(st, i)));
            }
            std::printf("%s]\n", row.c_str());
        }
        const bool ok = rc == SQLITE_DONE;
        if (!ok) std::fprintf(stderr, "%s\n", sqlite3_errmsg(d));
        std::printf("{\"changes\":%d,\"last_id\":%lld}\n", sqlite3_changes(d), static_cast<long long>(sqlite3_last_insert_rowid(d)));
        sqlite3_finalize(st);
        sqlite3_close(d);
        return ok ? 0 : 1;
    }
    std::fprintf(stderr, "usage: th_db status | sql \"STATEMENT\"   [--data DIR]\n");
    return 2;
}
