// RZ Engine: procedural textures (asset/proc_texture.h): the patterns, the palette, a recipe read and written (baked:
// asset/proc_texture_maps.cpp)
#include "proc_texture.h"

#include "../core/rng.h"
#include "../core/text.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <sstream>

namespace rz {

namespace {

// 0..1, the same for the same numbers
float rnd(int a, int b, uint32_t seed) {
    uint32_t h = lowbias32((uint32_t)a * 0x9E3779B1U ^ lowbias32((uint32_t)b * 0x85EBCA77U ^ lowbias32(seed + 0x27D4EB2FU)));
    return (float)(h >> 8) / 16777216.0f;
}
int wrap(int i, int n) { return ((i % n) + n) % n; }
float smooth(float t) { return t * t * (3.0f - 2.0f * t); }
float smoothstep(float a, float b, float x) { return smooth(std::clamp((x - a) / (b - a), 0.0f, 1.0f)); }

// noise in octaves, each twice as fine and half as strong: u, v in 0..1 (wrapping), `scale` cells across at the first
float fbm(float u, float v, int scale, int octaves, uint32_t seed) {
    float sum = 0, amp = 1, total = 0;
    int period = std::max(1, scale);
    for (int o = 0; o < octaves; o++) {
        sum += amp * tile_noise(u * period, v * period, period, seed + 1013u * (uint32_t)o);
        total += amp;
        amp *= 0.5f;
        period *= 2;
    }
    return sum / total;
}

// cells on a wrapping grid, each a jittered point: the nearest's distance (f1), the second's (f2), the nearest's id
struct Voronoi {
    float f1, f2;
    int id;
};
Voronoi voronoi(float u, float v, int count, uint32_t seed) {
    const float x = u * count, y = v * count;
    const int cx = (int)std::floor(x), cy = (int)std::floor(y);
    Voronoi r{1e9f, 1e9f, 0};
    for (int dy = -1; dy <= 1; dy++)
        for (int dx = -1; dx <= 1; dx++) {
            const int gx = cx + dx, gy = cy + dy;
            const int wx = wrap(gx, count), wy = wrap(gy, count);
            const float px = gx + 0.1f + 0.8f * rnd(wx, wy, seed), py = gy + 0.1f + 0.8f * rnd(wx, wy, seed + 77u);
            const float d = std::sqrt((px - x) * (px - x) + (py - y) * (py - y));
            if (d < r.f1) {
                r.f2 = r.f1;
                r.f1 = d;
                r.id = wy * count + wx;
            } else if (d < r.f2) {
                r.f2 = d;
            }
        }
    return r;
}

float arg(const TexLayer& l, size_t i, float fallback) { return i < l.args.size() ? l.args[i] : fallback; }

}  // namespace

// ---- the patterns, described (their numbers' names, what they are if left out, how far the workshop's sliders take them)
const std::vector<TexPattern>& texture_patterns() {
    static const std::vector<TexPattern> kAll = {
        {"noise", "soft blotchy noise", 2, {{"scale", 4, 1, 32, true}, {"octaves", 1, 1, 6, true}}},
        {"patches", "patches over part of it", 2, {{"scale", 3, 1, 16, true}, {"coverage", 0.4f, 0, 1, false}}},
        {"cells", "cells, each its own shade", 1, {{"count", 6, 1, 32, true}}},
        {"cracks", "cracks between cells", 2, {{"count", 5, 1, 24, true}, {"width", 1, 0.5f, 4, false}}},
        {"bricks", "brick courses' mortar", 2, {{"rows", 8, 1, 32, true}, {"mortar", 1, 0, 4, false}}},
        {"brickshade", "each brick its own shade", 1, {{"rows", 8, 1, 32, true}}},
        {"tiles", "square tiles' grout", 2, {{"count", 4, 1, 32, true}, {"grout", 1, 0, 4, false}}},
        {"tileshade", "each tile its own shade", 1, {{"count", 4, 1, 32, true}}},
        {"planks", "planks' gaps and ends", 2, {{"count", 4, 1, 32, true}, {"gap", 1, 0, 4, false}}},
        {"plankshade", "each plank its own shade", 1, {{"count", 4, 1, 32, true}}},
        {"grain", "wood grain", 2, {{"count", 6, 1, 32, true}, {"wobble", 1, 0, 4, false}}},
        {"speckle", "single specks", 1, {{"density", 0.05f, 0, 1, false}}},
        {"streaks", "streaks running down", 2, {{"count", 6, 1, 64, true}, {"length", 0.4f, 0.05f, 1, false}}},
        {"blades", "blades of grass", 2, {{"density", 0.25f, 0, 1, false}, {"height", 4, 1, 16, true}}},
        {"scratches", "fine scratches", 1, {{"count", 8, 1, 64, true}}},
        {"vertical", "a fade from top to bottom", 0, {}},
        {"checker", "every other tile, a chessboard's", 1, {{"count", 4, 1, 32, true}}},
        {"stripes", "every other stripe, upright", 1, {{"count", 4, 1, 32, true}}},
        {"dots", "a grid of round dots (rivets, perforations)", 2, {{"count", 4, 1, 32, true}, {"size", 0.3f, 0.05f, 0.95f, false}}},
        {"diagonal", "bands at 45 degrees (hazard stripes)", 2, {{"count", 4, 1, 32, true}, {"width", 0.5f, 0.05f, 0.95f, false}}},
        {"weave", "a cloth's threads, over and under", 1, {{"count", 8, 1, 32, true}}},
        {"spots", "round spots here and there (rust, stains, mould)", 2, {{"count", 12, 1, 128, true}, {"size", 0.06f, 0.01f, 0.3f, false}}},
        {"edges", "a frame round each repeat (a panel's edge)", 1, {{"width", 2, 1, 16, false}}},
        {"waves", "soft upright ribs (corrugation)", 2, {{"count", 8, 1, 32, true}, {"sharpness", 1, 0.25f, 8, false}}},
        {"diamonds", "raised diamonds (checker plate)", 1, {{"count", 4, 1, 32, true}}},
        {"rings", "rings round its middle (end grain, ripples)", 2, {{"count", 6, 1, 32, true}, {"wobble", 1, 0, 4, false}}},
    };
    return kAll;
}

const TexPattern* texture_pattern(const std::string& name) {
    for (const TexPattern& p : texture_patterns())
        if (name == p.name) return &p;
    return nullptr;
}

const std::vector<TexPattern>& texture_mask_sources() {
    static const std::vector<TexPattern> kAll = {
        {"height", "the height so far (0 the deepest, 0.5 the face, 1 the highest)", 0, {}},
        {"wear", "an edge-wear band where the height so far steps (a raised part's rim, a sunk one's), width texels wide", 1, {{"width", 2, 1, 8, true}}},
    };
    return kAll;
}

const TexPattern* texture_mask_source(const std::string& name) {
    for (const TexPattern& p : texture_mask_sources())
        if (name == p.name) return &p;
    return texture_pattern(name);
}

float tile_noise(float x, float y, int period, uint32_t seed) {
    const int p = std::max(1, period);
    const float fx = std::floor(x), fy = std::floor(y);
    const int x0 = wrap((int)fx, p), y0 = wrap((int)fy, p), x1 = wrap(x0 + 1, p), y1 = wrap(y0 + 1, p);
    const float tx = smooth(x - fx), ty = smooth(y - fy);
    const float a = rnd(x0, y0, seed), b = rnd(x1, y0, seed), c = rnd(x0, y1, seed), d = rnd(x1, y1, seed);
    return (a + (b - a) * tx) + ((c + (d - c) * tx) - (a + (b - a) * tx)) * ty;
}

std::vector<float> bake_pattern(const TexLayer& l, int size, uint32_t seed) {
    const int S = size;
    std::vector<float> out((size_t)S * S, 0.0f);
    auto at = [&](int x, int y) -> float& { return out[(size_t)wrap(y, S) * S + wrap(x, S)]; };
    const std::string& p = l.pattern;
    // patterns painted as a whole (strokes)
    if (p == "streaks") {
        const int count = std::max(1, (int)arg(l, 0, 6));
        const float length = arg(l, 1, 0.4f);
        for (int i = 0; i < count; i++) {
            const int x = (int)(rnd(i, 1, seed) * S), y0 = (int)(rnd(i, 2, seed) * S);
            const int len = std::max(2, (int)(length * S * (0.5f + rnd(i, 3, seed))));
            const int wide = rnd(i, 4, seed) > 0.6f ? 2 : 1;
            for (int k = 0; k < len; k++)
                for (int w = 0; w < wide; w++) at(x + w, y0 + k) = std::max(at(x + w, y0 + k), 1.0f - (float)k / len);
        }
        return out;
    }
    if (p == "blades") {
        const float density = arg(l, 0, 0.25f);
        const int tall = std::max(1, (int)arg(l, 1, 4));
        for (int y = 0; y < S; y++)
            for (int x = 0; x < S; x++) {
                if (rnd(x, y, seed) >= density) continue;
                const int h = 1 + (int)(rnd(x, y, seed + 9u) * tall);
                for (int k = 0; k <= h; k++) at(x, y - k) = std::max(at(x, y - k), 0.4f + 0.6f * (float)k / h);
            }
        return out;
    }
    if (p == "spots") {
        // (round spots here and there, each its own size up to `size` of the repeat across)
        const int count = std::max(1, (int)arg(l, 0, 12));
        const float spot = arg(l, 1, 0.06f);
        for (int i = 0; i < count; i++) {
            const float cx = rnd(i, 1, seed) * S, cy = rnd(i, 2, seed) * S, r = std::max(0.6f, spot * 0.5f * S * (0.5f + 0.5f * rnd(i, 3, seed)));
            const int x0 = (int)std::floor(cx), y0 = (int)std::floor(cy), r0 = (int)std::ceil(r);
            for (int dy = -r0; dy <= r0; dy++)
                for (int dx = -r0; dx <= r0; dx++) {
                    const float ex = (float)(x0 + dx) + 0.5f - cx, ey = (float)(y0 + dy) + 0.5f - cy;
                    if (ex * ex + ey * ey <= r * r) at(x0 + dx, y0 + dy) = 1.0f;
                }
        }
        return out;
    }
    if (p == "scratches") {
        const int count = std::max(1, (int)arg(l, 0, 8));
        for (int i = 0; i < count; i++) {
            const float a = rnd(i, 1, seed) * kTau, len = S * (0.08f + 0.22f * rnd(i, 2, seed));
            const float x0 = rnd(i, 3, seed) * S, y0 = rnd(i, 4, seed) * S;
            for (int k = 0; k < (int)len; k++) at((int)std::floor(x0 + std::cos(a) * k), (int)std::floor(y0 + std::sin(a) * k)) = 1.0f;
        }
        return out;
    }
    // patterns worked out texel by texel
    for (int y = 0; y < S; y++)
        for (int x = 0; x < S; x++) {
            const float u = (x + 0.5f) / S, v = (y + 0.5f) / S;
            float val = 0;
            if (p == "noise") {
                val = fbm(u, v, (int)arg(l, 0, 4), std::max(1, (int)arg(l, 1, 1)), seed);
            } else if (p == "patches") {
                const float n = fbm(u, v, (int)arg(l, 0, 3), 3, seed);
                const float t = 0.5f + (0.5f - arg(l, 1, 0.4f)) * 0.5f;
                val = smoothstep(t - 0.03f, t + 0.03f, n);
            } else if (p == "cells") {
                val = rnd(voronoi(u, v, std::max(1, (int)arg(l, 0, 6)), seed).id, 5, seed);
            } else if (p == "cracks") {
                const int count = std::max(1, (int)arg(l, 0, 5));
                const Voronoi c = voronoi(u, v, count, seed);
                const float edge_px = (c.f2 - c.f1) * 0.5f * (float)S / count;
                val = edge_px < arg(l, 1, 1) * 0.5f + 0.25f ? 1.0f : 0.0f;
            } else if (p == "bricks" || p == "brickshade") {
                const int rows = std::max(1, (int)arg(l, 0, 8)), cols = std::max(1, rows / 2);
                const float fy = v * rows;
                const int row = (int)std::floor(fy);
                const float fx = u * cols + ((row & 1) ? 0.5f : 0.0f);
                if (p == "brickshade") {
                    val = rnd(wrap((int)std::floor(fx), cols), row, seed);
                } else {
                    const float mortar = arg(l, 1, 1);
                    const float in_y = (fy - row) * ((float)S / rows), in_x = (fx - std::floor(fx)) * ((float)S / cols);
                    val = (in_y < mortar || in_x < mortar) ? 1.0f : 0.0f;
                }
            } else if (p == "tiles" || p == "tileshade") {
                const int n = std::max(1, (int)arg(l, 0, 4));
                const float fx = u * n, fy = v * n;
                if (p == "tileshade") {
                    val = rnd((int)std::floor(fx), (int)std::floor(fy), seed);
                } else {
                    const float grout = arg(l, 1, 1);
                    const float in_x = (fx - std::floor(fx)) * ((float)S / n), in_y = (fy - std::floor(fy)) * ((float)S / n);
                    val = (in_x < grout || in_y < grout) ? 1.0f : 0.0f;
                }
            } else if (p == "planks" || p == "plankshade") {
                const int n = std::max(1, (int)arg(l, 0, 4));
                const float fx = u * n;
                const int col = (int)std::floor(fx);
                if (p == "plankshade") {
                    val = rnd(col, 11, seed);
                } else {
                    const float gap = arg(l, 1, 1);
                    const float in_x = (fx - col) * ((float)S / n);
                    const float end = rnd(col, 12, seed) * S;
                    float dy = std::fabs(v * S - end);
                    dy = std::min(dy, S - dy);
                    val = (in_x < gap || dy < gap * 0.5f + 0.01f) ? 1.0f : 0.0f;
                }
            } else if (p == "grain") {
                const float t = u * std::max(1, (int)arg(l, 0, 6)) + arg(l, 1, 1.0f) * 4.0f * (fbm(u, v, 2, 2, seed) - 0.5f);
                const float s = 0.5f + 0.5f * std::sin(kTau * t);
                val = s * s * s;
            } else if (p == "speckle") {
                val = rnd(x, y, seed) < arg(l, 0, 0.05f) ? 1.0f : 0.0f;
            } else if (p == "vertical") {
                val = v;
            } else if (p == "checker" || p == "stripes") {
                // (every other tile of a grid `count` across, as a chessboard's; or every other stripe of `count` across)
                const int n = std::max(1, (int)arg(l, 0, 4)), cx = (int)std::floor(u * n), cy = (int)std::floor(v * n);
                val = ((p == "checker" ? cx + cy : cx) & 1) ? 1.0f : 0.0f;
            } else if (p == "dots") {
                // (a grid of round dots `count` across, each `size` of its cell across: rivets, perforated plate)
                const int n = std::max(1, (int)arg(l, 0, 4));
                const float fx = u * n - std::floor(u * n) - 0.5f, fy = v * n - std::floor(v * n) - 0.5f;
                val = std::sqrt(fx * fx + fy * fy) < arg(l, 1, 0.3f) * 0.5f ? 1.0f : 0.0f;
            } else if (p == "diagonal") {
                // (bands at 45 degrees, `count` to a repeat, each `width` of its stride: hazard stripes)
                const float t = (u + v) * (float)std::max(1, (int)arg(l, 0, 4));
                val = t - std::floor(t) < arg(l, 1, 0.5f) ? 1.0f : 0.0f;
            } else if (p == "weave") {
                // (a cloth's threads `count` across, over and under: 1 at each thread's edges, where they part, 0 at its middle)
                const int n = std::max(1, (int)arg(l, 0, 8));
                const float fx = u * n, fy = v * n;
                const int cx = (int)std::floor(fx), cy = (int)std::floor(fy);
                val = 1.0f - std::sin(kPi * (((cx + cy) & 1) ? fx - (float)cx : fy - (float)cy));
            } else if (p == "edges") {
                // (a frame `width` texels wide round the repeat)
                val = (float)std::min(std::min(x, S - 1 - x), std::min(y, S - 1 - y)) < arg(l, 0, 2) ? 1.0f : 0.0f;
            } else if (p == "waves") {
                // (soft upright ribs, `count` across; `sharpness` narrows their crests)
                const float c = 0.5f + 0.5f * std::cos(kTau * u * (float)std::max(1, (int)arg(l, 0, 8)));
                val = std::pow(c, std::max(0.05f, arg(l, 1, 1.0f)));
            } else if (p == "diamonds") {
                // (checker plate's raised diamonds, `count` across: one in each cell's middle one way, one at its corners the
                // other way)
                const int n = std::max(1, (int)arg(l, 0, 4));
                const float fx = u * n - std::floor(u * n), fy = v * n - std::floor(v * n);
                auto diamond = [](float dx, float dy, bool turned) {
                    const float a = (dx + dy) * 0.70710678f, b = (dx - dy) * 0.70710678f;
                    return std::fabs(turned ? b : a) / 0.32f + std::fabs(turned ? a : b) / 0.09f < 1.0f;
                };
                const float kx = fx < 0.5f ? fx : fx - 1.0f, ky = fy < 0.5f ? fy : fy - 1.0f;  // (from the nearest corner)
                val = (diamond(fx - 0.5f, fy - 0.5f, false) || diamond(kx, ky, true)) ? 1.0f : 0.0f;
            } else if (p == "rings") {
                // (rings round each repeat's middle, `count` from it to its edge, wobbling; each repeat its own, meeting at
                // its edges: a log's end, ripples)
                const float d = 2.0f * std::sqrt((u - 0.5f) * (u - 0.5f) + (v - 0.5f) * (v - 0.5f));
                const float t = d * (float)std::max(1, (int)arg(l, 0, 6)) + arg(l, 1, 1.0f) * 0.6f * (fbm(u, v, 3, 2, seed) - 0.5f);
                const float s = 0.5f + 0.5f * std::sin(kTau * t);
                val = s * s * s;
            }
            out[(size_t)y * S + x] = val;
        }
    return out;
}

// ---- the palette
bool parse_texture_palette(const std::string& text, TexturePalette* out, std::string* err) {
    TexturePalette p;
    std::istringstream lines(text);
    std::string line;
    int n = 0;
    while (std::getline(lines, line)) {
        n++;
        const size_t hash = line.find('#');
        if (hash != std::string::npos) line.resize(hash);
        std::istringstream in(line);
        TexColor c;
        if (!(in >> c.name)) continue;
        if (!(in >> c.color.x >> c.color.y >> c.color.z)) {
            if (err) *err = "palette, line " + std::to_string(n) + ": " + c.name + " needs three numbers (red green blue, 0 to 1)";
            return false;
        }
        p.push_back(c);
    }
    *out = p;
    return true;
}

bool read_texture_palette(const std::string& path, TexturePalette* out, std::string* err) {
    std::string text;
    if (!read_text_file(path, &text, std::ios::in)) {
        if (err) *err = "Couldn't open " + path;
        return false;
    }
    return parse_texture_palette(text, out, err);
}

const TexColor* palette_color(const TexturePalette& p, const std::string& name) {
    for (const TexColor& c : p)
        if (c.name == name) return &c;
    return nullptr;
}

// ---- a recipe read, and written
std::vector<std::string> texture_files(const std::string& folder) {
    std::vector<std::string> files;
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(folder, ec))
        if (e.path().extension() == ".txt" && e.path().filename() != "palette.txt") files.push_back(e.path().string());
    std::sort(files.begin(), files.end());
    return files;
}

bool parse_texture_recipe(const std::string& text, const std::string& name, TextureRecipe* out, std::string* err, const TexturePalette* palette) {
    TextureRecipe r;
    r.name = name;
    std::istringstream lines(text);
    std::string line;
    int n = 0;
    bool begun = false;  // (anything read yet: the comment before it, however many lines, is what it says)
    auto fail = [&](const std::string& why) {
        if (err) *err = name + ", line " + std::to_string(n) + ": " + why;
        return false;
    };
    while (std::getline(lines, line)) {
        n++;
        const size_t hash = line.find('#');
        if (hash != std::string::npos) {
            if (!begun && line.find_first_not_of(" \t") == hash) {  // (its words, a space between each)
                const size_t from = line.find_first_not_of('#', hash);
                std::istringstream words(from == std::string::npos ? std::string() : line.substr(from));
                for (std::string w; words >> w;) r.says += (r.says.empty() ? "" : " ") + w;
            }
            line.resize(hash);
        }
        std::istringstream in(line);
        std::vector<std::string> t;
        for (std::string w; in >> w;) t.push_back(w);
        if (t.empty()) continue;
        auto num = [&](size_t i, float* v) {
            if (i >= t.size()) return false;
            char* end = nullptr;
            *v = std::strtof(t[i].c_str(), &end);
            return end && *end == 0;
        };
        // (a colour at token i: three numbers, or a palette colour's @name) → the tokens it took (0: none there)
        auto colour = [&](size_t i, Vec3* v, std::string* named) -> size_t {
            if (i < t.size() && t[i].size() > 1 && t[i][0] == '@') {
                const TexColor* pc = palette ? palette_color(*palette, t[i].substr(1)) : nullptr;
                if (!pc) return 0;
                *v = pc->color, *named = pc->name;
                return 1;
            }
            float x = 0, y = 0, z = 0;
            if (!num(i, &x) || !num(i + 1, &y) || !num(i + 2, &z)) return 0;
            *v = Vec3{x, y, z}, named->clear();
            return 3;
        };
        auto not_colour = [&](size_t i, const std::string& what) {
            if (i < t.size() && t[i].size() > 1 && t[i][0] == '@')
                return fail(palette ? t[i] + " isn't one of the palette's colours" : t[i] + ": a palette colour, with no palette to find it in");
            return fail(what);
        };
        begun = true;
        // (what a base or a material is made of: its words from token i on, each a word and its number → false: why's said)
        auto stuff = [&](size_t i, TexStuff* s, bool coat) {
            for (; i < t.size(); i += 2) {
                float v = 0;
                const std::string& w = t[i];
                float* to = w == "rough" ? &s->rough : w == "metal" ? &s->metal : w == "glow" ? &s->glow : w == "porous" ? &s->porous : coat && w == "raise" ? &s->raise : nullptr;
                if (!to) return fail("\"" + w + "\" isn't what it's made of: rough, metal, glow, porous" + (coat ? ", or raise (its coat)" : ""));
                if (!num(i + 1, &v)) return fail(w + " needs a number");
                if (v < (w == "raise" ? -1.0f : 0.0f) || v > 1.0f) return fail(w + (w == "raise" ? " is -1 to 1" : " is 0 to 1"));
                *to = v;
            }
            return true;
        };
        float a = 0;
        if (t[0] == "size") {
            if (!num(1, &a)) return fail("size needs a number");
            const int s = (int)a;
            if (s < 8 || s > 256 || (s & (s - 1))) return fail("size is a power of two, 8 to 256");
            r.size = s;
        } else if (t[0] == "metres" || t[0] == "meters") {
            if (!num(1, &a) || a <= 0.01f) return fail("metres needs a number above 0");
            r.metres = a;
        } else if (t[0] == "base") {
            const size_t took = colour(1, &r.base, &r.base_name);
            if (!took) return not_colour(1, "base needs three numbers (red green blue, 0 to 1), or @a palette colour");
            if (!stuff(1 + took, &r.stuff, false)) return false;
        } else if (t[0] == "seed") {
            if (!num(1, &a)) return fail("seed needs a number");
            r.seed = (uint32_t)a;
        } else if (t[0] == "material") {
            TexLayer l;
            l.kind = TexLine::Material;
            const size_t took = colour(1, &l.color, &l.color_name);
            if (!took) return not_colour(1, "material needs its colour (red green blue, or @a palette colour), then what it's made of");
            if (!stuff(1 + took, &l.stuff, true)) return false;
            r.layers.push_back(l);
        } else if (t[0] == "mask") {
            TexLayer l;
            l.kind = TexLine::Mask;
            size_t i = 1;
            if (i < t.size() && t[i] == "not") l.invert = true, i++;
            const TexPattern* src = i < t.size() ? texture_mask_source(t[i]) : nullptr;
            if (!src) return fail(i < t.size() ? "\"" + t[i] + "\" isn't a pattern, height or wear" : "mask needs what it's of: a pattern, height or wear");
            l.pattern = t[i++];
            for (float v = 0; num(i, &v); i++) l.args.push_back(v);
            if (i < t.size() && t[i] == "cut") {
                if (!num(i + 1, &l.cut) || l.cut < 0 || l.cut > 1) return fail("cut needs its level, 0 to 1");
                i += 2;
            }
            if (i < t.size()) return fail("\"" + t[i] + "\" after a mask: only its numbers, then cut <level>");
            r.layers.push_back(l);
        } else if (texture_pattern(t[0])) {
            TexLayer l;
            l.pattern = t[0];
            size_t i = 1;
            for (; i < t.size(); i++) {
                float v = 0;
                if (!num(i, &v)) break;
                l.args.push_back(v);
            }
            if (i >= t.size()) return fail(t[0] + " needs what it does after it: darken, lighten or tint (or raise, sink, rough, smooth, metal, glow, porous)");
            bool coloured = false;
            while (i < t.size()) {
                const std::string& e = t[i];
                if (e == "darken" || e == "lighten" || e == "tint") {
                    if (coloured) return fail("one of darken, lighten or tint a line");
                    coloured = true;
                    l.effect = e;
                    if (!num(i + 1, &l.amount)) return fail(l.effect + " needs how much (0 to 1)");
                    i += 2;
                    if (l.effect == "tint") {
                        const size_t took = colour(i, &l.color, &l.color_name);
                        if (!took) return not_colour(i, "tint needs how much, then a colour (red green blue, or @a palette colour)");
                        i += took;
                    }
                    continue;
                }
                float* to = e == "raise" || e == "sink" ? &l.raise : e == "rough" || e == "smooth" ? &l.rough : e == "metal" ? &l.metal : e == "glow" ? &l.glow : e == "porous" ? &l.porous : nullptr;
                if (!to) return fail("\"" + e + "\" isn't darken, lighten or tint (or raise, sink, rough, smooth, metal, glow, porous)");
                float v = 0;
                if (!num(i + 1, &v) || v < -1 || v > 1) return fail(e + " needs how much (-1 to 1)");
                *to = e == "sink" || e == "smooth" ? -v : v;
                i += 2;
            }
            if (!coloured) l.effect = "darken";  // (a line that only shapes: its colour as it is)
            r.layers.push_back(l);
        } else {
            return fail("\"" + t[0] + "\" isn't something a texture has");
        }
    }
    *out = r;
    return true;
}

bool read_texture_recipe(const std::string& path, TextureRecipe* out, std::string* err, const TexturePalette* palette) {
    std::string text;
    if (!read_text_file(path, &text, std::ios::in)) {  // (text mode, as it was: a CRLF recipe reads as LF on Windows)
        if (err) *err = "Couldn't open " + path;
        return false;
    }
    std::string name = file_part(path);
    const size_t dot = name.rfind('.');
    if (dot != std::string::npos) name.resize(dot);
    return parse_texture_recipe(text, name, out, err, palette);
}

std::string write_texture_recipe(const TextureRecipe& r) {
    auto num = [](float v) {
        char b[32];
        std::snprintf(b, sizeof b, "%.6g", (double)v);
        return std::string(b);
    };
    auto colour = [&](const Vec3& c, const std::string& named) { return named.empty() ? num(c.x) + " " + num(c.y) + " " + num(c.z) : "@" + named; };
    std::string out;
    // (what it says, wrapped at the recipes' width)
    std::istringstream says(r.says);
    std::string row;
    for (std::string w; says >> w;) {
        if (!row.empty() && row.size() + 1 + w.size() > 118) out += "# " + row + "\n", row.clear();
        row += (row.empty() ? "" : " ") + w;
    }
    if (!row.empty()) out += "# " + row + "\n";
    // (what a base or a material is made of: only what isn't TexStuff's own)
    auto stuff = [&](const TexStuff& s) {
        const TexStuff own;
        std::string w;
        if (s.rough != own.rough) w += " rough " + num(s.rough);
        if (s.metal != own.metal) w += " metal " + num(s.metal);
        if (s.glow != own.glow) w += " glow " + num(s.glow);
        if (s.porous != own.porous) w += " porous " + num(s.porous);
        if (s.raise != own.raise) w += " raise " + num(s.raise);
        return w;
    };
    out += "size " + std::to_string(r.size) + "\n";
    out += "metres " + num(r.metres) + "\n";
    out += "base " + colour(r.base, r.base_name) + stuff(r.stuff) + "\n";
    if (r.seed) out += "seed " + std::to_string(r.seed) + "\n";
    for (const TexLayer& l : r.layers) {
        if (l.kind == TexLine::Material) {
            out += "material " + colour(l.color, l.color_name) + stuff(l.stuff) + "\n";
            continue;
        }
        std::string line = l.kind == TexLine::Mask ? std::string("mask ") + (l.invert ? "not " : "") + l.pattern : l.pattern;
        for (float v : l.args) line += " " + num(v);
        if (l.kind == TexLine::Mask) {
            out += line + (l.cut >= 0 ? " cut " + num(l.cut) : std::string()) + "\n";
            continue;
        }
        line.resize(std::max(line.size() + 1, (size_t)15), ' ');  // (what it does lined up, as the recipes have it)
        // (its colour's effect, left out of a line that only shapes)
        std::string shapes;
        auto shape = [&](float v, const char* up, const char* down) {  // (`down`: the word for less, else up's below 0)
            if (v > 0 || (v < 0 && !down)) shapes += std::string(" ") + up + " " + num(v);
            else if (v < 0) shapes += std::string(" ") + down + " " + num(-v);
        };
        shape(l.raise, "raise", "sink"), shape(l.rough, "rough", "smooth");
        shape(l.metal, "metal", nullptr), shape(l.glow, "glow", nullptr), shape(l.porous, "porous", nullptr);
        if (!shapes.empty() && l.effect == "darken" && l.amount == 0) {
            line += shapes.substr(1);
        } else {
            line += l.effect + " " + num(l.amount);
            if (l.effect == "tint") line += " " + colour(l.color, l.color_name);
            line += shapes;
        }
        out += line + "\n";
    }
    return out;
}

TexWear texture_wear(const TextureRecipe& r, int layer, float scale, bool own_colour, float amount) {
    TexWear w;
    w.layer = layer;
    w.per_metre = 1.0f / std::max(0.01f, r.metres * std::max(0.01f, scale));
    w.amount = std::clamp(amount, 0.0f, 1.0f);
    w.own_colour = own_colour;
    if (own_colour) w.tint = Vec3{1.0f / std::max(r.base.x, 0.02f), 1.0f / std::max(r.base.y, 0.02f), 1.0f / std::max(r.base.z, 0.02f)};
    return w;
}

// (the bake itself, colour and surface: asset/proc_texture_maps.cpp)

}  // namespace rz
