// RZ Engine: the small string and text-file helpers the readers of items, recipes, avatar packs and such each used to
// carry (trimming a line, a number from a word, a file read whole, a path's folder and file). The exact formulas each
// site had; a site that trimmed or stripped differently (screens' isspace trim) keeps its own.
#pragma once
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <ios>
#include <sstream>
#include <string>

namespace rz {

// s without its leading and trailing blanks, tabs, CRs and newlines
inline std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}
// a float from the whole of s (nothing else in it): false for an empty or a half-numeric word
inline bool parse_float(const std::string& s, float* out) {
    if (s.empty()) return false;
    char* end = nullptr;
    const float v = std::strtof(s.c_str(), &end);
    if (!end || *end) return false;
    *out = v;
    return true;
}
// a double from the whole of s, as parse_float (a kit's chances summed as they're written: world/hall_kit.h)
inline bool parse_double(const std::string& s, double* out) {
    if (s.empty()) return false;
    char* end = nullptr;
    const double v = std::strtod(s.c_str(), &end);
    if (!end || *end) return false;
    *out = v;
    return true;
}
// a file read whole into *out (binary by default: a CR stays a CR; pass std::ios::in for the platform's text mode)
inline bool read_text_file(const std::string& path, std::string* out, std::ios::openmode mode = std::ios::binary) {
    std::ifstream f(path, mode);
    if (!f) return false;
    std::stringstream ss;
    ss << f.rdbuf();
    *out = ss.str();
    return true;
}
// s in lower case (ASCII)
inline std::string lower(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}
// s in upper case (ASCII: words for a screen's page, which shows them in caps)
inline std::string upper(std::string s) {
    for (char& c : s) c = (char)std::toupper((unsigned char)c);
    return s;
}
// a whole number as words, its thousands marked: 203528 → "203,528" (below nothing: 0)
inline std::string thousands(float v) {
    const long long n = std::llround(v > 0 ? v : 0.0f);
    std::string s = std::to_string(n);
    for (int i = (int)s.size() - 3; i > 0; i -= 3) s.insert((size_t)i, ",");
    return s;
}
// a float as the shortest words that read back as the same float: 0.8 → "0.8", never "0.800000012" (a file written
// back: game/palette.h; game/device_file.cpp's formula, which keeps its own copy till it's passed again)
inline std::string num_text(float v) {
    char b[48];
    for (int p = 6; p <= 9; p++) {
        std::snprintf(b, sizeof b, "%.*g", p, (double)v);
        if (std::strtof(b, nullptr) == v) break;
    }
    return b;
}
inline bool starts_with(const std::string& s, const char* p) { return s.rfind(p, 0) == 0; }
inline bool ends_with(const std::string& s, const char* p) {
    const size_t n = std::char_traits<char>::length(p);
    return s.size() >= n && s.compare(s.size() - n, n, p) == 0;
}
inline bool has(const std::string& s, const char* w) { return s.find(w) != std::string::npos; }
// s with each `from` made `to` (a name with spaces written as a word in a line of text: ' ' to '_', and back)
inline std::string swap_char(std::string s, char from, char to) {
    for (char& c : s)
        if (c == from) c = to;
    return s;
}
// a path's folder (with its trailing slash; empty if it has none) and its file name
inline std::string dir_of(const std::string& path) {
    size_t i = path.find_last_of("/\\");
    return i == std::string::npos ? std::string() : path.substr(0, i + 1);
}
inline std::string file_part(const std::string& path) {
    size_t i = path.find_last_of("/\\");
    return i == std::string::npos ? path : path.substr(i + 1);
}
// fn(line) for each line of text (as std::getline splits it: a CR before the newline stays on the line)
template <class F>
inline void for_each_line(const std::string& text, F&& fn) {
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) fn(line);
}

}  // namespace rz
