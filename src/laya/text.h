#pragma once
// Text helpers for Laya: word spans, filler/tag removal, word diff, phrase find/replace.
// "Normalized" words are lowercase ASCII letters/digits/apostrophes; everything else separates
// words. Bytes >= 0x80 (UTF-8) count as letters so names with accents stay whole.

#include <cstddef>
#include <string>
#include <vector>

namespace th::laya {

struct Word {
    std::string norm;       // lowercase, curly apostrophes made straight
    std::size_t b = 0, e = 0;  // byte span in the original text
};

std::vector<Word> split_words(const std::string& text);
std::vector<std::string> norm_words(const std::string& text);
std::string join(const std::vector<std::string>& w, std::size_t from = 0, std::size_t to = std::string::npos);

bool is_filler(const std::string& norm_word);  // um, uh, erm, mm, hmm ...
// Removes [Music], *cough*, (laughs)-style non-speech tags.
std::string strip_tags(const std::string& text);
// Removes filler words and the comma/space after them; re-capitalizes a sentence start.
std::string strip_fillers(const std::string& text);
// Same words (ignoring case, punctuation, fillers and tags)?
bool same_words(const std::string& a, const std::string& b);

// Word diff of two normalized word lists: the changed runs.
struct Hunk {
    std::size_t a0, a1;  // a[a0, a1) was replaced by
    std::size_t b0, b1;  // b[b0, b1)
};
std::vector<Hunk> diff_words(const std::vector<std::string>& a, const std::vector<std::string>& b);

// Index of the first occurrence of `phrase` (normalized words) in `words`, or npos.
std::size_t find_phrase(const std::vector<std::string>& words, const std::vector<std::string>& phrase);
bool contains_phrase(const std::string& text, const std::string& norm_phrase);
// Replaces every occurrence of the normalized phrase in `text` by `replacement`, keeping a capital
// first letter if the replaced words started with one. Returns the number of replacements.
int replace_phrase(std::string& text, const std::string& norm_phrase, const std::string& replacement);

}  // namespace th::laya
