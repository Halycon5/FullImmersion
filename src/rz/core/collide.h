// RZ Engine: sweeping a box through a world of brushes (Quake and Source do it this way).
// The player is a box (in Source, a 32 x 72 unit hull). Moving it is tracing its centre as a point against each
// brush grown by the box: every plane pushed out by how far the box reaches along its normal (with the bevels in
// brush.h, that's exactly the grown shape). The point's segment is clipped plane by plane: where it enters the last
// of the planes it starts in front of, before leaving any, is where it hits.
//
// A trace stops kClipEpsilon short of what it hits (measured straight out from the surface), so the next one starts
// clearly outside: a mover never ends up a rounding error inside a wall.
#pragma once
#include <vector>

#include "brush.h"

namespace rz {

constexpr float kClipEpsilon = 0.001f;  // a millimetre

struct SweepHit {
    bool hit = false;
    float t = 1.0f;  // the fraction of the motion it can safely go (0..1)
    Vec3 normal{};   // the surface it touched (pointing out of the brush)
    int brush = -1;  // which brush
};

// Sweep a box (center, half size) by motion against one brush. Starting inside it doesn't count as a hit (the mover
// is let out instead of stuck); touching and moving along or away doesn't either.
SweepHit sweep_brush(const Vec3& center, const Vec3& half, const Vec3& motion, const Brush& brush);
// Against a list of brushes: the earliest hit.
SweepHit sweep_world(const Vec3& center, const Vec3& half, const Vec3& motion, const std::vector<Brush>& world);
// A ray (a point moving from `from` along dir, a unit vector) against the world, up to max_dist.
struct RayHit {
    bool hit = false;
    Vec3 point{};
    Vec3 normal{};
    float dist = 0;
    int brush = -1;
};
RayHit raycast(const std::vector<Brush>& world, const Vec3& from, const Vec3& dir, float max_dist);
// How much solid lies between two points (metres of it, along the line: every brush's share added; `skip` a brush to
// leave out, -1 none): radiation's shielding (game/radiation.h).
float solid_along(const std::vector<Brush>& world, const Vec3& from, const Vec3& to, int skip = -1);
// The share (0..1) of the segment from..to inside one brush (0: none; one with no faces holds nothing): solid_along's
// for one brush, and the light volume's walls thinner than its cells (render/light_volume.h)
float solid_through(const Brush& b, const Vec3& from, const Vec3& to);

// Does a box overlap a brush (by more than a hair)? (One with no faces holds nothing: a door standing open, a brush put
// away; solid_along passes through it too.)
bool box_in_brush(const Vec3& center, const Vec3& half, const Brush& brush);
bool box_in_world(const Vec3& center, const Vec3& half, const std::vector<Brush>& world);

// Only these brushes of `world` are looked at by sweep_world (and so raycast) and box_in_world while it's set, on this
// thread (nullptr: all of them again). For a burst of queries all in one small place: your movement sweeps the world a
// few dozen times a tick, and the stress test found most of that time went on skipping brushes far off.
void collide_only(const std::vector<int>* near, const std::vector<Brush>* world);

// A tree of a run of a world's brushes' bounds (a bounding-volume hierarchy every ray and sweep looked at every brush,
// one by one, so their cost grew with the level; through the tree, about as the log of it). Each node's box holds its two
// children's (or, a leaf, its few brushes'); a ray or a sweep goes down only into the boxes its path passes through,
// nearest first, and stops looking past the nearest hit found. Built again when the brushes it covers change (it keeps
// their indices and boxes, not them).
struct BrushTree {
    struct Node {
        Aabb box;
        int left = -1, right = -1;  // (children; -1: a leaf...)
        int first = 0, count = 0;   // (... its brushes: items[first, first + count))
    };
    std::vector<Node> nodes;  // (nodes[0] the root)
    std::vector<int> items;   // the brushes' indices in the world
    int from = 0, to = 0;     // the run of the world it covers: [from, to)
    void build(const std::vector<Brush>& world, int from, int to);
    // (the ride without a hitch) the same from the brushes' boxes alone, the first of them `first` in the world: on
    // any thread, touching nothing but itself (a docked station's or level's, made on the way); moved along the world by
    // `by` (its run and every index); or covering a run with nothing in it (parked places: no query looks at them)
    void build_boxes(const std::vector<Aabb>& boxes, int first);
    void shift(int by);
    void cover_none(int from_i, int to_i);
    // its boxes made again from the brushes' as they are now, its shape kept (wiki inari/seamless-train)
    void refit(const std::vector<Brush>& world);
    bool covers(int i) const { return i >= from && i < to; }
};
// Queries of `world` (sweep_world, raycast, box_in_world, solid_along) go through these trees for the brushes they cover,
// and look at the rest one by one (nullptr: none). Not per thread: every thread's queries use them (read only: they're
// built between queries, never during). collide_only, when set, still comes first.
void collide_trees(const std::vector<Brush>* world, const BrushTree* a, const BrushTree* b = nullptr);
// ... any number of them, to kCollideTrees (nullptr in the list: none there; those past the most, left out, said by → false)
inline constexpr int kCollideTrees = 8;
bool collide_trees_all(const std::vector<Brush>* world, const std::vector<const BrushTree*>& trees);
// The brushes the trees don't cover (the props', moving every tick): a grid over them by x and z, so a short ray, sweep or
// box looks only at those in the cells it passes through rather than every one (the sixth stress test: in
// debug, skipping the props' brushes one by one was most of a bug's ray). Made again by its caller whenever they change
// (each tick, after Physics::keep_collision_brushes), between queries, never during; read only by them, on any thread. It
// stands only while the world's size is what it was; a long query (the sun's ray) looks at them one by one as before.
// nullptr: none.
void collide_loose_index(const std::vector<Brush>* world);
bool collide_loose_indexed(const std::vector<Brush>& world);  // (whether it stands for this world now)
// whether a box overlaps any of the brushes a tree covers (only those: the world's still part, say)
bool box_in_tree(const BrushTree& t, const std::vector<Brush>& world, const Vec3& center, const Vec3& half);
// the indices of the world's brushes whose boxes overlap `box` (for collide_only): the same set as a scan of them all,
// found through the trees where they cover (the rest one by one), so not in index order
void brushes_in_box(const std::vector<Brush>& world, const Aabb& box, std::vector<int>* out);

}  // namespace rz
