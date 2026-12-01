#pragma once
// Minimal JSON reader for the model's grammar-forced output (objects, arrays, strings, numbers,
// true/false/null). Not a general-purpose parser: no big inputs, no streaming.

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace th::tasks {

struct Json {
    enum class Type { Null, Bool, Number, String, Array, Object } type = Type::Null;
    bool b = false;
    double num = 0;
    std::string str;
    std::vector<Json> arr;
    std::map<std::string, Json> obj;

    const Json& operator[](const std::string& key) const;  // Null if missing
    std::string text(const std::string& key) const;         // string field or ""
    bool is_null() const { return type == Type::Null; }
};

bool parse_json(const std::string& text, Json& out);

}  // namespace th::tasks
