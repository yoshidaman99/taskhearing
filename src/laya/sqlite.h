#pragma once
// Small RAII helper over SQLite prepared statements (SQLite3 Multiple Ciphers, see laya/db.h).

#include <windows.h>
#include <sqlite3.h>

#include <cstdint>
#include <string>
#include <vector>

namespace th::laya {

// One prepared statement, finalized on scope exit.
class Stmt {
public:
    Stmt(sqlite3* db, const char* sql) { sqlite3_prepare_v2(db, sql, -1, &s_, nullptr); }
    ~Stmt() { sqlite3_finalize(s_); }
    Stmt(const Stmt&) = delete;
    Stmt& operator=(const Stmt&) = delete;
    explicit operator bool() const { return s_ != nullptr; }

    Stmt& bind(int i, const std::string& v) {
        sqlite3_bind_text(s_, i, v.c_str(), static_cast<int>(v.size()), SQLITE_TRANSIENT);
        return *this;
    }
    Stmt& bind(int i, std::int64_t v) {
        sqlite3_bind_int64(s_, i, v);
        return *this;
    }
    Stmt& bind(int i, int v) { return bind(i, static_cast<std::int64_t>(v)); }
    Stmt& bind(int i, double v) {
        sqlite3_bind_double(s_, i, v);
        return *this;
    }
    Stmt& bind(int i, const std::vector<float>& v) {   // a voiceprint as a blob ("" when empty)
        if (v.empty()) sqlite3_bind_null(s_, i);
        else sqlite3_bind_blob(s_, i, v.data(), static_cast<int>(v.size() * sizeof(float)), SQLITE_TRANSIENT);
        return *this;
    }
    bool row() { return s_ && sqlite3_step(s_) == SQLITE_ROW; }
    bool done() { return s_ && sqlite3_step(s_) == SQLITE_DONE; }
    std::string text(int c) const {
        const auto* p = reinterpret_cast<const char*>(sqlite3_column_text(s_, c));
        return p ? std::string(p, static_cast<std::size_t>(sqlite3_column_bytes(s_, c))) : std::string();
    }
    std::int64_t i64(int c) const { return sqlite3_column_int64(s_, c); }
    double dbl(int c) const { return sqlite3_column_double(s_, c); }
    std::vector<float> floats(int c) const {
        const auto* p = static_cast<const float*>(sqlite3_column_blob(s_, c));
        const int n = sqlite3_column_bytes(s_, c) / static_cast<int>(sizeof(float));
        return p && n > 0 ? std::vector<float>(p, p + n) : std::vector<float>();
    }

private:
    sqlite3_stmt* s_ = nullptr;
};

}  // namespace th::laya
