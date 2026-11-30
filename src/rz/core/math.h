// RZ Engine: the math, written for the engine (no library).
// Conventions: right-handed, +Y up, the camera looks down -Z. Matrices are column-major (m[column][row]) and
// multiply column vectors (clip = proj * view * world), the way the shaders read them.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <utility>

namespace rz {

constexpr float kPi = 3.14159265358979323846f;

struct Vec2 {
    float x = 0, y = 0;
};

struct Vec3 {
    float x = 0, y = 0, z = 0;
    constexpr Vec3() = default;
    constexpr Vec3(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}
    constexpr Vec3 operator+(const Vec3& b) const { return {x + b.x, y + b.y, z + b.z}; }
    constexpr Vec3 operator-(const Vec3& b) const { return {x - b.x, y - b.y, z - b.z}; }
    constexpr Vec3 operator-() const { return {-x, -y, -z}; }
    constexpr Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
    constexpr Vec3 operator/(float s) const { return {x / s, y / s, z / s}; }
    Vec3& operator+=(const Vec3& b) { x += b.x; y += b.y; z += b.z; return *this; }
    Vec3& operator-=(const Vec3& b) { x -= b.x; y -= b.y; z -= b.z; return *this; }
    Vec3& operator*=(float s) { x *= s; y *= s; z *= s; return *this; }
    float& operator[](int i) { return i == 0 ? x : i == 1 ? y : z; }
    float operator[](int i) const { return i == 0 ? x : i == 1 ? y : z; }
};
inline constexpr Vec3 operator*(float s, const Vec3& v) { return v * s; }
inline constexpr float dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline constexpr Vec3 cross(const Vec3& a, const Vec3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float length(const Vec3& v) { return std::sqrt(dot(v, v)); }
inline Vec3 normalize(const Vec3& v) {
    float l = length(v);
    return l > 1e-8f ? v / l : Vec3{};
}
inline Vec3 lerp(const Vec3& a, const Vec3& b, float t) { return a + (b - a) * t; }
inline float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

// ---- the small helpers every system used to carry its own copy of (the same formulas, one home)
constexpr float kTau = 2.0f * kPi;        // a whole turn
constexpr float kGravity = 9.81f;         // m/s², what falls fall at
inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }
// 0..1 eased (clamped, then the cubic 3t² − 2t³)
inline float smooth01(float t) {
    t = clampf(t, 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}
// ---- colours (the palette's mixer): the game's colours are linear; what's picked by eye is the screen's
// (the gamma 2.2 the passes use), and hue, saturation and value are of that. Each 0..1; hue wraps round
inline Vec3 gamma_encode(const Vec3& lin) { return {std::pow(clampf(lin.x, 0, 1), 1 / 2.2f), std::pow(clampf(lin.y, 0, 1), 1 / 2.2f), std::pow(clampf(lin.z, 0, 1), 1 / 2.2f)}; }
inline Vec3 gamma_decode(const Vec3& c) { return {std::pow(clampf(c.x, 0, 1), 2.2f), std::pow(clampf(c.y, 0, 1), 2.2f), std::pow(clampf(c.z, 0, 1), 2.2f)}; }
// (x hue, y saturation, z value; a grey's hue 0)
inline Vec3 rgb_to_hsv(const Vec3& c) {
    const float mx = std::fmax(c.x, std::fmax(c.y, c.z)), mn = std::fmin(c.x, std::fmin(c.y, c.z)), d = mx - mn;
    float h = 0;
    if (d > 1e-6f) {
        if (mx == c.x) h = (c.y - c.z) / d;
        else if (mx == c.y) h = 2 + (c.z - c.x) / d;
        else h = 4 + (c.x - c.y) / d;
        h /= 6;
        if (h < 0) h += 1;
    }
    return {h, mx > 1e-6f ? d / mx : 0.0f, mx};
}
inline Vec3 hsv_to_rgb(const Vec3& hsv) {
    const float h = (hsv.x - std::floor(hsv.x)) * 6, s = clampf(hsv.y, 0, 1), v = clampf(hsv.z, 0, 1);
    const int i = (int)h % 6;
    const float f = h - std::floor(h), p = v * (1 - s), q = v * (1 - s * f), t = v * (1 - s * (1 - f));
    switch (i) {
        case 0: return {v, t, p};
        case 1: return {q, v, p};
        case 2: return {p, v, t};
        case 3: return {p, q, v};
        case 4: return {t, p, v};
        default: return {v, p, q};
    }
}
// v drawn toward target by rate (a second), stepped by dt: never past it
inline float approach(float v, float target, float rate, float dt) { return v + (target - v) * clampf(rate * dt, 0.0f, 1.0f); }
// an angle brought into -π..π (the shortest way round)
inline float wrap_pi(float a) { return std::remainder(a, kTau); }
// an angle into -π..π by whole turns taken off one at a time (feet, the Stalker, the Gallop): not quite wrap_pi (the
// two part at the edges: ±π itself, large angles, infinities), so it's its own function
inline float wrap_angle(float a) {
    while (a > kPi) a -= kTau;
    while (a < -kPi) a += kTau;
    return a;
}
// from, turned toward to by at most `most`
inline float turn_toward(float from, float to, float most) { return from + clampf(wrap_pi(to - from), -most, most); }
// the yaw that looks along d (0 looks down -Z, as look_dir)
inline float yaw_of(const Vec3& d) { return std::atan2(-d.x, -d.z); }
// a camera's (or a body's) way: turned by yaw about +Y (0 looks down -Z) and pitch (up is positive)
inline Vec3 look_dir(float yaw, float pitch) {
    float cp = std::cos(pitch);
    return Vec3{-std::sin(yaw) * cp, std::sin(pitch), -std::cos(yaw) * cp};
}
inline Vec3 yaw_fwd(float yaw) { return Vec3{-std::sin(yaw), 0, -std::cos(yaw)}; }   // level, the way yaw faces
inline Vec3 yaw_right(float yaw) { return Vec3{std::cos(yaw), 0, -std::sin(yaw)}; }  // level, to its right
// v with its height taken out
inline Vec3 flat(const Vec3& v) { return Vec3{v.x, 0, v.z}; }
// v made unit length, or `fallback` if it's shorter than eps (sites differ in eps: pass the one they used)
inline Vec3 unit_or(const Vec3& v, const Vec3& fallback, float eps = 1e-6f) {
    const float l = length(v);
    return l > eps ? v / l : fallback;
}
// v flattened and made unit length, or `or_else`
inline Vec3 flat_unit(const Vec3& v, const Vec3& or_else, float eps = 1e-4f) {
    const Vec3 f = flat(v);
    const float l = length(f);
    return l > eps ? f / l : or_else;
}
// v with its part along the unit normal n taken out (onto the plane n is square to)
inline Vec3 project(const Vec3& v, const Vec3& n) { return v - n * dot(v, n); }
// some unit vector square to n. Two conventions are in use; they give different vectors, so each keeps its name:
// any_square_x tries X first (bugs, the Cloakers); any_square_up tries +Y unless n is nearly vertical (Tumblers, ants)
inline Vec3 any_square_x(const Vec3& n) {
    Vec3 a = cross(n, Vec3{1, 0, 0});
    if (length(a) < 0.1f) a = cross(n, Vec3{0, 0, 1});
    return normalize(a);
}
inline Vec3 any_square_up(const Vec3& n) { return normalize(std::fabs(n.y) < 0.9f ? cross(n, Vec3{0, 1, 0}) : cross(n, Vec3{1, 0, 0})); }
// a / b rounded toward -∞ (for grid squares at negative coordinates)
inline int floor_div(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

struct Vec4 {
    float x = 0, y = 0, z = 0, w = 0;
};

struct Mat4 {
    float m[4][4] = {};  // m[column][row]
    static Mat4 identity() {
        Mat4 r;
        for (int i = 0; i < 4; i++) r.m[i][i] = 1.0f;
        return r;
    }
    Mat4 operator*(const Mat4& b) const {
        Mat4 r;
        for (int c = 0; c < 4; c++)
            for (int rr = 0; rr < 4; rr++) {
                float s = 0;
                for (int k = 0; k < 4; k++) s += m[k][rr] * b.m[c][k];
                r.m[c][rr] = s;
            }
        return r;
    }
    Vec4 operator*(const Vec4& v) const {
        return {m[0][0] * v.x + m[1][0] * v.y + m[2][0] * v.z + m[3][0] * v.w,
                m[0][1] * v.x + m[1][1] * v.y + m[2][1] * v.z + m[3][1] * v.w,
                m[0][2] * v.x + m[1][2] * v.y + m[2][2] * v.z + m[3][2] * v.w,
                m[0][3] * v.x + m[1][3] * v.y + m[2][3] * v.z + m[3][3] * v.w};
    }
};

// Perspective for a huge world: reversed depth (near -> 1, infinitely far -> 0) with a 0..1 depth range (as SDL's GPU
// API, Direct3D and Metal use). A float depth buffer then keeps its precision where it's needed, all the way out:
// a megastructure kilometres deep doesn't flicker. Depth test: GREATER; clear depth: 0.
inline Mat4 perspective_reversed_infinite(float fov_y_radians, float aspect, float near_z) {
    float f = 1.0f / std::tan(fov_y_radians * 0.5f);
    Mat4 r;
    r.m[0][0] = f / aspect;
    r.m[1][1] = f;
    r.m[2][3] = -1.0f;    // clip.w = -view.z (the distance in front of the camera)
    r.m[3][2] = near_z;   // clip.z = near, so depth = near / distance
    return r;
}

// A camera at eye, turned by yaw (about +Y; 0 looks down -Z) and pitch (up is positive).
inline Mat4 view_from_angles(const Vec3& eye, float yaw, float pitch) {
    float cy = std::cos(yaw), sy = std::sin(yaw), cp = std::cos(pitch), sp = std::sin(pitch);
    Vec3 fwd{-sy * cp, sp, -cy * cp};
    Vec3 right = normalize(cross(fwd, Vec3{0, 1, 0}));
    Vec3 up = cross(right, fwd);
    Mat4 v = Mat4::identity();
    v.m[0][0] = right.x; v.m[1][0] = right.y; v.m[2][0] = right.z;
    v.m[0][1] = up.x;    v.m[1][1] = up.y;    v.m[2][1] = up.z;
    v.m[0][2] = -fwd.x;  v.m[1][2] = -fwd.y;  v.m[2][2] = -fwd.z;
    v.m[3][0] = -dot(right, eye);
    v.m[3][1] = -dot(up, eye);
    v.m[3][2] = dot(fwd, eye);
    return v;
}

// ---- half floats (a GPU texture's 16-bit floats: the baked light volume's, render/lighting.h)
// A float as a half's bits (IEEE 754 binary16): rounded to the nearest (ties to even), too big for one: infinity,
// too small: a subnormal or zero, NaN kept a NaN.
inline uint16_t half_bits(float f) {
    uint32_t x;
    std::memcpy(&x, &f, sizeof x);
    const uint32_t sign = (x >> 16) & 0x8000u, m = x & 0x7fffffu;
    const int raw = (int)((x >> 23) & 0xffu);
    if (raw == 0xff) return (uint16_t)(sign | 0x7c00u | (m ? 0x200u : 0u));
    const int e = raw - 127 + 15;
    if (e >= 31) return (uint16_t)(sign | 0x7c00u);
    if (e <= 0) {
        if (e < -10) return (uint16_t)sign;
        const uint32_t mm = m | 0x800000u;
        const int shift = 14 - e;
        uint32_t h = mm >> shift;
        const uint32_t rem = mm & ((1u << shift) - 1u), half = 1u << (shift - 1);
        if (rem > half || (rem == half && (h & 1u))) h++;
        return (uint16_t)(sign | h);
    }
    uint32_t h = ((uint32_t)e << 10) | (m >> 13);
    const uint32_t rem = m & 0x1fffu;
    if (rem > 0x1000u || (rem == 0x1000u && (h & 1u))) h++;  // (a carry into the exponent is right: up to the next power)
    return (uint16_t)(sign | h);
}

// ---- rotations as quaternions (x, y, z: the axis * sin(angle/2); w: cos(angle/2)), and affine matrix helpers
struct Quat {
    float x = 0, y = 0, z = 0, w = 1;
};
inline Quat operator*(const Quat& a, const Quat& b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
inline Quat conj(const Quat& q) { return {-q.x, -q.y, -q.z, q.w}; }
inline Quat qnormalize(const Quat& q) {
    float l = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    return l > 1e-12f ? Quat{q.x / l, q.y / l, q.z / l, q.w / l} : Quat{};
}
inline Quat axis_angle(const Vec3& axis, float angle) {
    Vec3 a = normalize(axis) * std::sin(angle * 0.5f);
    return {a.x, a.y, a.z, std::cos(angle * 0.5f)};
}
inline Vec3 rotate(const Quat& q, const Vec3& v) {
    Vec3 u{q.x, q.y, q.z};
    Vec3 t = cross(u, v) * 2.0f;
    return v + t * q.w + cross(u, t);
}
// The shortest turn taking direction a onto direction b (both need not be unit length).
inline Quat from_to(const Vec3& a, const Vec3& b) {
    Vec3 na = normalize(a), nb = normalize(b);
    float d = dot(na, nb);
    if (d < -0.9999f) {
        // opposite: half a turn about any axis square to a
        Vec3 axis = cross(na, Vec3{1, 0, 0});
        if (dot(axis, axis) < 1e-6f) axis = cross(na, Vec3{0, 1, 0});
        return axis_angle(axis, kPi);
    }
    Vec3 c = cross(na, nb);
    return qnormalize(Quat{c.x, c.y, c.z, 1.0f + d});
}
inline Quat slerp(Quat a, const Quat& b, float t) {
    float d = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    if (d < 0) { a = Quat{-a.x, -a.y, -a.z, -a.w}; d = -d; }
    if (d > 0.9995f) return qnormalize(Quat{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t});
    float th = std::acos(d), s = std::sin(th), wa = std::sin((1 - t) * th) / s, wb = std::sin(t * th) / s;
    return {a.x * wa + b.x * wb, a.y * wa + b.y * wb, a.z * wa + b.z * wb, a.w * wa + b.w * wb};
}
inline Mat4 mat_from_quat(const Quat& q) {
    Mat4 r = Mat4::identity();
    float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z, xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z, wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;
    r.m[0][0] = 1 - 2 * (yy + zz); r.m[0][1] = 2 * (xy + wz);     r.m[0][2] = 2 * (xz - wy);
    r.m[1][0] = 2 * (xy - wz);     r.m[1][1] = 1 - 2 * (xx + zz); r.m[1][2] = 2 * (yz + wx);
    r.m[2][0] = 2 * (xz + wy);     r.m[2][1] = 2 * (yz - wx);     r.m[2][2] = 1 - 2 * (xx + yy);
    return r;
}
// The rotation in a matrix (its columns' scale taken out).
inline Quat quat_from_mat(const Mat4& m) {
    Vec3 c0 = normalize(Vec3{m.m[0][0], m.m[0][1], m.m[0][2]}), c1 = normalize(Vec3{m.m[1][0], m.m[1][1], m.m[1][2]}),
         c2 = normalize(Vec3{m.m[2][0], m.m[2][1], m.m[2][2]});
    float tr = c0.x + c1.y + c2.z;
    Quat q;
    if (tr > 0) {
        float s = std::sqrt(tr + 1.0f) * 2;
        q = {(c1.z - c2.y) / s, (c2.x - c0.z) / s, (c0.y - c1.x) / s, 0.25f * s};
    } else if (c0.x > c1.y && c0.x > c2.z) {
        float s = std::sqrt(1.0f + c0.x - c1.y - c2.z) * 2;
        q = {0.25f * s, (c1.x + c0.y) / s, (c2.x + c0.z) / s, (c1.z - c2.y) / s};
    } else if (c1.y > c2.z) {
        float s = std::sqrt(1.0f + c1.y - c0.x - c2.z) * 2;
        q = {(c1.x + c0.y) / s, 0.25f * s, (c2.y + c1.z) / s, (c2.x - c0.z) / s};
    } else {
        float s = std::sqrt(1.0f + c2.z - c0.x - c1.y) * 2;
        q = {(c2.x + c0.z) / s, (c2.y + c1.z) / s, 0.25f * s, (c0.y - c1.x) / s};
    }
    return qnormalize(q);
}
inline Mat4 mat_translate(const Vec3& t) {
    Mat4 r = Mat4::identity();
    r.m[3][0] = t.x; r.m[3][1] = t.y; r.m[3][2] = t.z;
    return r;
}
inline Mat4 mat_scale(float s) {
    Mat4 r = Mat4::identity();
    r.m[0][0] = r.m[1][1] = r.m[2][2] = s;
    return r;
}
inline Vec3 mat_point(const Mat4& m, const Vec3& p) {
    return {m.m[0][0] * p.x + m.m[1][0] * p.y + m.m[2][0] * p.z + m.m[3][0], m.m[0][1] * p.x + m.m[1][1] * p.y + m.m[2][1] * p.z + m.m[3][1],
            m.m[0][2] * p.x + m.m[1][2] * p.y + m.m[2][2] * p.z + m.m[3][2]};
}
inline Vec3 mat_dir(const Mat4& m, const Vec3& d) {
    return {m.m[0][0] * d.x + m.m[1][0] * d.y + m.m[2][0] * d.z, m.m[0][1] * d.x + m.m[1][1] * d.y + m.m[2][1] * d.z,
            m.m[0][2] * d.x + m.m[1][2] * d.y + m.m[2][2] * d.z};
}
inline Vec3 mat_origin(const Mat4& m) { return {m.m[3][0], m.m[3][1], m.m[3][2]}; }
// The inverse of an affine matrix (rotation, scale, shear and translation; no projection).
inline Mat4 mat_inverse_affine(const Mat4& a) {
    const float(*m)[4] = a.m;
    float c00 = m[1][1] * m[2][2] - m[2][1] * m[1][2], c01 = m[2][1] * m[0][2] - m[0][1] * m[2][2], c02 = m[0][1] * m[1][2] - m[1][1] * m[0][2];
    float det = m[0][0] * c00 + m[1][0] * c01 + m[2][0] * c02;
    Mat4 r = Mat4::identity();
    if (std::fabs(det) < 1e-30f) return r;
    float id = 1.0f / det;
    r.m[0][0] = c00 * id; r.m[0][1] = c01 * id; r.m[0][2] = c02 * id;
    r.m[1][0] = (m[2][0] * m[1][2] - m[1][0] * m[2][2]) * id;
    r.m[1][1] = (m[0][0] * m[2][2] - m[2][0] * m[0][2]) * id;
    r.m[1][2] = (m[1][0] * m[0][2] - m[0][0] * m[1][2]) * id;
    r.m[2][0] = (m[1][0] * m[2][1] - m[2][0] * m[1][1]) * id;
    r.m[2][1] = (m[2][0] * m[0][1] - m[0][0] * m[2][1]) * id;
    r.m[2][2] = (m[0][0] * m[1][1] - m[1][0] * m[0][1]) * id;
    Vec3 t = mat_dir(r, Vec3{m[3][0], m[3][1], m[3][2]});
    r.m[3][0] = -t.x; r.m[3][1] = -t.y; r.m[3][2] = -t.z;
    return r;
}

// Any 4 x 4 matrix's inverse (a projection's too: Gauss-Jordan elimination, partial pivoting); identity if it has none.
inline Mat4 inverse(const Mat4& a) {
    float t[4][8];
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++) t[r][c] = a.m[c][r], t[r][c + 4] = r == c ? 1.0f : 0.0f;
    for (int c = 0; c < 4; c++) {
        int piv = c;
        for (int r = c + 1; r < 4; r++)
            if (std::fabs(t[r][c]) > std::fabs(t[piv][c])) piv = r;
        if (std::fabs(t[piv][c]) < 1e-30f) return Mat4::identity();
        if (piv != c)
            for (int k = 0; k < 8; k++) std::swap(t[c][k], t[piv][k]);
        const float d = 1.0f / t[c][c];
        for (int k = 0; k < 8; k++) t[c][k] *= d;
        for (int r = 0; r < 4; r++) {
            if (r == c) continue;
            const float f = t[r][c];
            if (f != 0)
                for (int k = 0; k < 8; k++) t[r][k] -= f * t[c][k];
        }
    }
    Mat4 out;
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++) out.m[c][r] = t[r][c + 4];
    return out;
}

}  // namespace rz
