#include "laya/memory.h"

#include <algorithm>
#include <cmath>

#include "laya/text.h"

namespace th::laya {

namespace {

bool is_stopword(const std::string& w) {
    static const char* kStop[] = {"a",  "an", "the", "i",  "to", "and", "or", "no",  "yes",  "it",   "is", "in",
                                  "on", "at", "of",  "you", "he", "she", "we", "they", "that", "this", "for", "so",
                                  "be", "do", "my",  "me", "but", "if",  "not", "was", "are",  "with", "just", "by", "as", "up"};
    for (const char* s : kStop)
        if (w == s) return true;
    return false;
}

std::vector<std::string> spoken_words(const std::string& raw) { return norm_words(strip_fillers(strip_tags(raw))); }

std::vector<std::string> words_of(const std::string& norm_phrase) { return norm_words(norm_phrase); }

std::string right_norm(const Rule& r) { return join(norm_words(r.right)); }

// A changed run of words, widened by one neighbour on each side when one side is empty (an added
// or dropped word needs an anchor). Returns false if the change is too big or too vague to be a rule.
struct Change {
    std::vector<std::string> wrong, right;
    std::size_t rb0 = 0, rb1 = 0;  // `right` as word indices into the corrected text
};

bool to_change(const std::vector<std::string>& a, const std::vector<std::string>& b, const Hunk& h, Change& c) {
    std::size_t a0 = h.a0, a1 = h.a1, b0 = h.b0, b1 = h.b1;
    if (a1 - a0 > 4 || b1 - b0 > 4) return false;  // a rewrite, not a word fix: kept as an example only
    if (a0 == a1 || b0 == b1) {
        if (a0 > 0 && b0 > 0) --a0, --b0;
        if (a1 < a.size() && b1 < b.size()) ++a1, ++b1;
        if (a1 - a0 < 2 || b1 == b0) return false;
    }
    c.wrong.assign(a.begin() + static_cast<std::ptrdiff_t>(a0), a.begin() + static_cast<std::ptrdiff_t>(a1));
    c.right.assign(b.begin() + static_cast<std::ptrdiff_t>(b0), b.begin() + static_cast<std::ptrdiff_t>(b1));
    c.rb0 = b0;
    c.rb1 = b1;
    if (c.wrong == c.right) return false;
    if (std::all_of(c.wrong.begin(), c.wrong.end(), is_filler)) return false;
    // "no" -> "know" or "at the" -> "by" on every line would do more harm than good.
    if (std::all_of(c.wrong.begin(), c.wrong.end(), is_stopword)) return false;
    // "knows" -> "know", "walk" -> "walked": grammar, not a mishearing. Kept as an example only.
    if (c.wrong.size() == 1 && c.right.size() == 1) {
        const std::string& x = c.wrong[0].size() < c.right[0].size() ? c.wrong[0] : c.right[0];
        const std::string& y = &x == &c.wrong[0] ? c.right[0] : c.wrong[0];
        if (x.size() >= 3 && y.compare(0, x.size(), x) == 0) return false;
    }
    return true;
}

std::string display_span(const std::string& text, std::size_t w0, std::size_t w1) {
    const auto w = split_words(text);
    if (w1 == 0 || w1 > w.size() || w0 >= w1) return {};
    return text.substr(w[w0].b, w[w1 - 1].e - w[w0].b);
}

std::uint32_t fnv(const char* p, std::size_t n) {
    std::uint32_t h = 2166136261u;
    for (std::size_t i = 0; i < n; ++i) h = (h ^ static_cast<unsigned char>(p[i])) * 16777619u;
    return h;
}

}  // namespace

Memory::Vec Memory::vectorize(const std::string& text) const {
    const std::string s = " " + join(spoken_words(text)) + " ";
    Vec v;
    for (std::size_t i = 0; i + 3 <= s.size(); ++i) v[fnv(s.data() + i, 3)] += 1.0f;
    return v;
}

bool Memory::refresh(bool force) {
    const std::int64_t rev = store_.revision();
    if (!force && rev == rev_) return false;
    rev_ = rev;
    rules_ = store_.rules();
    examples_.clear();
    for (const Line& l : store_.corrections()) examples_.push_back({l.id, l.raw, l.clean, l.fixed, l.note});
    vocab_.clear();
    for (const auto& v : store_.vocab()) vocab_.push_back(v.word);

    // TF-IDF vectors of every past fix, normalized for cosine similarity.
    std::vector<Vec> tf;
    df_.clear();
    for (const auto& e : examples_) {
        tf.push_back(vectorize(e.raw));
        for (const auto& kv : tf.back()) ++df_[kv.first];
    }
    const float n = static_cast<float>(examples_.size());
    vecs_.clear();
    for (auto& v : tf) {
        float norm = 0;
        for (auto& kv : v) {
            kv.second *= std::log((n + 1) / (static_cast<float>(df_[kv.first]) + 1)) + 1;
            norm += kv.second * kv.second;
        }
        norm = std::sqrt(std::max(norm, 1e-9f));
        for (auto& kv : v) kv.second /= norm;
        vecs_.push_back(std::move(v));
    }
    return true;
}

Recall Memory::recall(const std::string& raw) const {
    Recall r;
    const auto words = spoken_words(raw);
    for (const Rule& rule : rules_) {
        if (rule.mode == "off") continue;
        const auto& trigger = rule.kind == "keep" ? words_of(right_norm(rule)) : words_of(rule.wrong);
        if (find_phrase(words, trigger) != std::string::npos) r.rules.push_back(rule);
    }
    // The fixes that taught the matching rules come first, then the most similar ones.
    std::vector<std::pair<float, std::size_t>> scored;
    if (!examples_.empty()) {
        Vec q = vectorize(raw);
        const float n = static_cast<float>(examples_.size());
        float norm = 0;
        for (auto& kv : q) {
            const auto it = df_.find(kv.first);
            kv.second *= std::log((n + 1) / (static_cast<float>(it == df_.end() ? 0 : it->second) + 1)) + 1;
            norm += kv.second * kv.second;
        }
        norm = std::sqrt(std::max(norm, 1e-9f));
        for (std::size_t i = 0; i < examples_.size(); ++i) {
            float dot = 0;
            for (const auto& kv : q) {
                const auto it = vecs_[i].find(kv.first);
                if (it != vecs_[i].end()) dot += kv.second / norm * it->second;
            }
            bool taught = false;
            for (const Rule& rule : r.rules) taught = taught || rule.from_line == examples_[i].line_id;
            if (taught) dot += 10.0f;
            if (dot >= 0.2f) scored.push_back({dot, i});
        }
    }
    std::sort(scored.begin(), scored.end(), [](const auto& x, const auto& y) { return x.first > y.first; });
    for (std::size_t k = 0; k < scored.size() && r.examples.size() < 5; ++k) r.examples.push_back(examples_[scored[k].second]);
    return r;
}

std::string Memory::apply_before(const std::string& raw, const Recall& r, std::vector<std::int64_t>* used) const {
    std::string out = raw;
    for (const Rule& rule : r.rules)
        if (rule.kind == "heard" && rule.mode == "always" && replace_phrase(out, rule.wrong, rule.right) > 0 && used)
            used->push_back(rule.id);
    return out;
}

std::string Memory::enforce_after(const std::string& raw, std::string clean, const Recall& r,
                                  std::vector<std::int64_t>* used) const {
    (void)raw;
    for (const Rule& rule : r.rules) {
        int n = 0;
        if (rule.kind == "heard" && rule.mode == "always") {
            n = replace_phrase(clean, rule.wrong, rule.right);
        } else if (rule.kind == "keep" && rule.mode == "always" && !contains_phrase(clean, right_norm(rule))) {
            n = replace_phrase(clean, rule.wrong, rule.right);
        }
        if (n > 0 && used) used->push_back(rule.id);
    }
    return clean;
}

Lesson Memory::learn(std::int64_t line_id, const std::string& fixed, const std::string& note) {
    Lesson lesson;
    lesson.line_id = line_id;
    const auto line = store_.line(line_id);
    if (!line || !store_.set_fixed(line_id, fixed, note)) return lesson;
    const std::string clean = line->clean.empty() ? strip_fillers(strip_tags(line->raw)) : line->clean;
    const auto rawn = spoken_words(line->raw);
    const auto cleann = norm_words(clean);
    const auto fixn = norm_words(fixed);

    auto add = [&](const char* kind, const Change& c) {
        Rule r;
        r.kind = kind;
        r.wrong = join(c.wrong);
        r.right = display_span(fixed, c.rb0, c.rb1);
        if (r.right.empty()) return;
        r.mode = std::string(kind) == "keep" ? "always" : "hint";
        r.from_line = line_id;
        Rule saved = store_.add_rule(r);
        if (saved.kind == "heard" && saved.mode == "hint" && saved.sends >= 2 && store_.set_rule_mode(saved.id, "always"))
            saved.mode = "always";  // the same fix twice: do it in code from now on
        lesson.rules.push_back(saved);
        if (saved.kind == "heard" && c.right.size() <= 3 && !(c.right.size() == 1 && is_stopword(c.right[0])) &&
            store_.add_vocab(saved.right, "fix"))
            lesson.vocab_added.push_back(saved.right);
    };

    // If you rewrote most of the sentence, the word pairs are coincidences, not mistakes: the fix
    // is kept as an example only.
    auto rewrite = [](const std::vector<Hunk>& hunks, std::size_t n, std::size_t m) {
        std::size_t changed = 0;
        for (const Hunk& h : hunks) changed += std::max(h.a1 - h.a0, h.b1 - h.b0);
        return changed * 2 > std::max(n, m);
    };
    const auto heard_hunks = diff_words(rawn, fixn);
    const auto keep_hunks = diff_words(cleann, fixn);
    if (rewrite(heard_hunks, rawn.size(), fixn.size()) && rewrite(keep_hunks, cleann.size(), fixn.size())) {
        refresh(true);
        return lesson;
    }

    // Heard: what Whisper wrote vs what you said, where Laya didn't already fix it.
    for (const Hunk& h : heard_hunks) {
        Change c;
        if (!to_change(rawn, fixn, h, c)) continue;
        if (find_phrase(cleann, c.right) != std::string::npos && find_phrase(cleann, c.wrong) == std::string::npos) continue;
        add("heard", c);
    }
    // Keep: Laya changed words that were right in the raw line.
    for (const Hunk& h : keep_hunks) {
        Change c;
        if (!to_change(cleann, fixn, h, c)) continue;
        if (find_phrase(rawn, c.right) == std::string::npos || find_phrase(rawn, c.wrong) != std::string::npos) continue;
        add("keep", c);
    }
    refresh(true);
    // Only report vocab words that are actually new.
    lesson.vocab_added.erase(std::unique(lesson.vocab_added.begin(), lesson.vocab_added.end()), lesson.vocab_added.end());
    return lesson;
}

void Memory::count_use(const Recall& r) {
    for (const Rule& rule : r.rules) store_.add_rule_hits(rule.id, 1);
}

Lesson Memory::teach(const std::string& raw, const std::string& clean, const std::string& fixed, const std::string& note) {
    Line l;
    l.source = "manual";
    l.raw = raw;
    l.clean = clean;
    l.was_correct = same_words(raw, clean.empty() ? raw : clean);
    const std::int64_t id = store_.add_line(l);
    if (id == 0) return {};
    return learn(id, fixed, note);
}

}  // namespace th::laya
