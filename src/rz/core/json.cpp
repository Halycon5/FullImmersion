#include "json.h"

#include <cstdlib>
#include <cstring>

namespace rz {

const Json* Json::get(const char* key) const {
    if (type != Object) return nullptr;
    for (const auto& f : fields)
        if (f.first == key) return &f.second;
    return nullptr;
}

namespace {

struct Reader {
    const char* p;
    const char* end;
    std::string error;

    void space() {
        while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) p++;
    }
    bool fail(const char* why) {
        if (error.empty()) error = why;
        return false;
    }
    static void put_utf8(std::string& s, unsigned c) {
        if (c < 0x80) s += (char)c;
        else if (c < 0x800) s += (char)(0xC0 | (c >> 6)), s += (char)(0x80 | (c & 0x3F));
        else if (c < 0x10000) s += (char)(0xE0 | (c >> 12)), s += (char)(0x80 | ((c >> 6) & 0x3F)), s += (char)(0x80 | (c & 0x3F));
        else s += (char)(0xF0 | (c >> 18)), s += (char)(0x80 | ((c >> 12) & 0x3F)), s += (char)(0x80 | ((c >> 6) & 0x3F)), s += (char)(0x80 | (c & 0x3F));
    }
    bool hex4(unsigned* out) {
        if (end - p < 4) return fail("a short \\u escape");
        unsigned v = 0;
        for (int i = 0; i < 4; i++) {
            char c = *p++;
            v <<= 4;
            if (c >= '0' && c <= '9') v |= (unsigned)(c - '0');
            else if (c >= 'a' && c <= 'f') v |= (unsigned)(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= (unsigned)(c - 'A' + 10);
            else return fail("a bad \\u escape");
        }
        *out = v;
        return true;
    }
    bool str(std::string* out) {
        if (p >= end || *p != '"') return fail("expected a string");
        p++;
        while (p < end && *p != '"') {
            char c = *p++;
            if ((unsigned char)c < 0x20) return fail("a control character in a string");
            if (c != '\\') {
                *out += c;
                continue;
            }
            if (p >= end) return fail("a string cut short");
            char e = *p++;
            switch (e) {
                case '"': *out += '"'; break;
                case '\\': *out += '\\'; break;
                case '/': *out += '/'; break;
                case 'b': *out += '\b'; break;
                case 'f': *out += '\f'; break;
                case 'n': *out += '\n'; break;
                case 'r': *out += '\r'; break;
                case 't': *out += '\t'; break;
                case 'u': {
                    unsigned c1 = 0;
                    if (!hex4(&c1)) return false;
                    if (c1 >= 0xD800 && c1 < 0xDC00 && end - p >= 6 && p[0] == '\\' && p[1] == 'u') {
                        p += 2;
                        unsigned c2 = 0;
                        if (!hex4(&c2)) return false;
                        if (c2 >= 0xDC00 && c2 < 0xE000) c1 = 0x10000 + ((c1 - 0xD800) << 10) + (c2 - 0xDC00);
                    }
                    put_utf8(*out, c1);
                    break;
                }
                default: return fail("a bad escape");
            }
        }
        if (p >= end) return fail("a string cut short");
        p++;
        return true;
    }
    bool value(Json* out, int depth) {
        if (depth > 64) return fail("nested too deeply");
        space();
        if (p >= end) return fail("unexpected end");
        char c = *p;
        if (c == '{') {
            out->type = Json::Object;
            p++;
            space();
            if (p < end && *p == '}') return p++, true;
            for (;;) {
                space();
                std::string key;
                if (!str(&key)) return false;
                space();
                if (p >= end || *p != ':') return fail("expected ':'");
                p++;
                out->fields.emplace_back(std::move(key), Json{});
                if (!value(&out->fields.back().second, depth + 1)) return false;
                space();
                if (p < end && *p == ',') { p++; continue; }
                if (p < end && *p == '}') return p++, true;
                return fail("expected ',' or '}'");
            }
        }
        if (c == '[') {
            out->type = Json::Array;
            p++;
            space();
            if (p < end && *p == ']') return p++, true;
            for (;;) {
                out->items.emplace_back();
                if (!value(&out->items.back(), depth + 1)) return false;
                space();
                if (p < end && *p == ',') { p++; continue; }
                if (p < end && *p == ']') return p++, true;
                return fail("expected ',' or ']'");
            }
        }
        if (c == '"') {
            out->type = Json::String;
            return str(&out->string);
        }
        auto word = [&](const char* w) {
            size_t n = std::strlen(w);
            if ((size_t)(end - p) >= n && std::memcmp(p, w, n) == 0) return p += n, true;
            return false;
        };
        if (word("true")) return out->type = Json::Bool, out->boolean = true, true;
        if (word("false")) return out->type = Json::Bool, out->boolean = false, true;
        if (word("null")) return out->type = Json::Null, true;
        // a number
        const char* s = p;
        if (p < end && (*p == '-' || *p == '+')) p++;
        while (p < end && ((*p >= '0' && *p <= '9') || *p == '.' || *p == 'e' || *p == 'E' || *p == '-' || *p == '+')) p++;
        if (p == s || p - s > 63) return fail("a bad value");
        char buf[64];
        std::memcpy(buf, s, (size_t)(p - s));
        buf[p - s] = 0;
        char* stop = nullptr;
        out->type = Json::Number;
        out->number = std::strtod(buf, &stop);
        if (stop != buf + (p - s)) return fail("a bad number");
        return true;
    }
};

}  // namespace

bool parse_json(const char* text, size_t length, Json* out, std::string* error) {
    Reader r{text, text + length, {}};
    *out = Json{};
    bool ok = r.value(out, 0);
    if (ok) {
        r.space();
        if (r.p != r.end) ok = r.fail("something after the value");
    }
    if (!ok && error) *error = r.error;
    return ok;
}

}  // namespace rz
