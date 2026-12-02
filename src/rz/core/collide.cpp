#include "collide.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace rz {

namespace {
// how far a box reaches along n from its centre
float reach(const Vec3& n, const Vec3& half) { return std::fabs(n.x) * half.x + std::fabs(n.y) * half.y + std::fabs(n.z) * half.z; }
}  // namespace

SweepHit sweep_brush(const Vec3& center, const Vec3& half, const Vec3& motion, const Brush& brush) {
    SweepHit out;
    float enter = -1.0f, leave = 1.0f;
    const Plane* hit_plane = nullptr;
    bool starts_out = false;
    for (const Plane& p : brush.planes) {
        const float dist = p.d + reach(p.n, half);
        const float d1 = dot(p.n, center) - dist;
        const float d2 = d1 + dot(p.n, motion);  // (from d1: no rounding from far-off coordinates when moving along it)
        // on the surface (or a hair into it, from rounding) counts as in front of it
        const bool in_front = d1 > -kClipEpsilon * 0.25f;
        if (in_front) starts_out = true;
        // in front of this plane all the way (or moving along it, or away): the brush can't be hit
        if (in_front && (d2 >= kClipEpsilon || d2 >= d1 - 1e-6f)) return out;
        if (!in_front && d2 <= 0) continue;  // behind it all the way
        if (d1 > d2) {
            // going in: stop kClipEpsilon short of it
            float f = (d1 - kClipEpsilon) / (d1 - d2);
            if (f < 0) f = 0;
            if (f > enter) {
                enter = f;
                hit_plane = &p;
            }
        } else {
            float f = (d1 + kClipEpsilon) / (d1 - d2);
            if (f > 1) f = 1;
            if (f < leave) leave = f;
        }
    }
    if (!starts_out) return out;  // (inside: let out)
    if (hit_plane && enter < leave && enter > -1.0f) {
        out.hit = true;
        out.t = enter < 0 ? 0 : enter;
        out.normal = hit_plane->n;
    }
    return out;
}

namespace {
thread_local const std::vector<int>* g_only = nullptr;
thread_local const std::vector<Brush>* g_only_of = nullptr;
}  // namespace

void collide_only(const std::vector<int>* near, const std::vector<Brush>* world) {
    g_only = near;
    g_only_of = near ? world : nullptr;
}

namespace {
const std::vector<Brush>* g_tree_of = nullptr;
const BrushTree* g_trees[kCollideTrees] = {};

// a path through the boxes: where it starts, one over its motion on each axis (and which axes it doesn't move along)
struct Path {
    Vec3 o, inv;
    bool still[3];
    Path(const Vec3& from, const Vec3& m) : o(from) {
        for (int a = 0; a < 3; a++) {
            still[a] = std::fabs(m[a]) < 1e-12f;
            inv[a] = still[a] ? 0.0f : 1.0f / m[a];
        }
    }
};
// the path (t in 0..tmax) against a box grown by g: whether it passes through it, and where it goes in (t)
inline bool path_box(const Path& p, const Aabb& b, const Vec3& g, float tmax, float* enter) {
    float t0 = 0, t1 = tmax;
    for (int a = 0; a < 3; a++) {
        const float lo = b.min[a] - g[a], hi = b.max[a] + g[a];
        if (p.still[a]) {
            if (p.o[a] < lo || p.o[a] > hi) return false;
            continue;
        }
        float ta = (lo - p.o[a]) * p.inv[a], tb = (hi - p.o[a]) * p.inv[a];
        if (ta > tb) std::swap(ta, tb);
        if (ta > t0) t0 = ta;
        if (tb < t1) t1 = tb;
        if (t0 > t1) return false;
    }
    *enter = t0;
    return true;
}

// each brush the segment's path (grown by `half`) may meet, the tree's nearest first; `f(i)` → the earliest t found so
// far (past it, nothing more is looked at)
template <class F>
void tree_path(const BrushTree& t, const Vec3& o, const Vec3& m, const Vec3& half, F&& f) {
    if (t.nodes.empty()) return;
    const Path p(o, m);
    float best = 1.0f;
    int stack[64];
    float stack_t[64];
    int n = 0;
    float te = 0;
    if (!path_box(p, t.nodes[0].box, half, best, &te)) return;
    stack[n] = 0, stack_t[n] = te, n++;
    while (n > 0) {
        n--;
        if (stack_t[n] > best) continue;
        const BrushTree::Node& nd = t.nodes[(size_t)stack[n]];
        if (nd.left < 0) {
            for (int k = 0; k < nd.count; k++) best = std::min(best, f(t.items[(size_t)(nd.first + k)]));
            continue;
        }
        float ta = 0, tb = 0;
        const bool ha = path_box(p, t.nodes[(size_t)nd.left].box, half, best, &ta);
        const bool hb = path_box(p, t.nodes[(size_t)nd.right].box, half, best, &tb);
        // (the further pushed first: the nearer looked at first)
        if (ha && hb && n + 2 <= 64) {
            if (ta <= tb) stack[n] = nd.right, stack_t[n] = tb, n++, stack[n] = nd.left, stack_t[n] = ta, n++;
            else stack[n] = nd.left, stack_t[n] = ta, n++, stack[n] = nd.right, stack_t[n] = tb, n++;
        } else {
            if (ha && n < 64) stack[n] = nd.left, stack_t[n] = ta, n++;
            if (hb && n < 64) stack[n] = nd.right, stack_t[n] = tb, n++;
        }
    }
}
// each brush whose box overlaps a box
template <class F>
void tree_box(const BrushTree& t, const Aabb& box, F&& f) {
    if (t.nodes.empty()) return;
    int stack[64];
    int n = 0;
    stack[n++] = 0;
    while (n > 0) {
        const BrushTree::Node& nd = t.nodes[(size_t)stack[--n]];
        const Aabb& b = nd.box;
        if (b.min.x > box.max.x || b.max.x < box.min.x || b.min.y > box.max.y || b.max.y < box.min.y || b.min.z > box.max.z || b.max.z < box.min.z) continue;
        if (nd.left < 0) {
            for (int k = 0; k < nd.count; k++)
                if (f(t.items[(size_t)(nd.first + k)])) return;  // (f → true: done)
            continue;
        }
        if (n + 2 <= 64) stack[n++] = nd.left, stack[n++] = nd.right;
    }
}
// the trees for this world, if any (nullptr: none)
bool trees_for(const std::vector<Brush>& world) {
    if (g_tree_of != &world) return false;
    for (const BrushTree* t : g_trees)
        if (t) return true;
    return false;
}
// each of the world's first n brushes the trees don't cover (they cover runs: those are jumped over whole)
template <class F>
void for_uncovered(int n, F&& f) {
    int i = 0;
    while (i < n) {
        const BrushTree* in = nullptr;
        for (const BrushTree* t : g_trees)
            if (t && t->covers(i)) in = t;
        if (in) {
            i = in->to;
            continue;
        }
        f(i);
        i++;
    }
}

// the loose brushes' grid (collide_loose_index): cells `cell` metres across in x and z from (x0, z0); each cell's brushes
// items[start[c], start[c + 1]); those over too many cells (a long plank, a big crate) looked at every time; each brush's
// first cell, so one seen in several of a query's cells is looked at once (no marks: queries run on any thread)
struct LooseGrid {
    const std::vector<Brush>* of = nullptr;
    size_t n = 0;
    float cell = 3.0f, x0 = 0, z0 = 0;
    int nx = 0, nz = 0;
    std::vector<int> start, items, wide;
    std::vector<int> first_x, first_z;  // (by brush: its first cell; -1, not in the grid)
};
LooseGrid g_loose;

// (the cells a box covers, clamped to the grid)
void loose_cells(const LooseGrid& g, const Aabb& b, int* cx0, int* cx1, int* cz0, int* cz1) {
    *cx0 = std::clamp((int)std::floor((b.min.x - g.x0) / g.cell), 0, g.nx - 1);
    *cx1 = std::clamp((int)std::floor((b.max.x - g.x0) / g.cell), 0, g.nx - 1);
    *cz0 = std::clamp((int)std::floor((b.min.z - g.z0) / g.cell), 0, g.nz - 1);
    *cz1 = std::clamp((int)std::floor((b.max.z - g.z0) / g.cell), 0, g.nz - 1);
}

// each loose brush a query's box might touch, once → false if the grid can't answer for this world or this box (then
// they're looked at one by one, as before)
template <class F>
bool for_loose_near(const std::vector<Brush>& world, const Aabb& box, F&& f) {
    const LooseGrid& g = g_loose;
    if (g.of != &world || g.n != world.size() || g.nx <= 0) return false;
    int cx0, cx1, cz0, cz1;
    loose_cells(g, box, &cx0, &cx1, &cz0, &cz1);
    if ((cx1 - cx0 + 1) * (cz1 - cz0 + 1) > 36) return false;  // (a long one: one by one)
    for (int i : g.wide) f(i);
    for (int z = cz0; z <= cz1; z++)
        for (int x = cx0; x <= cx1; x++) {
            const int c = z * g.nx + x;
            for (int k = g.start[(size_t)c]; k < g.start[(size_t)c + 1]; k++) {
                const int i = g.items[(size_t)k];
                // (once: only in the first of its cells the query covers)
                if (x == std::max(g.first_x[(size_t)i], cx0) && z == std::max(g.first_z[(size_t)i], cz0)) f(i);
            }
        }
    return true;
}
}  // namespace

void BrushTree::build(const std::vector<Brush>& world, int from_i, int to_i) {
    g_loose.of = nullptr;  // (the world's changed: the loose brushes' grid made again by its caller, as they're kept)
    const int f = std::max(0, from_i), t = std::min((int)world.size(), to_i);
    std::vector<Aabb> boxes;
    if (t > f) boxes.reserve((size_t)(t - f));
    for (int i = f; i < t; i++) boxes.push_back(world[(size_t)i].bounds);
    build_boxes(boxes, f);
}

void BrushTree::shift(int by) {
    from += by, to += by;
    for (int& i : items) i += by;
}

void BrushTree::cover_none(int from_i, int to_i) {
    nodes.clear(), items.clear();
    from = from_i, to = std::max(from_i, to_i);
}

void BrushTree::refit(const std::vector<Brush>& world) {
    // (a node's children always come after it (build_boxes), so from the last back each node's are already refit)
    const Aabb none{Vec3{1e30f, 1e30f, 1e30f}, Vec3{-1e30f, -1e30f, -1e30f}};
    auto add = [](Aabb& a, const Aabb& b) {
        for (int k = 0; k < 3; k++) a.min[k] = std::min(a.min[k], b.min[k]), a.max[k] = std::max(a.max[k], b.max[k]);
    };
    for (size_t n = nodes.size(); n-- > 0;) {
        Node& nd = nodes[n];
        Aabb box = none;
        if (nd.left < 0) {
            for (int k = nd.first; k < nd.first + nd.count; k++)
                if (k >= 0 && (size_t)k < items.size() && items[(size_t)k] >= 0 && (size_t)items[(size_t)k] < world.size()) add(box, world[(size_t)items[(size_t)k]].bounds);
        } else {
            add(box, nodes[(size_t)nd.left].box);
            if (nd.right >= 0) add(box, nodes[(size_t)nd.right].box);
        }
        nd.box = box;
    }
}

void BrushTree::build_boxes(const std::vector<Aabb>& boxes, int first) {
    nodes.clear(), items.clear();
    from = first, to = first + (int)boxes.size();
    if (to <= from) {
        from = to = 0;
        return;
    }
    for (int i = from; i < to; i++) items.push_back(i);
    std::vector<Vec3> mid((size_t)(to - from));
    for (int i = from; i < to; i++) mid[(size_t)(i - from)] = boxes[(size_t)(i - from)].center();
    // (read through plain pointers below: the same tree, but a debug build's checked indexing was most of its time: a
    // station's 18,124 brushes coming in)
    const Aabb* wb = boxes.data();  // (wb[i - from]: brush i's box)
    const Vec3* md = mid.data();
    int* ip = items.data();
    nodes.reserve((size_t)(to - from) * 2);
    auto area = [](const Aabb& b) {
        const Vec3 e = b.max - b.min;
        return e.x * e.y + e.y * e.z + e.z * e.x;
    };
    auto add = [](Aabb& a, const Aabb& b) {
        for (int k = 0; k < 3; k++) a.min[k] = std::min(a.min[k], b.min[k]), a.max[k] = std::max(a.max[k], b.max[k]);
    };
    const Aabb none{Vec3{1e30f, 1e30f, 1e30f}, Vec3{-1e30f, -1e30f, -1e30f}};
    // (each node split where the two halves' boxes, by their surface, times how many brushes each holds, are least: the
    // surface area heuristic, over 12 places along each axis; a node of four or fewer, or no split better, a leaf)
    constexpr int kBins = 12;
    struct Job {
        int node, first, count;
    };
    std::vector<Job> jobs;
    nodes.push_back(Node{});
    jobs.push_back(Job{0, 0, (int)items.size()});
    while (!jobs.empty()) {
        const Job j = jobs.back();
        jobs.pop_back();
        Aabb box = none, cb = none;
        for (int k = j.first; k < j.first + j.count; k++) {
            add(box, wb[ip[k] - from]);
            const Vec3& c = md[ip[k] - from];
            add(cb, Aabb{c, c});
        }
        nodes[(size_t)j.node].box = box;
        int best_axis = -1, best_bin = 0;
        float best_cost = area(box) * (float)j.count;  // (as a leaf)
        if (j.count > 4) {
            for (int ax = 0; ax < 3; ax++) {
                const float lo = cb.min[ax], ext = cb.max[ax] - cb.min[ax];
                if (ext < 1e-5f) continue;
                Aabb bb[kBins];
                int bn[kBins] = {};
                for (Aabb& q : bb) q = none;
                for (int k = j.first; k < j.first + j.count; k++) {
                    const int it = ip[k];
                    const int bi = std::min(kBins - 1, (int)((md[it - from][ax] - lo) / ext * kBins));
                    bn[bi]++, add(bb[bi], wb[it - from]);
                }
                // (the right sides' boxes and counts, from the right)
                float right_area[kBins];
                int right_n[kBins];
                Aabb r = none;
                int rn = 0;
                for (int bi = kBins - 1; bi > 0; bi--) {
                    rn += bn[bi];
                    if (bn[bi]) add(r, bb[bi]);
                    right_area[bi] = rn ? area(r) : 0.0f, right_n[bi] = rn;
                }
                Aabb l = none;
                int ln = 0;
                for (int bi = 0; bi < kBins - 1; bi++) {
                    ln += bn[bi];
                    if (bn[bi]) add(l, bb[bi]);
                    if (ln == 0 || right_n[bi + 1] == 0) continue;
                    const float cost = 0.5f * area(box) + area(l) * (float)ln + right_area[bi + 1] * (float)right_n[bi + 1];
                    if (cost < best_cost) best_cost = cost, best_axis = ax, best_bin = bi;
                }
            }
        }
        if (best_axis < 0) {
            if (j.count <= 8 || cb.max[0] - cb.min[0] + cb.max[1] - cb.min[1] + cb.max[2] - cb.min[2] < 1e-5f) {
                nodes[(size_t)j.node].first = j.first, nodes[(size_t)j.node].count = j.count;
                continue;
            }
            // (many, and no split better by the heuristic: halved at the middle of the longest side anyway)
            const Vec3 ext = cb.max - cb.min;
            best_axis = ext.x >= ext.y && ext.x >= ext.z ? 0 : ext.y >= ext.z ? 1 : 2;
            best_bin = -1;
        }
        int split;
        if (best_bin >= 0) {
            const float lo = cb.min[best_axis], ext = cb.max[best_axis] - cb.min[best_axis];
            const int* at = std::partition(ip + j.first, ip + j.first + j.count, [&](int it) {
                return std::min(kBins - 1, (int)((md[it - from][best_axis] - lo) / ext * kBins)) <= best_bin;
            });
            split = (int)(at - ip) - j.first;
        } else {
            split = j.count / 2;
            std::nth_element(ip + j.first, ip + j.first + split, ip + j.first + j.count, [&](int a, int b) { return md[a - from][best_axis] < md[b - from][best_axis]; });
        }
        if (split <= 0 || split >= j.count) split = j.count / 2;
        const int l = (int)nodes.size();
        nodes.push_back(Node{}), nodes.push_back(Node{});
        nodes[(size_t)j.node].left = l, nodes[(size_t)j.node].right = l + 1;
        jobs.push_back(Job{l, j.first, split});
        jobs.push_back(Job{l + 1, j.first + split, j.count - split});
    }
}

bool box_in_tree(const BrushTree& t, const std::vector<Brush>& world, const Vec3& center, const Vec3& half) {
    const Aabb box = Aabb::from_center(center, half);
    bool in = false;
    tree_box(t, box, [&](int i) {
        in = i < (int)world.size() && overlaps(box, world[(size_t)i].bounds) && box_in_brush(center, half, world[(size_t)i]);
        return in;
    });
    return in;
}

void brushes_in_box(const std::vector<Brush>& world, const Aabb& box, std::vector<int>* out) {
    out->clear();
    auto one = [&](int i) {
        if (overlaps(box, world[(size_t)i].bounds)) out->push_back(i);
    };
    if (trees_for(world)) {
        for (const BrushTree* t : g_trees)
            if (t)
                tree_box(*t, box, [&](int i) {
                    if (i < (int)world.size()) one(i);
                    return false;
                });
        for_uncovered((int)world.size(), one);
    } else {
        for (int i = 0; i < (int)world.size(); i++) one(i);
    }
}

void collide_trees(const std::vector<Brush>* world, const BrushTree* a, const BrushTree* b) { collide_trees_all(world, {a, b}); }

bool collide_trees_all(const std::vector<Brush>* world, const std::vector<const BrushTree*>& trees) {
    g_loose.of = nullptr;
    g_tree_of = world;
    for (int k = 0; k < kCollideTrees; k++) g_trees[k] = world && k < (int)trees.size() ? trees[(size_t)k] : nullptr;
    return (int)trees.size() <= kCollideTrees;
}

bool collide_loose_indexed(const std::vector<Brush>& world) { return g_loose.of == &world && g_loose.n == world.size(); }

void collide_loose_index(const std::vector<Brush>* world) {
    LooseGrid& g = g_loose;
    g.of = nullptr, g.nx = g.nz = 0;
    if (!world || !trees_for(*world)) return;
    static std::vector<int> loose;
    loose.clear();
    for_uncovered((int)world->size(), [&](int i) { loose.push_back(i); });
    if (loose.size() < 16) return;  // (a few: one by one is as quick)
    float x0 = 1e30f, x1 = -1e30f, z0 = 1e30f, z1 = -1e30f;
    for (int i : loose) {
        const Aabb& b = (*world)[(size_t)i].bounds;
        x0 = std::min(x0, b.min.x), x1 = std::max(x1, b.max.x), z0 = std::min(z0, b.min.z), z1 = std::max(z1, b.max.z);
    }
    // (cells 3 m across, wider if they're spread far: at most 96 a side)
    g.cell = std::max(3.0f, std::max(x1 - x0, z1 - z0) / 96.0f);
    g.x0 = x0, g.z0 = z0;
    g.nx = (int)((x1 - x0) / g.cell) + 1, g.nz = (int)((z1 - z0) / g.cell) + 1;
    g.start.assign((size_t)(g.nx * g.nz + 1), 0);
    g.first_x.assign(world->size(), -1), g.first_z.assign(world->size(), -1);
    g.wide.clear();
    // (counted, then placed)
    for (int i : loose) {
        int cx0, cx1, cz0, cz1;
        loose_cells(g, (*world)[(size_t)i].bounds, &cx0, &cx1, &cz0, &cz1);
        if ((cx1 - cx0 + 1) * (cz1 - cz0 + 1) > 9) {
            g.wide.push_back(i);
            continue;
        }
        g.first_x[(size_t)i] = cx0, g.first_z[(size_t)i] = cz0;
        for (int z = cz0; z <= cz1; z++)
            for (int x = cx0; x <= cx1; x++) g.start[(size_t)(z * g.nx + x) + 1]++;
    }
    for (size_t c = 1; c < g.start.size(); c++) g.start[c] += g.start[c - 1];
    g.items.assign((size_t)g.start.back(), 0);
    static std::vector<int> at;
    at.assign(g.start.begin(), g.start.end() - 1);
    for (int i : loose) {
        if (g.first_x[(size_t)i] < 0) continue;
        int cx0, cx1, cz0, cz1;
        loose_cells(g, (*world)[(size_t)i].bounds, &cx0, &cx1, &cz0, &cz1);
        for (int z = cz0; z <= cz1; z++)
            for (int x = cx0; x <= cx1; x++) g.items[(size_t)at[(size_t)(z * g.nx + x)]++] = i;
    }
    g.of = world, g.n = world->size();
}

SweepHit sweep_world(const Vec3& center, const Vec3& half, const Vec3& motion, const std::vector<Brush>& world) {
    SweepHit best;
    // the swept volume, to skip brushes it can't touch
    Aabb swept{center - half, center + half};
    for (int a = 0; a < 3; a++) {
        if (motion[a] < 0) swept.min[a] += motion[a];
        else swept.max[a] += motion[a];
        swept.min[a] -= 2 * kClipEpsilon;
        swept.max[a] += 2 * kClipEpsilon;
    }
    auto one = [&](int i) {
        const Aabb& b = world[(size_t)i].bounds;
        if (b.min.x > swept.max.x || b.max.x < swept.min.x || b.min.y > swept.max.y || b.max.y < swept.min.y ||
            b.min.z > swept.max.z || b.max.z < swept.min.z)
            return;
        SweepHit h = sweep_brush(center, half, motion, world[(size_t)i]);
        if (h.hit && (h.t < best.t || (h.t == best.t && best.hit && i < best.brush))) {  // (a tie: the first brush, however they're looked at)
            best = h;
            best.brush = i;
        }
    };
    if (g_only && g_only_of == &world) {
        for (int i : *g_only)
            if (i >= 0 && i < (int)world.size()) one(i);
    } else if (trees_for(world)) {
        // (through the trees, nearest first, stopping past the nearest hit: their boxes grown by the box, and a hair more
        // than a hit can stop short of what it meets)
        const Vec3 grow = half + Vec3{4 * kClipEpsilon, 4 * kClipEpsilon, 4 * kClipEpsilon};
        for (const BrushTree* t : g_trees)
            if (t)
                tree_path(*t, center, motion, grow, [&](int i) {
                    if (i < (int)world.size()) one(i);
                    return best.hit ? best.t + 1e-4f : 1.0f;
                });
        if (!for_loose_near(world, swept, one)) for_uncovered((int)world.size(), one);
    } else {
        for (int i = 0; i < (int)world.size(); i++) one(i);
    }
    return best;
}

RayHit raycast(const std::vector<Brush>& world, const Vec3& from, const Vec3& dir, float max_dist) {
    RayHit r;
    SweepHit h = sweep_world(from, Vec3{}, dir * max_dist, world);
    if (!h.hit) return r;
    r.hit = true;
    r.dist = h.t * max_dist;
    r.point = from + dir * r.dist;
    r.normal = h.normal;
    r.brush = h.brush;
    return r;
}

float solid_through(const Brush& b, const Vec3& from, const Vec3& to) {
    if (b.planes.empty()) return 0.0f;  // (no faces: nothing there)
    // the segment clipped to the brush's inside (each plane's inside: dot(n, p) < d)
    float t0 = 0, t1 = 1;
    for (const Plane& p : b.planes) {
        const float da = dot(p.n, from) - p.d, db = dot(p.n, to) - p.d;
        if (da >= 0 && db >= 0) return 0.0f;
        if (da >= 0) t0 = std::max(t0, da / (da - db));       // (coming in through it)
        else if (db >= 0) t1 = std::min(t1, da / (da - db));  // (going out through it)
        if (t0 >= t1) return 0.0f;
    }
    return t1 - t0;
}

float solid_along(const std::vector<Brush>& world, const Vec3& from, const Vec3& to, int skip) {
    const Vec3 d = to - from;
    const float len = length(d);
    if (len < 1e-6f) return 0.0f;
    const Aabb seg{Vec3{std::min(from.x, to.x), std::min(from.y, to.y), std::min(from.z, to.z)},
                   Vec3{std::max(from.x, to.x), std::max(from.y, to.y), std::max(from.z, to.z)}};
    float total = 0;
    auto one = [&](int i) {
        const Brush& b = world[(size_t)i];
        if (i == skip || !overlaps(seg, b.bounds)) return;
        total += solid_through(b, from, to) * len;
    };
    if (trees_for(world)) {
        for (const BrushTree* t : g_trees)
            if (t) tree_box(*t, seg, [&](int i) {
                    if (i < (int)world.size()) one(i);
                    return false;
                });
        if (!for_loose_near(world, seg, one)) for_uncovered((int)world.size(), one);
    } else {
        for (int i = 0; i < (int)world.size(); i++) one(i);
    }
    return total;
}

bool box_in_brush(const Vec3& center, const Vec3& half, const Brush& brush) {
    if (brush.planes.empty()) return false;  // (one with no faces holds nothing: put away, or a door standing open)
    for (const Plane& p : brush.planes)
        if (dot(p.n, center) - (p.d + reach(p.n, half)) > -1e-4f) return false;
    return true;
}

bool box_in_world(const Vec3& center, const Vec3& half, const std::vector<Brush>& world) {
    Aabb box = Aabb::from_center(center, half);
    if (g_only && g_only_of == &world) {
        for (int i : *g_only)
            if (i >= 0 && i < (int)world.size() && overlaps(box, world[(size_t)i].bounds) && box_in_brush(center, half, world[(size_t)i])) return true;
        return false;
    }
    if (trees_for(world)) {
        bool in = false;
        for (const BrushTree* t : g_trees)
            if (t && !in)
                tree_box(*t, box, [&](int i) {
                    in = i < (int)world.size() && overlaps(box, world[(size_t)i].bounds) && box_in_brush(center, half, world[(size_t)i]);
                    return in;
                });
        if (in) return true;
        auto one = [&](int i) { in = in || (overlaps(box, world[(size_t)i].bounds) && box_in_brush(center, half, world[(size_t)i])); };
        if (!for_loose_near(world, box, one)) for_uncovered((int)world.size(), one);
        return in;
    }
    for (const Brush& b : world)
        if (overlaps(box, b.bounds) && box_in_brush(center, half, b)) return true;
    return false;
}

}  // namespace rz
