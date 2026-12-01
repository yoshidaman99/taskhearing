// th_laya: Phase 3 tool for Laya v1 (until the Phase 4 UI has a "Send to Laya" button).
//
//   th_laya list [N]                     last N sentences (raw = what Whisper heard, clean = Laya's)
//   th_laya fix ID "corrected" [--note "..."]   Send to Laya: Laya learns it from the next sentence
//   th_laya ok ID                        mark a sentence correct
//   th_laya teach "heard" "corrected" [--note "..."]   teach a fix with no recorded sentence
//   th_laya rules                        what Laya learned from your fixes
//   th_laya rule ID hint|always|off      change how a rule is used
//   th_laya vocab [add WORD | del WORD]  words and names also given to Whisper as hints
//   th_laya export FILE.jsonl            training data for Phase 7 (fixes weigh 10x)
//   th_laya status                       data folder, root model hashes, adapter versions
//   th_laya try "raw line" [--show-prompt]   run Laya on one line with what she knows now
//   th_laya eval [CASES.jsonl]           Phase 3 check: a corrected mistake doesn't repeat
//
// --data DIR uses another data folder (default %LOCALAPPDATA%\TaskHearing).

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include "laya/app_setup.h"
#include "laya/files.h"
#include "laya/laya.h"
#include "laya/memory.h"
#include "laya/store.h"
#include "laya/text.h"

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

void print_lesson(const Lesson& l) {
    if (l.rules.empty()) std::printf("Saved. No word rule (kept as an example for similar lines).\n");
    for (const Rule& r : l.rules) {
        if (r.kind == "heard")
            std::printf("Learned: heard \"%s\" -> \"%s\"  [%s%s]\n", r.wrong.c_str(), r.right.c_str(), r.mode.c_str(),
                        r.mode == "always" ? ", replaced in code from now on" : ", hint to Laya");
        else
            std::printf("Learned: keep \"%s\", never \"%s\"  [%s]\n", r.right.c_str(), r.wrong.c_str(), r.mode.c_str());
    }
    for (const auto& w : l.vocab_added) std::printf("Added to Whisper's word list: %s\n", w.c_str());
    std::printf("Takes effect on the next sentence.\n");
}

// Minimal JSON-lines reader for the eval cases: flat objects with string values.
std::map<std::string, std::string> parse_flat_json(const std::string& line) {
    std::map<std::string, std::string> out;
    std::size_t p = 0;
    auto read_str = [&](std::string& s) {
        p = line.find('"', p);
        if (p == std::string::npos) return false;
        for (++p; p < line.size() && line[p] != '"'; ++p) {
            if (line[p] == '\\' && p + 1 < line.size()) ++p;
            s += line[p];
        }
        ++p;
        return true;
    };
    while (true) {
        std::string k, v;
        if (!read_str(k)) break;
        p = line.find(':', p);
        if (p == std::string::npos || !read_str(v)) break;
        out[k] = v;
    }
    return out;
}

struct Loaded {
    th::engine::Engine engine;
    std::map<std::string, std::string> versions;
};

bool load_llm(const AppPaths& paths, Loaded& L) {
    auto log = [](const std::string& s) { std::printf("%s\n", s.c_str()); };
    th::engine::EngineConfig cfg = make_engine_config(paths, log, &L.versions);
    cfg.load_whisper = false;
    std::string err;
    if (!L.engine.start(cfg, log, err) || !L.engine.llm()) {
        std::fprintf(stderr, "Couldn't load the language model: %s\n", err.empty() ? "no room on the GPU" : err.c_str());
        return false;
    }
    std::printf("\n");
    return true;
}

bool passes(const std::string& text, const std::string& expect, const std::string& forbid) {
    return (expect.empty() || contains_phrase(text, join(norm_words(expect)))) &&
           (forbid.empty() || !contains_phrase(text, join(norm_words(forbid))));
}

int eval(const AppPaths& paths, const fs::path& cases_file) {
    std::vector<std::map<std::string, std::string>> cases;
    std::ifstream in(cases_file);
    for (std::string line; std::getline(in, line);)
        if (line.find('{') != std::string::npos) cases.push_back(parse_flat_json(line));
    if (cases.empty()) {
        std::fprintf(stderr, "No cases in %s\n", cases_file.string().c_str());
        return 1;
    }
    Loaded L;
    if (!load_llm(paths, L)) return 1;
    th::engine::Llm& llm = *L.engine.llm();

    // A. Each case alone: Laya on the new line before and after one correction of a similar line.
    std::printf("A. One correction, then a new similar line (fresh memory per case)\n\n");
    int rep_n = 0, rep_before = 0, rep_after = 0, guard_n = 0, guard_ok = 0;
    std::vector<double> ms_plain, ms_memory;
    for (const auto& c : cases) {
        const std::string kind = c.count("kind") ? c.at("kind") : "repeat";
        const std::string teach = c.at("teach"), fix = c.at("fix"), next = c.at("next");
        const std::string expect = c.count("expect") ? c.at("expect") : "", forbid = c.count("forbid") ? c.at("forbid") : "";
        const std::string note = c.count("note") ? c.at("note") : "";
        Store db;
        std::string err;
        db.open(":memory:", err);
        Memory mem(db);
        Laya laya(llm, mem);
        const CleanResult before = laya.clean(next);
        ms_plain.push_back(before.ms);
        const CleanResult taught = laya.clean(teach);
        Line l;
        l.source = "eval";
        l.raw = teach;
        l.clean = taught.clean;
        const Lesson lesson = mem.learn(db.add_line(l), fix, note);
        const CleanResult after = laya.clean(next);
        ms_memory.push_back(after.ms);
        const bool b = passes(before.clean, expect, forbid), a = passes(after.clean, expect, forbid);
        if (kind == "guard") {
            ++guard_n;
            guard_ok += a;
        } else {
            ++rep_n;
            rep_before += b;
            rep_after += a;
        }
        std::string rules;
        for (const Rule& r : lesson.rules) rules += (rules.empty() ? "" : ", ") + r.kind + " " + r.wrong + "->" + r.right;
        std::printf("[%s] %-6s %s\n  taught: %s  =>  %s   (Laya said: %s)\n  rules: %s\n  next:   %s\n  before: %s\n  after:  %s   (%d rules, %d examples, %d rejected by the check, %.0f ms)\n\n",
                    a ? "PASS" : "FAIL", kind.c_str(), expect.empty() ? "" : ("want \"" + expect + "\"").c_str(),
                    teach.c_str(), fix.c_str(), taught.clean.c_str(), rules.empty() ? "(none, example only)" : rules.c_str(),
                    next.c_str(), before.clean.c_str(), after.clean.c_str(), after.rules_used, after.examples_used, after.rules_rejected, after.ms);
    }

    // B. All corrections in one memory, then every new line: checks fixes don't bleed into each other.
    std::printf("B. All corrections in one memory, then every new line\n\n");
    Store db;
    std::string err;
    db.open(":memory:", err);
    Memory mem(db);
    Laya laya(llm, mem);
    std::map<std::string, bool> taught_already;
    for (const auto& c : cases) {
        if (taught_already[c.at("teach") + "|" + c.at("fix")]) continue;
        taught_already[c.at("teach") + "|" + c.at("fix")] = true;
        Line l;
        l.source = "eval";
        l.raw = c.at("teach");
        l.clean = laya.clean(c.at("teach")).clean;
        mem.learn(db.add_line(l), c.at("fix"), c.count("note") ? c.at("note") : "");
    }
    int all_ok = 0;
    for (const auto& c : cases) {
        const CleanResult r = laya.clean(c.at("next"));
        const bool ok = passes(r.clean, c.count("expect") ? c.at("expect") : "", c.count("forbid") ? c.at("forbid") : "");
        all_ok += ok;
        if (!ok) std::printf("  FAIL  %s  ->  %s\n", c.at("next").c_str(), r.clean.c_str());
    }
    std::printf("  %d/%zu lines right with all %zu corrections loaded (%zu rules)\n\n", all_ok, cases.size(),
                mem.examples(), mem.rule_count());

    auto med = [](std::vector<double> v) {
        std::sort(v.begin(), v.end());
        return v.empty() ? 0.0 : v[v.size() / 2];
    };
    std::printf("--- summary ---\n");
    std::printf("mistake fixed on the next similar line: %d/%d before the correction, %d/%d after   (goal: all)\n",
                rep_before, rep_n, rep_after, rep_n);
    std::printf("real words left alone (guards): %d/%d\n", guard_ok, guard_n);
    std::printf("all corrections together: %d/%zu\n", all_ok, cases.size());
    std::printf("Laya time per line: median %.0f ms with no memory, %.0f ms with memory\n", med(ms_plain), med(ms_memory));
    return rep_after == rep_n && guard_ok == guard_n ? 0 : 3;
}

int usage() {
    std::printf(
        "th_laya list [N] | fix ID \"corrected\" [--note T] | ok ID | teach \"heard\" \"corrected\" [--note T]\n"
        "        rules | rule ID hint|always|off | vocab [add W | del W] | export FILE.jsonl | status\n"
        "        try \"raw line\" [--show-prompt] | eval [CASES.jsonl]        [--data DIR]\n");
    return 2;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    std::vector<std::string> args;
    std::string note;
    bool show_prompt = false;
    for (int i = 1; i < argc; ++i) {
        const std::wstring a = argv[i];
        if (a == L"--data" && i + 1 < argc) _wputenv_s(L"TASKHEARING_DATA", argv[++i]);
        else if (a == L"--note" && i + 1 < argc) note = utf8(argv[++i]);
        else if (a == L"--show-prompt") show_prompt = true;
        else args.push_back(utf8(a));
    }
    if (args.empty()) return usage();
    const std::string cmd = args[0];
    const AppPaths paths = app_paths();

    if (cmd == "eval") {
        const fs::path cases = args.size() > 1 ? utf8_path(args[1]) : paths.project / "tests" / "data" / "laya_repeat_cases.jsonl";
        return eval(paths, cases);
    }

    Store db;
    std::string err;
    if (!db.open(paths.db, err)) {
        std::fprintf(stderr, "%s\n", err.c_str());
        return 1;
    }
    Memory mem(db);
    mem.refresh();

    if (cmd == "list") {
        const int n = args.size() > 1 ? std::max(1, std::atoi(args[1].c_str())) : 20;
        for (const Line& l : db.recent(n)) {
            const char* mark = l.status == "fixed" ? "fixed" : l.status == "ok" ? "ok" : l.clean.empty() ? "raw" : l.was_correct ? "same" : "FIX";
            std::printf("%5lld %-5s %-5s %s\n      heard: %s\n", static_cast<long long>(l.id), l.source.c_str(), mark,
                        l.at.c_str(), l.raw.c_str());
            if (!l.clean.empty()) std::printf("      Laya:  %s\n", l.clean.c_str());
            if (l.status == "fixed") std::printf("      you:   %s%s%s\n", l.fixed.c_str(), l.note.empty() ? "" : "   // ", l.note.c_str());
        }
        return 0;
    }
    if (cmd == "fix" && args.size() >= 3) {
        const auto id = std::atoll(args[1].c_str());
        if (!db.line(id)) {
            std::fprintf(stderr, "No sentence %lld (see th_laya list).\n", static_cast<long long>(id));
            return 1;
        }
        print_lesson(mem.learn(id, args[2], note));
        return 0;
    }
    if (cmd == "ok" && args.size() >= 2) {
        const bool ok = db.set_ok(std::atoll(args[1].c_str()));
        std::printf(ok ? "Marked correct.\n" : "Not changed (unknown id, or already fixed).\n");
        return ok ? 0 : 1;
    }
    if (cmd == "teach" && args.size() >= 3) {
        print_lesson(mem.teach(args[1], "", args[2], note));
        return 0;
    }
    if (cmd == "rules") {
        const auto rules = db.rules();
        if (rules.empty()) std::printf("No rules yet. Send fixes with: th_laya fix ID \"corrected\"\n");
        for (const Rule& r : rules)
            std::printf("%4lld  %-5s %-6s \"%s\" -> \"%s\"   taught %dx, used %dx\n", static_cast<long long>(r.id), r.kind.c_str(),
                        r.mode.c_str(), r.wrong.c_str(), r.right.c_str(), r.sends, r.hits);
        return 0;
    }
    if (cmd == "rule" && args.size() >= 3) {
        const std::string mode = args[2];
        if (mode != "hint" && mode != "always" && mode != "off") return usage();
        const bool ok = db.set_rule_mode(std::atoll(args[1].c_str()), mode);
        std::printf(ok ? "Rule updated; takes effect on the next sentence.\n" : "No such rule.\n");
        return ok ? 0 : 1;
    }
    if (cmd == "vocab") {
        if (args.size() >= 3 && args[1] == "add") {
            std::printf(db.add_vocab(args[2], "you") ? "Added. Whisper gets it from the next sentence.\n" : "Already there.\n");
        } else if (args.size() >= 3 && args[1] == "del") {
            std::printf(db.remove_vocab(args[2]) ? "Removed.\n" : "Not in the list.\n");
        } else {
            for (const auto& v : db.vocab()) std::printf("  %-24s (%s)\n", v.word.c_str(), v.origin == "you" ? "added by you" : "from a fix");
        }
        return 0;
    }
    if (cmd == "export" && args.size() >= 2) {
        const int n = db.export_training(utf8_path(args[1]));
        std::printf(n >= 0 ? "Wrote %d examples.\n" : "Couldn't write the file.\n", n);
        return n >= 0 ? 0 : 1;
    }
    if (cmd == "status") {
        std::printf("Data folder:   %s\nDatabase:      %s\nRoot models:   %s\n", paths.data.string().c_str(),
                    paths.db.string().c_str(), paths.engine_models.string().c_str());
        std::printf("Memory:        %zu fixes, %zu rules, %zu words for Whisper\n", mem.examples(), mem.rule_count(),
                    mem.whisper_words().size());
        std::ifstream man(paths.manifest);
        for (std::string line; std::getline(man, line);)
            std::printf("  root %s  %s\n", line.substr(0, 12).c_str(),
                        utf8_path(line.substr(line.rfind('\t') + 1)).filename().string().c_str());
        for (const char* slot : {"laya", "tasks"}) {
            std::ifstream act(paths.adapters / slot / "active.txt");
            std::string v;
            std::printf("Adapter %-5s  %s\n", slot, (act >> v) ? v.c_str() : "none (not trained yet; Phase 7)");
        }
        return 0;
    }
    if (cmd == "try" && args.size() >= 2) {
        Loaded L;
        if (!load_llm(paths, L)) return 1;
        Laya laya(*L.engine.llm(), mem);
        if (show_prompt) {
            mem.refresh();
            std::printf("--- prompt ---\n%s\n--------------\n", laya.system_prompt(mem.recall(args[1])).c_str());
        }
        const CleanResult r = laya.clean(args[1]);
        if (!r.ok) {
            std::fprintf(stderr, "Laya failed: %s\n", r.error.c_str());
            return 1;
        }
        std::printf("heard: %s\nLaya:  %s   [%s]\n(%d rules, %d similar fixes, %zu enforced in code, %.0f ms)\n", args[1].c_str(),
                    r.clean.c_str(), r.was_correct ? "correct" : "fixed", r.rules_used, r.examples_used, r.enforced.size(), r.ms);
        return 0;
    }
    return usage();
}
