#include "tasks/json.h"

#include <cstdlib>

namespace th::tasks {

namespace {

struct Parser {
    const std::string& s;
    std::size_t p = 0;

    void ws() {
        while (p < s.size() && (s[p] == ' ' || s[p] == '\n' || s[p] == '\t' || s[p] == '\r')) ++p;
    }
    bool lit(const char* w) {
        std::size_t n = std::char_traits<char>::length(w);
        if (s.compare(p, n, w) != 0) return false;
        p += n;
        return true;
    }
    static void put_utf8(std::string& o, unsigned cp) {
        if (cp < 0x80) o += static_cast<char>(cp);
        else if (cp < 0x800) o += static_cast<char>(0xC0 | (cp >> 6)), o += static_cast<char>(0x80 | (cp & 0x3F));
        else o += static_cast<char>(0xE0 | (cp >> 12)), o += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)),
             o += static_cast<char>(0x80 | (cp & 0x3F));
    }
    bool string(std::string& o) {
        if (p >= s.size() || s[p] != '"') return false;
        for (++p; p < s.size(); ++p) {
            const char c = s[p];
            if (c == '"') {
                ++p;
                return true;
            }
            if (c != '\\') {
                o += c;
                continue;
            }
            if (++p >= s.size()) return false;
            switch (s[p]) {
                case 'n': o += '\n'; break;
                case 't': o += '\t'; break;
                case 'r': break;
                case 'b': case 'f': break;
                case 'u':
                    if (p + 4 >= s.size()) return false;
                    put_utf8(o, static_cast<unsigned>(std::strtoul(s.substr(p + 1, 4).c_str(), nullptr, 16)));
                    p += 4;
                    break;
                default: o += s[p];
            }
        }
        return false;
    }
    bool value(Json& v, int depth) {
        if (depth > 32) return false;
        ws();
        if (p >= s.size()) return false;
        const char c = s[p];
        if (c == '{') {
            v.type = Json::Type::Object;
            ++p;
            ws();
            if (p < s.size() && s[p] == '}') return ++p, true;
            while (true) {
                ws();
                std::string k;
                if (!string(k)) return false;
                ws();
                if (p >= s.size() || s[p] != ':') return false;
                ++p;
                if (!value(v.obj[k], depth + 1)) return false;
                ws();
                if (p < s.size() && s[p] == ',') { ++p; continue; }
                if (p < s.size() && s[p] == '}') return ++p, true;
                return false;
            }
        }
        if (c == '[') {
            v.type = Json::Type::Array;
            ++p;
            ws();
            if (p < s.size() && s[p] == ']') return ++p, true;
            while (true) {
                v.arr.emplace_back();
                if (!value(v.arr.back(), depth + 1)) return false;
                ws();
                if (p < s.size() && s[p] == ',') { ++p; continue; }
                if (p < s.size() && s[p] == ']') return ++p, true;
                return false;
            }
        }
        if (c == '"') {
            v.type = Json::Type::String;
            return string(v.str);
        }
        if (lit("true")) return v.type = Json::Type::Bool, v.b = true, true;
        if (lit("false")) return v.type = Json::Type::Bool, v.b = false, true;
        if (lit("null")) return v.type = Json::Type::Null, true;
        char* end = nullptr;
        v.num = std::strtod(s.c_str() + p, &end);
        if (end == s.c_str() + p) return false;
        p = static_cast<std::size_t>(end - s.c_str());
        v.type = Json::Type::Number;
        return true;
    }
};

}  // namespace

const Json& Json::operator[](const std::string& key) const {
    static const Json null;
    const auto it = obj.find(key);
    return it == obj.end() ? null : it->second;
}

std::string Json::text(const std::string& key) const {
    const Json& v = (*this)[key];
    return v.type == Type::String ? v.str : std::string();
}

bool parse_json(const std::string& text, Json& out) {
    Parser ps{text};
    out = Json{};
    return ps.value(out, 0);
}

}  // namespace th::tasks
