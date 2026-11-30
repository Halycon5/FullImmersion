// RZ Engine: a small JSON reader (for the bits of a file no library reads for us, such as a VRM's humanoid map).
// Strict enough for files from elsewhere: a depth limit, and \u escapes turned into UTF-8.
#pragma once
#include <string>
#include <utility>
#include <vector>

namespace rz {

struct Json {
    enum Type { Null, Bool, Number, String, Array, Object };
    Type type = Null;
    bool boolean = false;
    double number = 0;
    std::string string;
    std::vector<Json> items;                           // an array's
    std::vector<std::pair<std::string, Json>> fields;  // an object's, in order

    const Json* get(const char* key) const;  // an object's field, or null
    int as_int(int fallback) const { return type == Number ? (int)number : fallback; }
    const std::string& as_string() const { return string; }
};

bool parse_json(const char* text, size_t length, Json* out, std::string* error = nullptr);

}  // namespace rz
