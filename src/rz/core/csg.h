// RZ Engine: solid booleans on closed meshes, for cutting one model into another as the game reads it. BSP trees, as
// Evan Wallace's csg.js builds them (tools/avatar/csg.py is the same in Python). Polygons in, polygons out: each corner
// carries its normal and whatever else it has (`CsgCorner::extra`, interpolated along a cut; `ref`, the corner it came
// nearest, for what can't be interpolated: a skin's joints). What's cut keeps its smooth shading; a cut's own walls are
// the cutter's faces, turned round.
#pragma once
#include <vector>

#include "math.h"

namespace rz {

struct CsgCorner {
    Vec3 pos, normal;
    float extra[4] = {0, 0, 0, 0};  // (a model's uv, its marking's place: interpolated)
    int ref = -1;                   // (the original corner it came nearest)
};
struct CsgPoly {
    std::vector<CsgCorner> corners;  // convex, counter-clockwise seen from outside
    int tag = 0;                     // whose it was (a part's, a cutter's)
};

// A with B taken out of it: A's surface outside B, and B's inside A turned round (its walls). A's polygons that B
// doesn't cut come back whole. Both closed (each a solid; B may be several, apart); B's convex pieces that overlap each
// other should be taken out one at a time (`csg_pieces`).
std::vector<CsgPoly> csg_subtract(const std::vector<CsgPoly>& a, const std::vector<CsgPoly>& b);
// A mesh's triangles split into the pieces that share no corner (by position): a cutter's closed pieces, one by one.
std::vector<std::vector<CsgPoly>> csg_pieces(const std::vector<CsgPoly>& polys);

}  // namespace rz
