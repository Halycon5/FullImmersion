#include "brush.h"

#include <cmath>

namespace rz {

namespace {
// Built in doubles: the corners come from clipping huge polygons, where floats would lose millimetres.
struct D3 {
    double x, y, z;
};
D3 d3(const Vec3& v) { return {v.x, v.y, v.z}; }
double ddot(const D3& a, const D3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
D3 dcross(const D3& a, const D3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
D3 dadd(const D3& a, const D3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
D3 dscale(const D3& a, double s) { return {a.x * s, a.y * s, a.z * s}; }
D3 dnorm(const D3& a) {
    double l = std::sqrt(ddot(a, a));
    return l > 0 ? dscale(a, 1.0 / l) : a;
}

// Keep the part of a polygon behind the plane (dot(n, x) <= d).
std::vector<D3> clip(const std::vector<D3>& poly, const D3& n, double d) {
    std::vector<D3> out;
    const size_t count = poly.size();
    for (size_t i = 0; i < count; i++) {
        const D3& a = poly[i];
        const D3& b = poly[(i + 1) % count];
        double da = ddot(n, a) - d, db = ddot(n, b) - d;
        if (da <= 0) out.push_back(a);
        if ((da < 0 && db > 0) || (da > 0 && db < 0)) {
            double t = da / (da - db);
            out.push_back(dadd(a, dscale(dadd(b, dscale(a, -1)), t)));
        }
    }
    return out;
}

bool same_plane(const Plane& a, const Vec3& n, float d) {
    return dot(a.n, n) > 0.9999f && std::fabs(a.d - d) < 1e-3f;
}
}  // namespace

bool build_brush(Brush& b) {
    std::vector<Plane> faces(b.planes.begin(), b.planes.begin() + (b.faces ? b.faces : (int)b.planes.size()));
    for (Plane& p : faces) {
        float l = length(p.n);
        p.n = p.n / l;
        p.d /= l;
    }
    b.planes.clear();
    b.polygons.clear();
    std::vector<Vec3> corners;
    for (size_t i = 0; i < faces.size(); i++) {
        const D3 n = d3(faces[i].n);
        // a huge square on this plane, wound counter-clockwise about n, cut down by every other plane
        D3 u = std::fabs(n.y) < 0.9 ? dnorm(dcross({0, 1, 0}, n)) : dnorm(dcross({1, 0, 0}, n));
        D3 v = dcross(n, u);
        D3 c = dscale(n, faces[i].d);
        const double s = 1e5;
        std::vector<D3> poly = {dadd(c, dadd(dscale(u, -s), dscale(v, -s))), dadd(c, dadd(dscale(u, s), dscale(v, -s))),
                                dadd(c, dadd(dscale(u, s), dscale(v, s))), dadd(c, dadd(dscale(u, -s), dscale(v, s)))};
        for (size_t j = 0; j < faces.size() && poly.size() >= 3; j++)
            if (j != i) poly = clip(poly, d3(faces[j].n), faces[j].d);
        if (poly.size() < 3) continue;  // (this plane doesn't touch the brush)
        std::vector<Vec3> fp;
        for (const D3& p : poly) fp.push_back(Vec3{(float)p.x, (float)p.y, (float)p.z});
        b.planes.push_back(faces[i]);
        b.polygons.push_back(fp);
        corners.insert(corners.end(), fp.begin(), fp.end());
    }
    b.faces = (int)b.planes.size();
    if (b.faces < 4 || corners.empty()) return false;
    b.bounds = {corners[0], corners[0]};
    for (const Vec3& p : corners)
        for (int a = 0; a < 3; a++) {
            if (p[a] < b.bounds.min[a]) b.bounds.min[a] = p[a];
            if (p[a] > b.bounds.max[a]) b.bounds.max[a] = p[a];
        }

    // bevels: a plane counts if the whole brush is behind it and it isn't one of the faces already
    auto add_bevel = [&](Vec3 n) {
        float l = length(n);
        if (l < 1e-5f) return;
        n = n / l;
        float d = -1e30f;
        for (const Vec3& p : corners) d = std::fmax(d, dot(n, p));
        for (const Plane& p : b.planes)
            if (same_plane(p, n, d)) return;
        b.planes.push_back({n, d});
    };
    for (int a = 0; a < 3; a++)
        for (float s : {-1.0f, 1.0f}) {
            Vec3 n{};
            n[a] = s;
            add_bevel(n);
        }
    for (const auto& poly : b.polygons)
        for (size_t i = 0; i < poly.size(); i++) {
            Vec3 e = poly[(i + 1) % poly.size()] - poly[i];
            if (dot(e, e) < 1e-8f) continue;
            for (int a = 0; a < 3; a++) {
                Vec3 axis{};
                axis[a] = 1;
                Vec3 n = cross(e, axis);
                if (dot(n, n) < 1e-10f) continue;
                n = normalize(n);
                // (add_bevel puts the plane on the brush's outside along n; only a plane through this edge is a bevel)
                for (Vec3 m : {n, -n}) {
                    float d = dot(m, poly[i]);
                    bool supports = true;
                    for (const Vec3& p : corners)
                        if (dot(m, p) > d + 1e-4f) {
                            supports = false;
                            break;
                        }
                    if (supports) add_bevel(m);
                }
            }
        }
    return true;
}

Brush box_brush(const Vec3& min, const Vec3& max, const Vec3& color) {
    Brush b;
    b.color = color;
    b.planes = {{{1, 0, 0}, max.x}, {{-1, 0, 0}, -min.x}, {{0, 1, 0}, max.y}, {{0, -1, 0}, -min.y}, {{0, 0, 1}, max.z}, {{0, 0, -1}, -min.z}};
    build_brush(b);
    return b;
}

Brush oriented_box_brush(const Vec3& center, const Vec3& half, const Vec3 axes[3], const Vec3& color) {
    Brush b;
    b.color = color;
    for (int a = 0; a < 3; a++) {
        const float reach = half[a];
        b.planes.push_back({axes[a], dot(axes[a], center) + reach});
        b.planes.push_back({-axes[a], -dot(axes[a], center) + reach});
    }
    build_brush(b);
    return b;
}

Brush ramp_brush(const Vec3& min, const Vec3& max, const Vec3& rise, const Vec3& color) {
    Brush b;
    b.color = color;
    const int axis = std::fabs(rise.x) > 0.5f ? 0 : 2;
    const float s = rise[axis] > 0 ? 1.0f : -1.0f;
    const float len = max[axis] - min[axis], h = max.y - min.y;
    // the low end is on the floor at the -s side, the high end the full height at the +s side
    const float low = s > 0 ? min[axis] : max[axis];
    Vec3 n{};  // the slope's normal: up, and back toward the low end
    n.y = len;
    n[axis] = -s * h;
    n = normalize(n);
    Vec3 on{};  // a point on the slope (the low edge)
    on[axis] = low;
    on.y = min.y;
    b.planes = {{{0, -1, 0}, -min.y}, {n, dot(n, on)}};
    // the sides, and the tall end
    const int side = axis == 0 ? 2 : 0;
    Vec3 sp{}, sm{};
    sp[side] = 1;
    sm[side] = -1;
    b.planes.push_back({sp, max[side]});
    b.planes.push_back({sm, -min[side]});
    Vec3 back{};
    back[axis] = s;
    b.planes.push_back({back, s > 0 ? max[axis] : -min[axis]});
    build_brush(b);
    return b;
}

// ---- cuts
namespace {
// the box's six faces, each with its normal out of the box
void box_faces(const Vec3& center, const Vec3& half, const Vec3 axes[3], Plane out[6]) {
    for (int a = 0; a < 3; a++) {
        out[2 * a] = Plane{axes[a], dot(axes[a], center) + half[a]};
        out[2 * a + 1] = Plane{-axes[a], -dot(axes[a], center) + half[a]};
    }
}
// a brush made from these planes as its faces (the others' look kept), if they close something more than a sliver
bool made_from(const Brush& look, std::vector<Plane> planes, Brush* out) {
    *out = look;
    out->planes = std::move(planes);
    out->faces = 0;
    out->polygons.clear();
    if (!build_brush(*out)) return false;
    const Vec3 size = out->bounds.max - out->bounds.min;
    return size.x > 1e-3f && size.y > 1e-3f && size.z > 1e-3f;  // (✎ a millimetre: thinner is the float's noise, not a piece)
}
}  // namespace

std::vector<Brush> brush_minus_box(const Brush& b, const Vec3& center, const Vec3& half, const Vec3 axes[3]) {
    Plane box[6];
    box_faces(center, half, axes, box);
    std::vector<Brush> out;
    std::vector<Plane> inside(b.planes.begin(), b.planes.begin() + b.faces);
    for (const Plane& face : box) {
        std::vector<Plane> outside = inside;
        outside.push_back(Plane{-face.n, -face.d});  // (the side of this face away from the box)
        Brush piece;
        if (made_from(b, std::move(outside), &piece)) out.push_back(std::move(piece));
        inside.push_back(face);
    }
    return out;
}

int cut_brushes(std::vector<Brush>& world, const Vec3& center, const Vec3& half, const Vec3 axes[3]) {
    Vec3 reach{};
    for (int a = 0; a < 3; a++) reach = reach + Vec3{std::fabs(axes[a].x), std::fabs(axes[a].y), std::fabs(axes[a].z)} * half[a];
    const Aabb near_box{center - reach, center + reach};
    Plane box[6];
    box_faces(center, half, axes, box);
    std::vector<Brush> out;
    out.reserve(world.size());
    int cut = 0;
    for (Brush& b : world) {
        // (the box really in it: the brush and the box together close something)
        Brush both;
        std::vector<Plane> planes(b.planes.begin(), b.planes.begin() + b.faces);
        planes.insert(planes.end(), box, box + 6);
        if (!overlaps(b.bounds, near_box) || !made_from(b, std::move(planes), &both)) {
            out.push_back(std::move(b));
            continue;
        }
        for (Brush& piece : brush_minus_box(b, center, half, axes)) out.push_back(std::move(piece));
        cut++;
    }
    world = std::move(out);
    return cut;
}

int cut_brushes(std::vector<Brush>& world, const Aabb& box) {
    const Vec3 axes[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    return cut_brushes(world, box.center(), box.half(), axes);
}

}  // namespace rz
