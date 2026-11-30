// RZ Engine: a recipe baked (asset/proc_texture.h): its colour, and its surface (Locus's P1, S6, World's W7: "a recipe
// stacks materials, each a base and its patterns, blended by a mask the recipe makes (noise, patches, a height band, an
// edge-wear band) ... The bank bakes more than colour: a normal (from the patterns' heights), a roughness, an emissive
// band"). Each material is made up from its colour and stuff by its patterns, then laid over what's before it where its
// masks say; the surface's normal comes from its heights' slopes, how open it is from how far a texel sits under the ones
// round it. Everything wraps, as the patterns do, so the maps tile with the colour.
#include "proc_texture.h"

#include <algorithm>
#include <cmath>

#include "../core/rng.h"

namespace rz {

namespace {

float smooth_between(float a, float b, float x) {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
// toward 1 by k (0..1), or toward 0 by -k
float toward(float v, float k) { return k >= 0 ? v + (1.0f - v) * k : v * (1.0f + k); }
uint8_t unorm(float v) { return (uint8_t)std::lround(255.0f * std::clamp(v, 0.0f, 1.0f)); }
uint8_t snorm(float v) { return (uint8_t)std::lround(128.0f + 127.0f * std::clamp(v, -1.0f, 1.0f)); }

// a surface being made, a texel each: its colour (linear) and, when the recipe has a surface, its height and stuff
struct Sheet {
    std::vector<Vec3> c;
    std::vector<float> h, rough, metal, glow, porous;
    void fill(size_t n, const Vec3& colour, const TexStuff& s, bool surface) {
        c.assign(n, colour);
        if (!surface) return;
        h.assign(n, 0.5f), rough.assign(n, s.rough), metal.assign(n, s.metal), glow.assign(n, s.glow), porous.assign(n, s.porous);
    }
};

// `over` laid on `under` where `mask` says (0 under, 1 over)
void lay(Sheet& under, const Sheet& over, const std::vector<float>& mask, bool surface) {
    for (size_t i = 0; i < under.c.size(); i++) {
        const float k = mask[i];
        under.c[i] = under.c[i] + (over.c[i] - under.c[i]) * k;
        if (!surface) continue;
        under.h[i] += (over.h[i] - under.h[i]) * k;
        under.rough[i] += (over.rough[i] - under.rough[i]) * k;
        under.metal[i] += (over.metal[i] - under.metal[i]) * k;
        under.glow[i] += (over.glow[i] - under.glow[i]) * k;
        under.porous[i] += (over.porous[i] - under.porous[i]) * k;
    }
}

int wrap_at(int i, int n) { return ((i % n) + n) % n; }

// how steep the height is at each texel (its change a texel, either way across)
std::vector<float> steepness(const std::vector<float>& h, int S) {
    std::vector<float> g(h.size());
    for (int y = 0; y < S; y++)
        for (int x = 0; x < S; x++) {
            const float dx = h[(size_t)y * S + wrap_at(x + 1, S)] - h[(size_t)y * S + wrap_at(x - 1, S)];
            const float dy = h[(size_t)wrap_at(y + 1, S) * S + x] - h[(size_t)wrap_at(y - 1, S) * S + x];
            g[(size_t)y * S + x] = 0.5f * std::sqrt(dx * dx + dy * dy);
        }
    return g;
}

// each texel the most (or, `mean`, the average) within `r` texels of it, a square (rows, then columns)
std::vector<float> spread(const std::vector<float>& v, int S, int r, bool mean) {
    std::vector<float> a(v.size()), b(v.size());
    for (int pass = 0; pass < 2; pass++) {
        const std::vector<float>& from = pass == 0 ? v : a;
        std::vector<float>& to = pass == 0 ? a : b;
        for (int y = 0; y < S; y++)
            for (int x = 0; x < S; x++) {
                float m = mean ? 0.0f : -1e9f;
                for (int k = -r; k <= r; k++) {
                    const float s = pass == 0 ? from[(size_t)y * S + wrap_at(x + k, S)] : from[(size_t)wrap_at(y + k, S) * S + x];
                    m = mean ? m + s : std::max(m, s);
                }
                to[(size_t)y * S + x] = mean ? m / (float)(2 * r + 1) : m;
            }
    }
    return b;
}

// a mask's line, 0..1 a texel: its source (a pattern; the height so far; an edge-wear band where it steps), made sharp at
// its cut, turned over
std::vector<float> mask_of(const TexLayer& l, const Sheet& under, int S, uint32_t seed) {
    std::vector<float> m;
    if (l.pattern == "height") {
        m = under.h;
    } else if (l.pattern == "wear") {
        const int width = std::clamp((int)std::lround(l.args.empty() ? 2.0f : l.args[0]), 1, 8);
        m = spread(steepness(under.h, S), S, (width - 1) / 2, false);  // (a step's own two texels at 2, wider beyond)
        for (float& v : m) v = std::clamp(v * 8.0f, 0.0f, 1.0f);  // ✎ (a step of a quarter of the height across two texels: all of it)
    } else {
        m = bake_pattern(l, S, seed);
    }
    for (float& v : m) {
        if (l.cut >= 0) v = smooth_between(l.cut - 0.04f, l.cut + 0.04f, v);  // ✎ (its edge a texel or so soft)
        if (l.invert) v = 1.0f - v;
    }
    return m;
}

TexMaps bake(const TextureRecipe& r, bool maps) {
    const int S = r.size;
    const size_t n = (size_t)S * S;
    const bool surface = texture_has_surface(r);
    Sheet done, cur;
    cur.fill(n, r.base, r.stuff, surface);
    std::vector<float> mask;
    bool over = false;  // (a material begun over the ones before it: `cur` laid on `done` where `mask` says, when it ends)
    for (size_t li = 0; li < r.layers.size(); li++) {
        const TexLayer& l = r.layers[li];
        const uint32_t seed = lowbias32(r.seed * 7919u + (uint32_t)li * 104729u + 17u);
        if (l.kind == TexLine::Material) {
            if (over) lay(done, cur, mask, surface);
            else done = cur;
            over = true;
            cur.fill(n, l.color, l.stuff, surface);
            for (size_t i = 0; surface && i < n; i++) cur.h[i] = std::clamp(done.h[i] + l.stuff.raise, 0.0f, 1.0f);  // (on what it's over)
            mask.assign(n, 1.0f);
            continue;
        }
        if (l.kind == TexLine::Mask) {
            if (!over) continue;  // (a mask on the first: nothing under it to show)
            const std::vector<float> m = mask_of(l, done, S, seed);
            for (size_t i = 0; i < n; i++) mask[i] *= m[i];
            continue;
        }
        const std::vector<float> p = bake_pattern(l, S, seed);
        for (size_t i = 0; i < n; i++) {
            const float k = std::clamp(l.amount * p[i], 0.0f, 1.0f);
            Vec3& v = cur.c[i];
            if (l.effect == "darken") v = v * (1.0f - k);
            else if (l.effect == "lighten") v = v + (Vec3{1, 1, 1} - v) * k;
            else v = v + (l.color - v) * k;
        }
        if (!surface) continue;
        for (size_t i = 0; i < n; i++) {
            if (l.raise != 0) cur.h[i] = std::clamp(cur.h[i] + l.raise * p[i], 0.0f, 1.0f);
            if (l.rough != 0) cur.rough[i] = toward(cur.rough[i], std::clamp(l.rough * p[i], -1.0f, 1.0f));
            if (l.metal != 0) cur.metal[i] = toward(cur.metal[i], std::clamp(l.metal * p[i], -1.0f, 1.0f));
            if (l.glow != 0) cur.glow[i] = toward(cur.glow[i], std::clamp(l.glow * p[i], -1.0f, 1.0f));
            if (l.porous != 0) cur.porous[i] = toward(cur.porous[i], std::clamp(l.porous * p[i], -1.0f, 1.0f));
        }
    }
    if (over) lay(done, cur, mask, surface);
    else done = std::move(cur);

    TexMaps out;
    out.colour.resize(n * 4);
    for (size_t i = 0; i < n; i++) {
        const float ch[3] = {done.c[i].x, done.c[i].y, done.c[i].z};
        for (int k = 0; k < 3; k++) out.colour[i * 4 + k] = (uint8_t)std::lround(255.0f * std::pow(std::clamp(ch[k], 0.0f, 1.0f), 1.0f / 2.2f));
        out.colour[i * 4 + 3] = 255;
    }
    if (!maps) return out;
    out.shape.resize(n * 4), out.stuff.resize(n * 4);
    if (!surface) {
        for (size_t i = 0; i < n; i++)
            for (int k = 0; k < 4; k++) out.shape[i * 4 + k] = kFlatShape[k], out.stuff[i * 4 + k] = kFlatStuff[k];
        return out;
    }
    // the normal from the height's slopes (its span kTexRelief texels deep: the same relief at any size), how open from
    // how far each texel sits under the ones round it (✎ two texels round; a quarter of the height under them, a crevice)
    const float slope = kTexRelief / 2.0f;
    const std::vector<float> around = spread(done.h, S, 2, true);
    for (int y = 0; y < S; y++)
        for (int x = 0; x < S; x++) {
            const size_t i = (size_t)y * S + x;
            const float su = (done.h[(size_t)y * S + wrap_at(x + 1, S)] - done.h[(size_t)y * S + wrap_at(x - 1, S)]) * slope;
            const float sv = (done.h[(size_t)wrap_at(y + 1, S) * S + x] - done.h[(size_t)wrap_at(y - 1, S) * S + x]) * slope;
            const float len = std::sqrt(su * su + sv * sv + 1.0f);
            out.shape[i * 4 + 0] = snorm(-su / len);
            out.shape[i * 4 + 1] = snorm(-sv / len);
            out.shape[i * 4 + 2] = unorm(done.h[i]);
            out.shape[i * 4 + 3] = unorm(1.0f - std::clamp((around[i] - done.h[i]) * 4.0f, 0.0f, 1.0f));
            out.stuff[i * 4 + 0] = unorm(done.rough[i]);
            out.stuff[i * 4 + 1] = unorm(done.metal[i]);
            out.stuff[i * 4 + 2] = unorm(done.glow[i]);
            out.stuff[i * 4 + 3] = unorm(done.porous[i]);
        }
    return out;
}

}  // namespace

bool texture_has_surface(const TextureRecipe& r) {
    const TexStuff own;
    if (r.stuff.rough != own.rough || r.stuff.metal != own.metal || r.stuff.glow != own.glow || r.stuff.porous != own.porous) return true;
    for (const TexLayer& l : r.layers)
        if (l.kind != TexLine::Pattern || l.raise != 0 || l.rough != 0 || l.metal != 0 || l.glow != 0 || l.porous != 0) return true;
    return false;
}

std::vector<uint8_t> bake_texture(const TextureRecipe& r) { return bake(r, false).colour; }

TexMaps bake_texture_maps(const TextureRecipe& r) { return bake(r, true); }

}  // namespace rz
