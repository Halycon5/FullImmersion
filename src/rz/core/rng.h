// RZ Engine: random numbers and hashes, one copy. Every system keeps its own seed (so a test's runs are the same, and so
// one system's draws don't shuffle another's): pass the seed in. These are the exact formulas each file used to carry
// locally (xorshift32 for nearly everything; an LCG in a few places); their streams are unchanged.
#pragma once
#include <cstdint>
#include <string_view>

namespace rz {

// xorshift32: the next state (never pass a zero seed: it would stay zero; see rnd01_or)
inline uint32_t xorshift32(uint32_t& s) {
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
}
// [0, 1): the high 24 bits of the next xorshift state
inline float rnd01(uint32_t& s) { return (float)(xorshift32(s) >> 8) / 16777216.0f; }
// lo..hi
inline float rnd_range(uint32_t& s, float lo, float hi) { return lo + (hi - lo) * rnd01(s); }
// the pointer form with a stand-in for a zero seed (each system has its own stand-in constant; keep it)
inline float rnd01_or(uint32_t* s, uint32_t if_zero) {
    uint32_t x = *s ? *s : if_zero;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return (float)(x >> 8) / 16777216.0f;
}
// the linear congruential one (the audio's, the Tumblers', the hands' twitch): the next state, and [0, 1) from it
inline uint32_t lcg32(uint32_t& s) { return s = s * 1664525u + 1013904223u; }
inline float lcg01(uint32_t& s) { return (float)(lcg32(s) >> 8) / 16777216.0f; }
// a seed stirred into a well-spread one (for seeding a stream from a small number: a prop's, a word's)
inline uint32_t stir_seed(uint32_t seed) { return seed * 2654435761u + 0x9e3779b9u; }
// lowbias32: a good 32-bit integer hash
inline uint32_t lowbias32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352dU;
    x ^= x >> 15;
    x *= 0x846ca68bU;
    x ^= x >> 16;
    return x;
}
// [0, 1) from a hash (the Tumblers' hash01: the low 24 bits)
inline float hash01(uint32_t x) { return (float)(lowbias32(x) & 0xffffffu) / 16777216.0f; }
// FNV-1a: a piece of text's hash (the same text, the same number, everywhere: a name's, a gun's build's)
inline uint32_t hash_text(std::string_view s) {
    uint32_t h = 2166136261u;
    for (const char c : s) h = (h ^ (uint8_t)c) * 16777619u;
    return h;
}

}  // namespace rz
