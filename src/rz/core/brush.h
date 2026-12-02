// RZ Engine: brushes. The world's solid shapes are convex brushes, as in Quake and Source: a brush is the space
// behind all of a set of planes. A box is six of them; a ramp is five (one sloped); anything convex is some number
// of them. Collision traces the player's box against brushes (collide.h); the renderer draws their faces.
//
// Bevels: tracing a box (not a point) against a brush means keeping the box's centre out of the brush grown by the
// box (their Minkowski sum). Pushing each face out by how far the box reaches along its normal gives most of that
// shape, but at a sharp edge it overshoots (a sloped face pushed out reaches past where the brush ends), and a box
// would catch on nothing there. The sum's other faces are the box's own (axis-aligned planes at the brush's bounds)
// and one for each brush edge with each axis (cross products). Those are the bevel planes: collision only.
#pragma once
#include <string>
#include <utility>
#include <vector>

#include "math.h"

namespace rz {

struct Aabb {
    Vec3 min, max;
    Vec3 center() const { return (min + max) * 0.5f; }
    Vec3 half() const { return (max - min) * 0.5f; }
    static Aabb from_center(const Vec3& c, const Vec3& h) { return {c - h, c + h}; }
};

inline bool in_box(const Aabb& b, const Vec3& p) {
    return p.x >= b.min.x && p.x <= b.max.x && p.y >= b.min.y && p.y <= b.max.y && p.z >= b.min.z && p.z <= b.max.z;
}

// Does a ray from `from` along `dir` meet the box within `reach` (dir need not be unit: reach is in its lengths)? `t`: how
// far along, where it first does (0 from inside it)
inline bool ray_box(const Vec3& from, const Vec3& dir, const Aabb& b, float reach, float* t = nullptr) {
    float lo = 0, hi = reach;
    const float o[3] = {from.x, from.y, from.z}, d[3] = {dir.x, dir.y, dir.z}, mn[3] = {b.min.x, b.min.y, b.min.z}, mx[3] = {b.max.x, b.max.y, b.max.z};
    for (int k = 0; k < 3; k++) {
        if (d[k] == 0.0f) {
            if (o[k] < mn[k] || o[k] > mx[k]) return false;
            continue;
        }
        float a = (mn[k] - o[k]) / d[k], c = (mx[k] - o[k]) / d[k];
        if (a > c) std::swap(a, c);
        lo = a > lo ? a : lo, hi = c < hi ? c : hi;
        if (lo > hi) return false;
    }
    if (t) *t = lo;
    return true;
}

inline bool overlaps(const Aabb& a, const Aabb& b, float eps = 0.0f) {
    return a.min.x < b.max.x - eps && a.max.x > b.min.x + eps && a.min.y < b.max.y - eps && a.max.y > b.min.y + eps &&
           a.min.z < b.max.z - eps && a.max.z > b.min.z + eps;
}

// The points x with dot(n, x) == d. A brush is where dot(n, x) <= d for all its planes (n points out of it).
struct Plane {
    Vec3 n;
    float d = 0;
};

struct Brush {
    std::vector<Plane> planes;                // its faces first (`faces` of them), then the bevels
    int faces = 0;
    std::vector<std::vector<Vec3>> polygons;  // each face's corners, counter-clockwise seen from outside
    Aabb bounds;
    Vec3 color{0.5f, 0.5f, 0.5f};             // linear RGB
    // what a hand can hold. Neither: nothing.
    bool climbable = false;                   // its ledges (the edges of its tops) can be held: a parkour course's
    bool grippable = false;                   // a handhold: held anywhere on it (rebar, a piton, a handle, a climbing wall)
    // rough a scrapable thing that hits it hard enough breaks into scrap
    // (game/scrap.h)
    bool abrasive = false;
    std::string texture;                      // a procedural texture's name (textures\<name>.txt), or none: its colour
    bool casts_shadow = true;                 // into the shadow maps (render/lighting.h): the hall's ceiling doesn't
    float mesh_cell = 0;                      // (drawn: its faces cut into squares this big; 0, the usual 4 m. The stress plane's far floor: coarser)
};

// Finish a brush whose `planes` are its faces: its corners, polygons, bounds and bevels. → false if the planes don't
// close a solid. Faces that turn out to touch it nowhere are dropped.
bool build_brush(Brush& b);

Brush box_brush(const Vec3& min, const Vec3& max, const Vec3& color);
// A box turned any way: its centre, half size along each of its own axes, and those axes (unit, at right angles).
Brush oriented_box_brush(const Vec3& center, const Vec3& half, const Vec3 axes[3], const Vec3& color);
// A ramp filling the box min..max: its top slopes from the floor at one end to the box's full height at the other.
// `rise` is the way it goes up: {0,0,-1} is higher toward -Z (X or Z only).
Brush ramp_brush(const Vec3& min, const Vec3& max, const Vec3& rise, const Vec3& color);

// ---- cuts (the reset's R11, "boolean cuts that can add detail and interest to surfaces"): a box taken
// out of brushes, its sides closed and surfaced as the brush is (they're the pieces' own faces). A convex brush minus a
// box is at most six convex pieces: split by each of the box's faces in turn, what's outside that face kept, what's
// inside carried on; what's inside all six is the hole. A box that stops inside a wall leaves the wall behind it: an
// alcove. The box: its centre, its half size along each of its own axes, and those axes (unit, at right angles).
std::vector<Brush> brush_minus_box(const Brush& b, const Vec3& center, const Vec3& half, const Vec3 axes[3]);
// Every brush in `world` the box meets, cut, its pieces where it was in the list (the brushes after it move along).
// → how many were cut.
int cut_brushes(std::vector<Brush>& world, const Vec3& center, const Vec3& half, const Vec3 axes[3]);
int cut_brushes(std::vector<Brush>& world, const Aabb& box);  // (a box square to the world)

}  // namespace rz
