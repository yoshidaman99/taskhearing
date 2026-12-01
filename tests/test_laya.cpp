// Laya unit tests that need no GPU: text pass, word diff, database, learning rules from fixes,
// recall, and the data-folder protections.

#include <windows.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

#include <sqlite3.h>

#include "laya/db.h"
#include "laya/files.h"
#include "laya/memory.h"
#include "laya/store.h"
#include "laya/text.h"

using namespace th::laya;
namespace fs = std::filesystem;

static int g_failures = 0, g_checks = 0;
#define CHECK(cond, ...)                                                  \
    do {                                                                  \
        ++g_checks;                                                       \
        if (!(cond)) {                                                    \
            ++g_failures;                                                 \
            std::printf("  FAIL %s:%d  %s  ", __FILE__, __LINE__, #cond); \
            std::printf(__VA_ARGS__);                                     \
            std::printf("\n");                                            \
        }                                                                 \
    } while (0)
#define EQ(a, b) CHECK((a) == (b), "got '%s'", std::string(a).c_str())

static void test_text() {
    std::printf("text: fillers, tags, words\n");
    EQ(strip_fillers("Um, so I think, uh, we go."), "So I think, we go.");
    EQ(strip_fillers("I think, um."), "I think.");
    EQ(strip_fillers("Okay. Uh, let's go"), "Okay. Let's go");
    EQ(strip_fillers("Uh-huh, that works"), "Uh-huh, that works");
    EQ(strip_fillers("um"), "");
    EQ(strip_tags("[Music] We out *cough* now (laughs) (see below)."), "We out now (see below).");
    CHECK(same_words("um I ain't going", "I ain't going."), "fillers/punctuation should not count");
    CHECK(!same_words("ion know", "I don't know."), "a changed word should count");
    const auto w = norm_words("Don\xE2\x80\x99t say Zo\xC3\xAB's name");
    CHECK(w.size() == 4 && w[0] == "don't" && w[2] == "zo\xC3\xAB's", "got %zu words", w.size());
}

static void test_diff_replace() {
    std::printf("text: word diff and phrase replace\n");
    const auto h = diff_words(norm_words("let's meet on website at noon"), norm_words("Let's meet on Wednesday at noon."));
    CHECK(h.size() == 1 && h[0].a0 == 3 && h[0].a1 == 4 && h[0].b0 == 3 && h[0].b1 == 4, "hunks %zu", h.size());
    std::string s = "Eon know. Did eon say that?";
    CHECK(replace_phrase(s, "eon", "ion") == 2, "two replacements");
    EQ(s, "Ion know. Did ion say that?");
    std::string t = "that's facts no cab";
    replace_phrase(t, "no cab", "no cap");
    EQ(t, "that's facts no cap");
    std::string u = "no no";  // replacement containing the phrase must not loop
    CHECK(replace_phrase(u, "no", "no cap") == 2, "loop guard");
    CHECK(contains_phrase("We Out, now!", "we out"), "case/punctuation-insensitive match");
}

static void test_noise() {
    std::printf("noise: mark a line, every copy hidden, export skips it, remove\n");
    Store db;
    std::string err;
    CHECK(db.open(":memory:", err), "%s", err.c_str());
    Line l;
    l.source = "me";
    l.raw = "You.";
    const auto a = db.add_line(l);
    l.raw = "you";
    const auto b = db.add_line(l);
    l.raw = "You know what I mean.";
    const auto c = db.add_line(l);
    db.set_clean(c, "You know what I mean.", true, "none");
    db.set_clean(a, "You.", true, "none");
    const auto rev0 = db.revision();
    CHECK(db.set_noise(a, "quiet room"), "mark noise");
    CHECK(db.revision() > rev0, "noise is a lesson (the listener reloads)");
    const auto n = db.noise();
    CHECK(n.size() == 1 && n[0].phrase == "you" && n[0].note == "quiet room" && n[0].example == "You.", "noise list %zu", n.size());
    CHECK(db.line(b)->status == "noise", "a copy with the same words is noise too");
    CHECK(db.line(c)->status != "noise", "a longer line is not");
    const auto r = db.recent(10);
    CHECK(r.size() == 1 && r[0].id == c, "recent hides noise (%zu)", r.size());
    const auto f = std::filesystem::temp_directory_path() / "th_noise_export.jsonl";
    CHECK(db.export_training(f) == 1, "export skips noise");
    std::filesystem::remove(f);
    CHECK(db.add_noise_hit("you") && db.noise()[0].hits == 1, "hit counted");
    CHECK(db.remove_noise("you") && db.noise().empty(), "remove");
}

static void test_store() {
    std::printf("store: lines, statuses, rules, vocab, revision, export\n");
    Store db;
    std::string err;
    CHECK(db.open(":memory:", err), "%s", err.c_str());
    const auto rev0 = db.revision();
    Line l;
    l.source = "me";
    l.raw = "um eon know";
    const auto id = db.add_line(l);
    CHECK(id > 0, "insert");
    CHECK(db.set_clean(id, "Eon know.", false, "none"), "set clean");
    CHECK(db.revision() == rev0, "a new transcript line is not a lesson");
    CHECK(db.set_ok(id), "accept");
    CHECK(db.set_fixed(id, "Ion know.", "ion = I don't"), "fix");
    CHECK(!db.set_ok(id), "a fixed line can't go back to ok");
    CHECK(db.revision() > rev0, "a fix is a lesson");
    const auto back = db.line(id);
    CHECK(back && back->status == "fixed" && back->fixed == "Ion know." && back->clean == "Eon know.", "round trip");
    Rule r{0, "heard", "eon", "ion", "hint", 0, 0, id};
    const Rule a = db.add_rule(r), b = db.add_rule(r);
    CHECK(a.id == b.id && b.sends == 2, "same rule counted twice (sends %d)", b.sends);
    CHECK(db.add_vocab("Kiara", "you") && !db.add_vocab("kiara", "fix"), "vocab is case-insensitive unique");
    const fs::path tmp = fs::temp_directory_path() / "th_laya_export_test.jsonl";
    CHECK(db.export_training(tmp) == 1, "export");
    std::ifstream in(tmp);
    std::string line;
    std::getline(in, line);
    CHECK(line.find("\"weight\":10") != std::string::npos && line.find("Ion know.") != std::string::npos, "%s", line.c_str());
    in.close();
    fs::remove(tmp);
}

static void test_learning() {
    std::printf("memory: learn from fixes, recall on the next similar line\n");
    Store db;
    std::string err;
    db.open(":memory:", err);
    Memory mem(db);
    mem.refresh();

    // Whisper misheard a word, Laya kept it: a "heard" rule (hint), and the word goes to Whisper.
    Lesson l1 = mem.teach("let's link up website after work", "Let's link up website after work.",
                          "Let's link up Wednesday after work.", "");
    CHECK(l1.rules.size() == 1 && l1.rules[0].kind == "heard" && l1.rules[0].wrong == "website" &&
              l1.rules[0].right == "Wednesday" && l1.rules[0].mode == "hint",
          "rules %zu", l1.rules.size());
    CHECK(l1.vocab_added.size() == 1 && l1.vocab_added[0] == "Wednesday", "vocab");

    // Laya formalized slang that was right in the raw line: a "keep" rule, enforced.
    Lesson l2 = mem.teach("ion even know bro", "I don't even know, bro.", "Ion even know, bro.", "ion = I don't");
    CHECK(l2.rules.size() == 1 && l2.rules[0].kind == "keep" && l2.rules[0].wrong == "i don't" &&
              l2.rules[0].right == "Ion" && l2.rules[0].mode == "always",
          "rules %zu", l2.rules.size());

    // A pure rewrite teaches no rule (kept as an example only).
    Lesson l3 = mem.teach("can you like send me the thing you know the one from earlier",
                          "Can you send me the thing from earlier?",
                          "Could you forward the slide deck Marcus shared this morning?", "");
    CHECK(l3.rules.empty(), "rewrite made %zu rules", l3.rules.size());

    // Grammar-only word changes don't become rules or Whisper words.
    Lesson l5 = mem.teach("Eon even knows why", "Eon even knows why.", "Ion even know why.", "");
    CHECK(l5.rules.size() == 1 && l5.rules[0].wrong == "eon", "rules %zu", l5.rules.size());
    CHECK(l5.vocab_added.size() == 1 && l5.vocab_added[0] == "Ion", "vocab %zu", l5.vocab_added.size());

    // Recall: the website rule fires on a line with "website", with its example first.
    Recall r = mem.recall("the game is on website night");
    CHECK(r.rules.size() == 1 && r.rules[0].right == "Wednesday", "rules %zu", r.rules.size());
    CHECK(!r.examples.empty() && r.examples[0].fixed == "Let's link up Wednesday after work.", "examples %zu",
          r.examples.size());
    // Hints aren't enforced in code: a real "website" stays for Laya to judge.
    EQ(mem.enforce_after("check the website", "Check the website.", mem.recall("check the website")), "Check the website.");

    // Keep rule: put "ion" back if Laya drops it again.
    Recall k = mem.recall("ion think he coming");
    EQ(mem.enforce_after("ion think he coming", "I don't think he's coming.", k), "Ion think he's coming.");
    // ...but leave a real "I don't" alone when the speaker didn't say "ion".
    Recall k2 = mem.recall("i don't think so");
    EQ(mem.enforce_after("i don't think so", "I don't think so.", k2), "I don't think so.");

    // The same heard fix sent twice becomes "always": replaced in code before and after Laya.
    Lesson l4 = mem.teach("see you website", "See you website.", "See you Wednesday.", "");
    CHECK(l4.rules.size() == 1 && l4.rules[0].mode == "always" && l4.rules[0].sends == 2, "mode %s",
          l4.rules.empty() ? "-" : l4.rules[0].mode.c_str());
    Recall a = mem.recall("website works for me");
    EQ(mem.apply_before("website works for me", a), "Wednesday works for me");

    // Similar-fix search: unrelated lines get no examples.
    CHECK(mem.recall("what time does the store close").examples.empty(), "unrelated line got examples");
    // Anything learned elsewhere (another process writes the same file) is picked up by refresh().
    CHECK(!mem.refresh(), "nothing new");
    db.add_vocab("Kiara", "you");
    CHECK(mem.refresh(), "vocab change triggers reload");
}

static void test_files() {
    std::printf("files: root model hash, read-only, adapter registry\n");
    const fs::path dir = fs::temp_directory_path() / "th_laya_files_test";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir / "adapters" / "laya" / "v001");
    const fs::path model = dir / "model.gguf";
    { std::ofstream(model, std::ios::binary) << "abc"; }
    std::string err;
    EQ(sha256_file(model, err), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    const fs::path manifest = dir / "manifest.tsv";
    ModelCheck c1 = check_root_model(model, manifest);
    CHECK(c1.ok && c1.note.rfind("hashed", 0) == 0, "%s", c1.note.c_str());
    ModelCheck c2 = check_root_model(model, manifest);
    CHECK(c2.ok && c2.note == "unchanged" && c2.sha256 == c1.sha256, "%s", c2.note.c_str());
    CHECK(GetFileAttributesW(model.c_str()) & FILE_ATTRIBUTE_READONLY, "root set read-only");

    AdapterChoice none = active_adapter(dir / "adapters", "laya", c1.sha256);
    CHECK(none.file.empty() && none.version == "none", "%s", none.note.c_str());
    { std::ofstream(dir / "adapters" / "laya" / "active.txt") << "v001\n"; }
    { std::ofstream(dir / "adapters" / "laya" / "v001" / "adapter.gguf") << "x"; }
    { std::ofstream(dir / "adapters" / "laya" / "v001" / "info.txt") << "base_sha256=" << c1.sha256 << "\n"; }
    AdapterChoice ok = active_adapter(dir / "adapters", "laya", c1.sha256);
    CHECK(!ok.file.empty() && ok.version == "v001", "%s", ok.note.c_str());
    AdapterChoice other = active_adapter(dir / "adapters", "laya", std::string(64, '0'));
    CHECK(other.file.empty(), "adapter for another base must not load: %s", other.note.c_str());

    SetFileAttributesW(model.c_str(), FILE_ATTRIBUTE_NORMAL);
    fs::remove_all(dir, ec);
}

// Phase 8: the database file and its WAL hold no readable text, reopen works, an old plain
// database is encrypted in place, and a different key cannot open it.
static std::string file_bytes(const fs::path& f) {
    std::ifstream in(f, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

static void test_encryption() {
    std::printf("database: encrypted on disk (SQLite3MC + DPAPI key)\n");
    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    const fs::path dir = fs::path(tmp) / ("th_enc_test_" + std::to_string(GetCurrentProcessId()));
    std::error_code ec;
    fs::remove_all(dir, ec);
    const fs::path db = dir / "taskhearing.db";
    const std::string marker = "PurpleElephantContract42";
    {
        Store s;
        std::string err;
        CHECK(s.open(db, err), "open: %s", err.c_str());
        Line l;
        l.at = "2026-11-26 10:00:00";
        l.source = "me";
        l.raw = "send the " + marker + " today";
        CHECK(s.add_line(l) > 0, "add line");
        // While open: the WAL file must not leak the text either.
        const std::string wal = file_bytes(fs::path(db.string() + "-wal"));
        CHECK(wal.find(marker) == std::string::npos, "marker readable in the WAL");
    }
    CHECK(fs::exists(dir / "taskhearing.key"), "key file made");
    CHECK(!is_plain_sqlite(db), "file starts with the plain SQLite header");
    CHECK(file_bytes(db).find(marker) == std::string::npos, "marker readable in the database file");
    CHECK(file_bytes(dir / "taskhearing.key").size() > 100, "key file is a DPAPI blob, not 32 raw bytes");
    {
        Store s;
        std::string err;
        CHECK(s.open(db, err), "reopen: %s", err.c_str());
        const auto r = s.recent(5);
        CHECK(r.size() == 1 && r[0].raw.find(marker) != std::string::npos, "reopen reads the line back");
    }

    // An old plain database (as built before Phase 8) is encrypted in place, data kept.
    const fs::path old_dir = dir / "old";
    fs::create_directories(old_dir, ec);
    const fs::path old_db = old_dir / "taskhearing.db";
    {
        sqlite3* p = nullptr;
        sqlite3_open_v2(path_utf8(old_db).c_str(), &p, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr);
        sqlite3_exec(p, ("PRAGMA journal_mode=WAL; CREATE TABLE notes(t TEXT); INSERT INTO notes VALUES('" + marker + "');").c_str(),
                     nullptr, nullptr, nullptr);
        sqlite3_close(p);
    }
    CHECK(is_plain_sqlite(old_db), "test setup: plain database");
    {
        Store s;
        std::string err;
        CHECK(s.open(old_db, err), "migrate: %s", err.c_str());
    }
    CHECK(!is_plain_sqlite(old_db), "old database still plain after opening");
    CHECK(file_bytes(old_db).find(marker) == std::string::npos, "old text still readable after migration");
    CHECK(!fs::exists(old_db.string() + ".plain-backup"), "plain backup left behind");
    {
        std::string err;
        sqlite3* d = open_database(old_db, err);
        CHECK(d != nullptr, "open migrated: %s", err.c_str());
        std::string got;
        sqlite3_exec(d, "SELECT t FROM notes", [](void* o, int, char** v, char**) {
            *static_cast<std::string*>(o) = v[0] ? v[0] : "";
            return 0;
        }, &got, nullptr);
        EQ(got, marker);
        sqlite3_close(d);
    }

    // Another key (as if the files were copied to another PC/user) cannot open it.
    const fs::path other = dir / "other";
    fs::create_directories(other, ec);
    fs::copy_file(db, other / "stolen.db", ec);  // a different key gets made for this folder
    {
        std::string err;
        sqlite3* d = open_database(other / "stolen.db", err);
        CHECK(d == nullptr, "opened with the wrong key");
        CHECK(err.find("couldn't unlock") != std::string::npos, "error: %s", err.c_str());
    }
    fs::remove_all(dir, ec);
}

static std::string first_text(sqlite3* d, const char* sql) {
    std::string got;
    sqlite3_exec(d, sql, [](void* o, int, char** v, char**) {
        *static_cast<std::string*>(o) = v[0] ? v[0] : "";
        return 0;
    }, &got, nullptr);
    return got;
}

// What went wrong on 2026-11-26: taskhearing.key was replaced by another key (and could also go
// missing). The data must come back from the saved key copies, a new key must never be made next
// to a database, and the daily backup must open with the same key.
static void test_key_recovery() {
    std::printf("database: key copies, recovery, backups\n");
    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    const fs::path dir = fs::path(tmp) / ("th_key_test_" + std::to_string(GetCurrentProcessId()));
    std::error_code ec;
    fs::remove_all(dir, ec);
    const fs::path db = dir / "taskhearing.db";
    const std::string marker = "TaskThatMustSurvive";
    {
        std::string err;
        sqlite3* d = open_database(db, err);
        CHECK(d != nullptr, "create: %s", err.c_str());
        sqlite3_exec(d, ("PRAGMA journal_mode=WAL; CREATE TABLE tasks(t TEXT); INSERT INTO tasks VALUES('" + marker + "');").c_str(),
                     nullptr, nullptr, nullptr);
        sqlite3_close(d);
    }
    int copies = 0;
    for (auto& e : fs::directory_iterator(dir / "keys", ec)) copies += e.path().extension() == ".key";
    CHECK(copies == 1, "key copies in data\\keys: %d", copies);
    const std::string right_key = file_bytes(dir / "taskhearing.key");

    // 1. taskhearing.key replaced by another one (made for a different folder).
    {
        const fs::path elsewhere = dir / "elsewhere";
        std::string hex, err;
        CHECK(database_key(elsewhere, hex, err), "other key: %s", err.c_str());
        fs::copy_file(elsewhere / "taskhearing.key", dir / "taskhearing.key", fs::copy_options::overwrite_existing, ec);
        CHECK(file_bytes(dir / "taskhearing.key") != right_key, "test setup: key replaced");
        sqlite3* d = open_database(db, err);
        CHECK(d != nullptr, "recover replaced key: %s", err.c_str());
        if (d) EQ(first_text(d, "SELECT t FROM tasks"), marker);
        sqlite3_close(d);
        CHECK(file_bytes(dir / "taskhearing.key") == right_key, "the right key is put back as taskhearing.key");
        fs::remove_all(elsewhere, ec);
    }
    // 2. taskhearing.key deleted: no new key is made; the saved copy comes back.
    {
        fs::remove(dir / "taskhearing.key", ec);
        std::string err;
        sqlite3* d = open_database(db, err);
        CHECK(d != nullptr, "recover missing key: %s", err.c_str());
        if (d) EQ(first_text(d, "SELECT t FROM tasks"), marker);
        sqlite3_close(d);
        CHECK(file_bytes(dir / "taskhearing.key") == right_key, "missing key restored");
    }
    // 3. key and its copies all gone: refuse, and write nothing new.
    {
        const fs::path lost = dir / "lost";
        fs::create_directories(lost, ec);
        fs::copy_file(db, lost / "taskhearing.db", ec);
        std::string err;
        sqlite3* d = open_database(lost / "taskhearing.db", err);
        CHECK(d == nullptr, "opened without its key");
        CHECK(!fs::exists(lost / "taskhearing.key"), "a new key was made next to the database");
        CHECK(err.find("missing") != std::string::npos, "error: %s", err.c_str());
    }
    // 4. Daily backup: an encrypted copy that opens with the same key and has the data.
    {
        std::string err;
        CHECK(backup_daily(db, 7, err), "backup: %s", err.c_str());
        fs::path copy;
        for (auto& e : fs::directory_iterator(dir / "backups", ec))
            if (e.path().extension() == ".db") copy = e.path();
        CHECK(!copy.empty(), "no daily backup file");
        CHECK(!is_plain_sqlite(copy) && file_bytes(copy).find(marker) == std::string::npos, "backup is not encrypted");
        const fs::path check = dir / "check";
        fs::create_directories(check, ec);
        fs::copy_file(copy, check / "taskhearing.db", ec);
        fs::copy_file(copy.string() + ".key", check / "taskhearing.key", ec);
        sqlite3* d = open_database(check / "taskhearing.db", err);
        CHECK(d != nullptr, "open backup: %s", err.c_str());
        if (d) EQ(first_text(d, "SELECT t FROM tasks"), marker);
        sqlite3_close(d);
        CHECK(backup_daily(db, 7, err), "second backup the same day: %s", err.c_str());
    }
    fs::remove_all(dir, ec);
}

// Meetings: only the ones you start are meetings (all-day listening is not); notes saved; your
// rewrites kept as lessons; delete keeps lines you corrected.
static void test_meetings() {
    std::printf("meetings\n");
    Store db;
    std::string err;
    CHECK(db.open(":memory:", err), "%s", err.c_str());
    auto add = [&](const char* session, const char* who, double at, const char* text, const char* status = "auto") {
        Line l;
        l.session = session;
        l.source = who;
        l.start_s = at;
        l.raw = text;
        l.clean = text;
        l.status = status;
        l.at = std::string(session).substr(0, 17) + "00";
        return db.add_line(l);
    };
    add("2026-11-26 10:00:00", "them", 5, "We need the numbers by Friday.");
    add("2026-11-26 10:00:00", "me", 60, "I will send them Thursday.");
    const auto fixed = add("2026-11-26 10:00:00", "me", 90, "Thanks every one.", "fixed");
    add("2026-11-25 09:00:00", "me", 3, "Short call.");
    add("", "manual", 0, "Typed line, no meeting.");
    add("2026-11-26 08:00:00", "them", 1, "All-day listening, not a meeting.");
    CHECK(db.meetings().empty(), "listening runs are not meetings");
    CHECK(db.start_meeting("2026-11-25 09:00:00", ""), "start 1");
    CHECK(db.end_meeting("2026-11-25 09:00:00", "2026-11-25 09:20:00"), "end 1");
    CHECK(db.start_meeting("2026-11-26 10:00:00", "Budget"), "start 2");

    auto run = db.running_meeting();
    CHECK(run && run->session == "2026-11-26 10:00:00" && run->running && run->title == "Budget", "running meeting");

    auto ms = db.meetings();
    CHECK(ms.size() == 2, "%zu meetings", ms.size());
    CHECK(ms.size() == 2 && ms[0].session == "2026-11-26 10:00:00", "newest first");
    CHECK(ms.size() == 2 && ms[0].lines == 3 && ms[0].me == 2 && ms[0].them == 1, "counts");
    CHECK(ms.size() == 2 && !ms[1].running && ms[1].ended == "2026-11-25 09:20:00" &&
          ms[1].seconds > 1199 && ms[1].seconds < 1201, "ended meeting: 20 minutes");
    CHECK(db.end_meeting("2026-11-26 10:00:00", "2026-11-26 10:30:00") && !db.running_meeting(), "ended");
    CHECK(db.set_meeting_times("2026-11-26 10:00:00", "2026-11-26 10:05:00", "2026-11-26 10:30:00"), "times");
    ms = db.meetings();
    CHECK(ms.size() == 2 && ms[0].started == "2026-11-26 10:05:00" && ms[0].seconds > 1499 && ms[0].seconds < 1501,
          "edited start: 25 minutes");
    CHECK(db.session_lines("2026-11-26 10:00:00").size() == 3, "lines in order");

    Meeting m = ms[0];
    m.summary = "They asked for numbers.";
    m.points = "Numbers due Friday";
    m.people = "Sam";
    CHECK(db.save_meeting(m), "save");
    auto back = db.meeting(m.session);
    CHECK(back && back->summary == "They asked for numbers." && back->people == "Sam", "saved summary and people");

    CHECK(db.summary_lesson_count() == 0, "no lessons yet");
    CHECK(db.add_summary_lesson(m.session, "Laya's version", "Your version"), "lesson");
    CHECK(db.add_summary_lesson(m.session, "Laya 2", "You 2"), "lesson 2");
    auto ls = db.summary_lessons(5);
    CHECK(ls.size() == 2 && ls[0].second == "You 2", "newest lesson first");

    CHECK(db.delete_meeting(m.session), "delete");
    CHECK(!db.meeting(m.session), "meeting gone");
    auto kept = db.line(fixed);
    CHECK(kept && kept->status == "fixed" && kept->session.empty(), "your correction is kept for Laya");
    CHECK(db.summary_lesson_count() == 2, "lessons kept after delete");
}

// People, voices and search: name a voice, label lines, find words by person.
static void test_people() {
    std::printf("people and search\n");
    Store db;
    std::string err;
    CHECK(db.open(":memory:", err), "%s", err.c_str());
    auto add = [&](const char* session, const char* who, const char* text, const char* tag = "") {
        Line l;
        l.session = session;
        l.source = who;
        l.raw = text;
        l.clean = text;
        l.at = std::string(session);
        const auto id = db.add_line(l);
        if (*tag) db.set_line_voice(id, {1.0f, 0.0f}, tag, 0);
        return id;
    };
    const auto a = add("2026-11-26 10:00:00", "them", "The budget is due Friday.", "Speaker 1");
    const auto b = add("2026-11-26 10:00:00", "them", "I'll check the numbers.", "Speaker 2");
    add("2026-11-26 10:00:00", "me", "Send me the budget.");
    add("2026-11-26 10:00:00", "them", "Budget looks fine.", "Speaker 1");

    const auto sam = db.person_id("Sam", true);
    CHECK(sam > 0 && db.person_id("sam", false) == sam, "names ignore case");
    CHECK(db.person_id("", true) == 0, "no empty names");
    const auto ids = db.run_lines("2026-11-26 10:00:00", "Speaker 1");
    CHECK(ids.size() == 2, "Speaker 1 said 2 lines (%zu)", ids.size());
    for (auto id : ids) db.set_line_person(id, sam);
    CHECK(db.run_lines("2026-11-26 10:00:00", "").size() == 3, "3 lines from Them");
    CHECK(db.line(a)->person_id == sam && db.line(b)->person_id == 0, "labelled");

    CHECK(db.add_voice(sam, {1.0f, 0.0f}) && db.add_voice(sam, {0.0f, 1.0f}), "two voice samples");
    auto ps = db.people();
    CHECK(ps.size() == 1 && ps[0].samples == 2 && ps[0].voice.size() == 2 && ps[0].lines == 2, "Sam's voice and lines");
    CHECK(db.line_voice(a).size() == 2, "line voiceprint kept");

    auto f = db.search_lines("budget", -1);
    CHECK(f.size() == 3, "budget said 3 times (%zu)", f.size());
    f = db.search_lines("budget", sam);
    CHECK(f.size() == 2 && f[0].person == "Sam", "Sam said budget twice");
    f = db.search_lines("budget", 0);
    CHECK(f.size() == 1 && f[0].line.source == "me", "I said budget once");
    CHECK(db.search_lines("50%", -1).empty(), "%% is a plain character");
    auto around = db.lines_around(b, 1, 1);
    CHECK(around.size() == 3 && around[1].id == b, "lines around a result");

    CHECK(db.rename_person(sam, "Samantha") && db.people()[0].name == "Samantha", "rename");
    CHECK(db.forget_voice(sam) && db.people()[0].samples == 0 && db.people()[0].voice.empty(), "forget voice");
    CHECK(db.delete_person(sam) && db.people().empty() && db.line(a)->person_id == 0, "delete: lines back to Them");
}

int main() {
    SetConsoleOutputCP(CP_UTF8);
    SetEnvironmentVariableW(L"TH_KEY_REGISTRY", L"off");
    test_encryption();
    test_key_recovery();
    test_text();
    test_diff_replace();
    test_store();
    test_noise();
    test_meetings();
    test_people();
    test_learning();
    test_files();
    std::printf("\n%d/%d checks passed\n", g_checks - g_failures, g_checks);
    return g_failures == 0 ? 0 : 1;
}
