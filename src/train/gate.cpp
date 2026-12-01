#include "train/gate.h"

#include <algorithm>
#include <cstdio>

#include "laya/laya.h"
#include "laya/text.h"
#include "tasks/dates.h"
#include "tasks/extractor.h"
#include "train/train.h"

namespace th::train {

namespace {

const char* kCandidateSlot = "candidate";

std::size_t edit_distance(const std::vector<std::string>& a, const std::vector<std::string>& b) {
    std::vector<std::size_t> prev(b.size() + 1), cur(b.size() + 1);
    for (std::size_t j = 0; j <= b.size(); ++j) prev[j] = j;
    for (std::size_t i = 1; i <= a.size(); ++i) {
        cur[0] = i;
        for (std::size_t j = 1; j <= b.size(); ++j)
            cur[j] = std::min({prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + (a[i - 1] == b[j - 1] ? 0 : 1)});
        std::swap(prev, cur);
    }
    return prev[b.size()];
}

std::string fmt(double v) {
    char b[32];
    std::snprintf(b, sizeof(b), "%.1f", v);
    return b;
}

}  // namespace

std::string Score::text() const {
    std::string s = fmt(main);
    if (fixes) s += ", fixes " + std::to_string(fixes_ok) + "/" + std::to_string(fixes);
    return s;
}

Score score_laya(engine::Llm& llm, const std::string& slot, const std::vector<tasks::Json>& holdout,
                 const std::vector<laya::Line>& corrections) {
    Score s;
    double acc = 0;
    for (const tasks::Json& c : holdout) {
        const laya::CleanResult r = laya::Laya::clean_plain(llm, c.text("raw"), slot);
        s.ms += r.ms;
        const auto ref = laya::norm_words(c.text("clean_ref"));
        const auto got = laya::norm_words(r.clean);
        const double err = static_cast<double>(edit_distance(got, ref)) / static_cast<double>(std::max<std::size_t>(1, ref.size()));
        acc += std::max(0.0, 1.0 - err);
        ++s.cases;
    }
    s.main = s.cases ? 100.0 * acc / s.cases : 0;
    // Your most recent 100 corrections: the same words as your fix (punctuation and case aside).
    const std::size_t from = corrections.size() > 100 ? corrections.size() - 100 : 0;
    for (std::size_t i = from; i < corrections.size(); ++i) {
        const laya::CleanResult r = laya::Laya::clean_plain(llm, corrections[i].raw, slot);
        s.ms += r.ms;
        ++s.fixes;
        s.fixes_ok += laya::same_words(r.clean, corrections[i].fixed);
    }
    return s;
}

Score score_tasks(engine::Llm& llm, const std::string& slot, const std::vector<tasks::Json>& holdout) {
    Score s;
    tasks::Extractor ex(llm);
    ex.slot = slot;
    const tasks::LocalTime now = *tasks::parse_local("2026-11-26 10:00");  // the answer key's "today"
    int tp = 0, fp = 0, fn = 0;
    for (const tasks::Json& c : holdout) {
        const std::vector<tasks::SpokenLine> lines = {{1, "me", c.text("clean_ref")}};
        const tasks::ExtractResult r = ex.extract(lines, now);
        s.ms += r.ms;
        ++s.cases;
        std::vector<bool> used(r.tasks.size(), false);
        for (const tasks::Json& g : c["tasks"].arr) {
            int hit = -1;
            for (std::size_t i = 0; i < r.tasks.size() && hit < 0; ++i) {
                if (used[i]) continue;
                const std::string title = " " + laya::join(laya::norm_words(r.tasks[i].title)) + " ";
                bool all = true;
                for (const tasks::Json& k : g["keywords"].arr) all = all && title.find(laya::join(laya::norm_words(k.str))) != std::string::npos;
                if (all) hit = static_cast<int>(i);
            }
            if (hit < 0) {
                ++fn;
                continue;
            }
            used[static_cast<std::size_t>(hit)] = true;
            ++tp;
        }
        for (bool u : used) fp += !u;
    }
    const double p = tp + fp ? 100.0 * tp / (tp + fp) : 100, rc = tp + fn ? 100.0 * tp / (tp + fn) : 100;
    s.main = p + rc > 0 ? 2 * p * rc / (p + rc) : 0;
    return s;
}

GateResult run_gate(engine::Llm& llm, const std::string& slot, const std::filesystem::path& candidate,
                    const std::vector<tasks::Json>& holdout, const std::vector<laya::Line>& corrections) {
    GateResult g;
    if (holdout.empty()) {
        g.error = "no held-out cases";
        return g;
    }
    if (!llm.set_adapter(kCandidateSlot, candidate, g.error)) return g;
    const bool laya = slot == "laya";
    if (laya) {
        g.now = score_laya(llm, slot, holdout, corrections);
        g.candidate = score_laya(llm, kCandidateSlot, holdout, corrections);
    } else {
        g.now = score_tasks(llm, slot, holdout);
        g.candidate = score_tasks(llm, kCandidateSlot, holdout);
    }
    std::string ignore;
    llm.set_adapter(kCandidateSlot, {}, ignore);
    g.ran = true;
    const double tolerance = laya ? 1.0 : 2.0;
    const bool main_ok = g.candidate.main >= g.now.main - tolerance;
    const bool fixes_ok = g.candidate.fixes_ok >= g.now.fixes_ok;
    g.pass = main_ok && fixes_ok;
    g.summary = std::string(laya ? "word accuracy " : "task F1 ") + fmt(g.now.main) + " -> " + fmt(g.candidate.main);
    if (g.now.fixes) g.summary += ", your fixes " + std::to_string(g.now.fixes_ok) + "/" + std::to_string(g.now.fixes) + " -> " +
                                  std::to_string(g.candidate.fixes_ok) + "/" + std::to_string(g.candidate.fixes);
    g.summary += g.pass ? ": passed" : (!main_ok ? ": worse on held-out cases, kept the current one" : ": forgot some of your fixes, kept the current one");
    return g;
}

Recorded record_candidate(const std::filesystem::path& adapters, const std::string& slot, const std::filesystem::path& worker_out,
                          const tasks::Json& worker_result, const GateResult& gate, const std::string& base_sha256,
                          int user_examples, bool force) {
    Recorded r;
    r.version = next_version(adapters, slot);
    auto num = [&](const char* k) {
        const tasks::Json& v = worker_result[k];
        if (v.type != tasks::Json::Type::Number) return v.str;
        char b[32];
        std::snprintf(b, sizeof(b), "%g", v.num);
        return std::string(b);
    };
    std::map<std::string, std::string> info = {
        {"base_sha256", base_sha256},
        {"created", laya::now_local()},
        {"examples", num("examples")},
        {"user_examples", std::to_string(user_examples)},
        {"steps", num("steps")},
        {"final_loss", num("final_loss")},
        {"peak_vram_mb", num("peak_vram_mb")},
        {"minutes", num("minutes")},
        {"score_before", gate.now.text()},
        {"score", gate.candidate.text()},
        {"gate", gate.summary},
        {"status", gate.pass ? "passed" : (force ? "forced" : "rejected")},
    };
    if (!install(adapters, slot, r.version, worker_out, info, r.error)) return r;
    r.ok = true;
    if (gate.pass || force) {
        if (!set_active(adapters, slot, r.version, gate.pass ? "trained, gate passed" : "trained, gate skipped (forced)", r.error)) {
            r.ok = false;
            return r;
        }
        r.activated = true;
    }
    return r;
}

}  // namespace th::train
