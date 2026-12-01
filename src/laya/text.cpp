#include "laya/text.h"

#include <algorithm>
#include <cctype>
#include <sstream>

namespace th::laya {

namespace {

bool is_word_byte(unsigned char c) { return std::isalnum(c) || c == '\'' || c >= 0x80; }
bool at_curly_apostrophe(const std::string& s, std::size_t i) { return s.compare(i, 3, "\xE2\x80\x99") == 0; }

std::vector<std::string> split_phrase(const std::string& norm_phrase) {
    std::vector<std::string> out;
    std::istringstream in(norm_phrase);
    for (std::string w; in >> w;) out.push_back(w);
    return out;
}

bool ascii_upper(char c) { return c >= 'A' && c <= 'Z'; }

}  // namespace

std::vector<Word> split_words(const std::string& s) {
    std::vector<Word> out;
    Word cur;
    bool in = false;
    for (std::size_t i = 0; i < s.size();) {
        const auto c = static_cast<unsigned char>(s[i]);
        std::size_t len = 1;
        char add = 0;
        bool word = false;
        if (at_curly_apostrophe(s, i)) {
            len = 3;
            add = '\'';
            word = true;
        } else if (is_word_byte(c)) {
            add = static_cast<char>(c < 0x80 ? std::tolower(c) : c);
            word = true;
        }
        if (word) {
            if (!in) {
                cur = Word{};
                cur.b = i;
                in = true;
            }
            cur.norm += add;
            cur.e = i + len;
        } else if (in) {
            out.push_back(cur);
            in = false;
        }
        i += len;
    }
    if (in) out.push_back(cur);
    // A lone apostrophe ("'") is not a word.
    out.erase(std::remove_if(out.begin(), out.end(),
                             [](const Word& w) { return w.norm.find_first_not_of('\'') == std::string::npos; }),
              out.end());
    return out;
}

std::vector<std::string> norm_words(const std::string& text) {
    std::vector<std::string> out;
    for (auto& w : split_words(text)) out.push_back(std::move(w.norm));
    return out;
}

std::string join(const std::vector<std::string>& w, std::size_t from, std::size_t to) {
    std::string out;
    to = std::min(to, w.size());
    for (std::size_t i = from; i < to; ++i) out += (i > from ? " " : "") + w[i];
    return out;
}

bool is_filler(const std::string& w) {
    static const char* kFillers[] = {"um", "umm", "uh", "uhh", "uhm", "erm", "er", "ehm", "hmm", "hm", "mm", "mmm"};
    for (const char* f : kFillers)
        if (w == f) return true;
    return false;
}

std::string strip_tags(const std::string& text) {
    static const char* kNoise[] = {"music",   "laugh",  "cough", "applause", "inaudible", "noise",  "silence",
                                   "sigh",    "breath", "clap",  "static",   "crosstalk", "beep",   "background",
                                   "unclear", "blank",  "sound", "sniff",    "chuckle",   "giggle", "typing"};
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        const char close = c == '[' ? ']' : c == '*' ? '*' : c == '(' ? ')' : 0;
        if (close) {
            const auto j = text.find(close, i + 1);
            if (j != std::string::npos && j - i <= 40 && text.find('\n', i) > j) {
                std::string inner = text.substr(i + 1, j - i - 1);
                for (auto& ch : inner) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                bool noise = c != '(';  // [..] and *..* are always tags; (..) only if it names a noise
                for (const char* k : kNoise) noise = noise || inner.find(k) != std::string::npos;
                if (noise) {
                    i = j;
                    continue;
                }
            }
        }
        out += c;
    }
    // Tidy the spaces left behind: no doubles, none before punctuation, none at the ends.
    std::string tidy;
    for (char c : out) {
        if (c == ' ' && (tidy.empty() || tidy.back() == ' ')) continue;
        if ((c == '.' || c == ',' || c == '!' || c == '?') && !tidy.empty() && tidy.back() == ' ') tidy.pop_back();
        tidy += c;
    }
    while (!tidy.empty() && tidy.back() == ' ') tidy.pop_back();
    return tidy;
}

std::string strip_fillers(const std::string& text) {
    const auto w = split_words(text);
    struct Cut {
        std::size_t b, e;
        bool cap;
    };
    std::vector<Cut> cuts;
    for (std::size_t i = 0; i < w.size(); ++i) {
        if (!is_filler(w[i].norm)) continue;
        // "uh-huh" means yes: a filler joined by a hyphen to a real word stays.
        const bool hy_next = i + 1 < w.size() && w[i].e < text.size() && text[w[i].e] == '-' && w[i + 1].b == w[i].e + 1;
        const bool hy_prev = i > 0 && w[i].b > 0 && text[w[i].b - 1] == '-' && w[i - 1].e + 1 == w[i].b;
        if ((hy_next && !is_filler(w[i + 1].norm)) || (hy_prev && !is_filler(w[i - 1].norm))) continue;
        const bool cap = ascii_upper(text[w[i].b]);
        if (i + 1 < w.size()) cuts.push_back({w[i].b, w[i + 1].b, cap});
        else if (i > 0) cuts.push_back({w[i - 1].e, w[i].e, false});
        else cuts.push_back({0, text.size(), false});
    }
    if (cuts.empty()) return text;
    // Keep the text between cuts; a capitalized filler ("Uh, let's go") passes its capital on.
    std::string out;
    std::size_t pos = 0;
    bool cap_next = false;
    auto keep = [&](std::size_t from, std::size_t to) {
        if (to <= from) return;
        std::string piece = text.substr(from, to - from);
        if (cap_next && std::islower(static_cast<unsigned char>(piece[0])))
            piece[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(piece[0])));
        cap_next = false;
        out += piece;
    };
    for (const auto& c : cuts) {
        keep(pos, std::max(c.b, pos));
        pos = std::max(pos, c.e);
        cap_next = cap_next || c.cap;
    }
    keep(pos, text.size());
    return strip_tags(out);  // reuses the space tidy-up
}

bool same_words(const std::string& a, const std::string& b) {
    return norm_words(strip_fillers(strip_tags(a))) == norm_words(strip_fillers(strip_tags(b)));
}

std::vector<Hunk> diff_words(const std::vector<std::string>& a, const std::vector<std::string>& b) {
    const std::size_t n = a.size(), m = b.size();
    std::vector<std::vector<int>> L(n + 1, std::vector<int>(m + 1, 0));  // LCS lengths of suffixes
    for (std::size_t i = n; i-- > 0;)
        for (std::size_t j = m; j-- > 0;)
            L[i][j] = a[i] == b[j] ? L[i + 1][j + 1] + 1 : std::max(L[i + 1][j], L[i][j + 1]);
    std::vector<Hunk> out;
    std::size_t i = 0, j = 0;
    while (i < n || j < m) {
        if (i < n && j < m && a[i] == b[j]) {
            ++i;
            ++j;
            continue;
        }
        Hunk h{i, i, j, j};
        while ((i < n || j < m) && !(i < n && j < m && a[i] == b[j])) {
            if (j >= m || (i < n && L[i + 1][j] >= L[i][j + 1])) ++i;
            else ++j;
        }
        h.a1 = i;
        h.b1 = j;
        out.push_back(h);
    }
    return out;
}

std::size_t find_phrase(const std::vector<std::string>& words, const std::vector<std::string>& phrase) {
    if (phrase.empty() || phrase.size() > words.size()) return std::string::npos;
    for (std::size_t i = 0; i + phrase.size() <= words.size(); ++i)
        if (std::equal(phrase.begin(), phrase.end(), words.begin() + static_cast<std::ptrdiff_t>(i))) return i;
    return std::string::npos;
}

bool contains_phrase(const std::string& text, const std::string& norm_phrase) {
    return find_phrase(norm_words(text), split_phrase(norm_phrase)) != std::string::npos;
}

int replace_phrase(std::string& text, const std::string& norm_phrase, const std::string& replacement) {
    const auto phrase = split_phrase(norm_phrase);
    const auto w = split_words(text);
    if (phrase.empty()) return 0;
    std::string out;
    std::size_t last = 0;
    int n = 0;
    for (std::size_t i = 0; i + phrase.size() <= w.size();) {
        bool match = true;
        for (std::size_t k = 0; k < phrase.size() && match; ++k) match = w[i + k].norm == phrase[k];
        if (!match) {
            ++i;
            continue;
        }
        std::string r = replacement;
        if (!r.empty() && ascii_upper(text[w[i].b]) && std::islower(static_cast<unsigned char>(r[0])))
            r[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(r[0])));
        out.append(text, last, w[i].b - last);
        out += r;
        last = w[i + phrase.size() - 1].e;
        i += phrase.size();
        ++n;
    }
    if (n) {
        out.append(text, last, std::string::npos);
        text = std::move(out);
    }
    return n;
}

}  // namespace th::laya
