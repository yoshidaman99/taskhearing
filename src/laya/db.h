#pragma once
// The app's database file, encrypted (PLAN.md 7): SQLite3 Multiple Ciphers in SQLCipher 4 format.
//
//   data\taskhearing.db    every page AES-256 encrypted + HMAC (no readable text in the file)
//   data\taskhearing.key   the 256-bit key, wrapped with Windows DPAPI: only your Windows login on
//                          this PC can unwrap it. Copy the two files to another PC and they stay
//                          locked. (Lose your Windows profile and the data is gone: by design.)
//
//   data\keys\             every key ever used here (also in HKCU\Software\TaskHearing\DatabaseKeys).
//                          If taskhearing.key goes missing or is replaced, the saved copy that opens
//                          the database is put back. A new key is never made next to a database.
//   data\backups\          daily encrypted copies (7 days) and Setup's copy before each update.
//
// A database made by an older build (plain SQLite) is encrypted in place the first time it is
// opened. ":memory:" databases (tests) are not encrypted.

#include <filesystem>
#include <string>

struct sqlite3;

namespace th::laya {

sqlite3* open_database(const std::filesystem::path& file, std::string& error);

// The DPAPI-wrapped key for the database in `dir` (made on first use). 64 hex characters.
bool database_key(const std::filesystem::path& dir, std::string& hex_key, std::string& error);

// An encrypted copy of the whole database (same key) at `out`, written safely (temp file, then
// rename), with the key blob beside it as `out`.key.
bool backup_database(const std::filesystem::path& file, const std::filesystem::path& out, std::string& error);

// Once a day: data\backups\taskhearing-daily-YYYY-MM-DD.db, keeping the newest `keep` days.
bool backup_daily(const std::filesystem::path& file, int keep, std::string& error);

// True if the file starts with SQLite's plain-text header (not encrypted).
bool is_plain_sqlite(const std::filesystem::path& file);

}  // namespace th::laya
