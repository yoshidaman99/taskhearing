#pragma once
// Laya's corrections memory: the "instant" half of learning (PLAN.md 4.2). Every correction you
// send is kept; from the next sentence on, Laya's prompt carries
//   - the phrase rules that match the new line (from a word diff of your fixes), and
//   - up to 5 of your past fixes that look most like the new line.
// Rules:
//   heard  Whisper wrote `wrong` where you said `right` ("eon" -> "ion"). Told to Laya as a hint;
//          becomes "always" (also replaced in code) when you send the same fix twice or say so.
//   keep   Laya changed your `right` into `wrong` ("ion" -> "I don't"). Enforced: if the raw line
//          has `right` and Laya's output drops it for `wrong`, the code puts it back.
// Similar fixes are found by character-trigram TF-IDF cosine (no extra model, < 1 ms for
// thousands of fixes). Not thread safe: use it from one thread (the GPU thread in th_listen).

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "laya/store.h"

namespace th::laya {

struct Example {
    std::int64_t line_id = 0;
    std::string raw, clean, fixed, note;
};

struct Recall {
    std::vector<Rule> rules;         // rules that apply to this line
    std::vector<Example> examples;   // most similar past fixes, best first
    bool empty() const { return rules.empty() && examples.empty(); }
};

struct Lesson {  // what one correction taught
    std::int64_t line_id = 0;
    std::vector<Rule> rules;
    std::vector<std::string> vocab_added;
};

class Memory {
public:
    explicit Memory(Store& store) : store_(store) {}

    // Reloads from the database if anything was learned since the last load (also by another
    // process, e.g. th_laya while th_listen runs). Returns true if it reloaded.
    bool refresh(bool force = false);

    Recall recall(const std::string& raw) const;
    // Before Laya: "always" heard-rules replaced in the raw line.
    std::string apply_before(const std::string& raw, const Recall& r, std::vector<std::int64_t>* used = nullptr) const;
    // After Laya: "always" heard-rules, and keep-rules where Laya dropped your word.
    std::string enforce_after(const std::string& raw, std::string clean, const Recall& r,
                              std::vector<std::int64_t>* used = nullptr) const;

    // "Send to Laya": your correction of a stored line.
    Lesson learn(std::int64_t line_id, const std::string& fixed, const std::string& note);
    // A correction typed without a stored line (clean = what Laya said, or empty).
    Lesson teach(const std::string& raw, const std::string& clean, const std::string& fixed, const std::string& note);

    void count_use(const Recall& r);  // adds one hit to each rule that was used

    const std::vector<std::string>& whisper_words() const { return vocab_; }
    std::size_t examples() const { return examples_.size(); }
    std::size_t rule_count() const { return rules_.size(); }

private:
    using Vec = std::unordered_map<std::uint32_t, float>;
    Vec vectorize(const std::string& text) const;  // character-trigram counts of the spoken words

    Store& store_;
    std::int64_t rev_ = -1;
    std::vector<Rule> rules_;
    std::vector<Example> examples_;
    std::vector<Vec> vecs_;
    std::unordered_map<std::uint32_t, int> df_;
    std::vector<std::string> vocab_;
};

}  // namespace th::laya
