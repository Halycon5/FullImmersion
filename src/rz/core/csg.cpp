// RZ Engine: solid booleans on closed meshes see csg.h. Worked in doubles, a
// tree's nodes in one list (no recursion: a long thin mesh makes a deep tree).
#include "csg.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>
#include <utility>

namespace rz {

namespace {

constexpr double kEps = 1e-5;  // ✎ (how near a plane a corner is on it: model units, metres for a body)
enum { kCoplanar = 0, kFront = 1, kBack = 2, kSpanning = 3 };

struct D3 {
    double x = 0, y = 0, z = 0;
};
D3 operator+(D3 a, D3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
D3 operator-(D3 a, D3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
D3 operator*(D3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }
double dotd(D3 a, D3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
D3 crossd(D3 a, D3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
D3 d3(Vec3 v) { return {v.x, v.y, v.z}; }
Vec3 v3(D3 v) { return {(float)v.x, (float)v.y, (float)v.z}; }

struct Corner {
    D3 pos, normal;
    float extra[4];
    int ref;
};
struct Poly {
    std::vector<Corner> c;
    D3 n;
    double w = 0;
    int tag = 0;
    int src = -1;  // (the polygon of A's it's a piece of: put back whole if none of it's cut away)
};

D3 newell(const std::vector<Corner>& c) {
    D3 n;
    for (size_t i = 0; i < c.size(); i++) n = n + crossd(c[i].pos, c[(i + 1) % c.size()].pos);
    return n;
}
double area(const Poly& p) {
    const D3 n = newell(p.c);
    return 0.5 * std::sqrt(dotd(n, n));
}
Poly flipped(const Poly& p) {
    Poly q = p;
    std::reverse(q.c.begin(), q.c.end());
    for (Corner& k : q.c) k.normal = k.normal * -1.0;
    q.n = p.n * -1.0, q.w = -p.w;
    return q;
}

void split(D3 pn, double pw, const Poly& poly, std::vector<Poly>& cofront, std::vector<Poly>& coback, std::vector<Poly>& front,
           std::vector<Poly>& back) {
    const size_t k = poly.c.size();
    int kind = 0;
    std::vector<int> types(k);
    for (size_t i = 0; i < k; i++) {
        const double t = dotd(pn, poly.c[i].pos) - pw;
        types[i] = t < -kEps ? kBack : t > kEps ? kFront : kCoplanar;
        kind |= types[i];
    }
    if (kind == kCoplanar) {
        (dotd(pn, poly.n) > 0 ? cofront : coback).push_back(poly);
    } else if (kind == kFront) {
        front.push_back(poly);
    } else if (kind == kBack) {
        back.push_back(poly);
    } else {
        Poly f, b;
        f.n = b.n = poly.n, f.w = b.w = poly.w, f.tag = b.tag = poly.tag, f.src = b.src = poly.src;
        for (size_t i = 0; i < k; i++) {
            const size_t j = (i + 1) % k;
            const Corner& ci = poly.c[i];
            const Corner& cj = poly.c[j];
            if (types[i] != kBack) f.c.push_back(ci);
            if (types[i] != kFront) b.c.push_back(ci);
            if ((types[i] | types[j]) == kSpanning) {
                const double s = (pw - dotd(pn, ci.pos)) / dotd(pn, cj.pos - ci.pos);
                Corner v;
                v.pos = ci.pos + (cj.pos - ci.pos) * s;
                D3 nn = ci.normal + (cj.normal - ci.normal) * s;
                const double ln = std::sqrt(dotd(nn, nn));
                v.normal = ln > 0 ? nn * (1.0 / ln) : nn;
                for (int e = 0; e < 4; e++) v.extra[e] = ci.extra[e] + (cj.extra[e] - ci.extra[e]) * (float)s;
                v.ref = s < 0.5 ? ci.ref : cj.ref;
                f.c.push_back(v), b.c.push_back(v);
            }
        }
        if (f.c.size() >= 3) front.push_back(std::move(f));
        if (b.c.size() >= 3) back.push_back(std::move(b));
    }
}

struct Node {
    bool has = false;
    D3 pn;
    double pw = 0;
    int front = -1, back = -1;
    std::vector<Poly> polys;
};

struct Tree {
    std::vector<Node> nodes;

    explicit Tree(const std::vector<Poly>& polys) {
        nodes.emplace_back();
        std::vector<std::pair<int, std::vector<Poly>>> work{{0, polys}};
        while (!work.empty()) {
            auto [nd, ps] = std::move(work.back());
            work.pop_back();
            if (ps.empty()) continue;
            if (!nodes[(size_t)nd].has) nodes[(size_t)nd].has = true, nodes[(size_t)nd].pn = ps[0].n, nodes[(size_t)nd].pw = ps[0].w;
            std::vector<Poly> front, back, mine;
            for (const Poly& p : ps) split(nodes[(size_t)nd].pn, nodes[(size_t)nd].pw, p, mine, mine, front, back);
            for (Poly& p : mine) nodes[(size_t)nd].polys.push_back(std::move(p));
            if (!front.empty()) {
                if (nodes[(size_t)nd].front < 0) nodes[(size_t)nd].front = (int)nodes.size(), nodes.emplace_back();
                work.emplace_back(nodes[(size_t)nd].front, std::move(front));
            }
            if (!back.empty()) {
                if (nodes[(size_t)nd].back < 0) nodes[(size_t)nd].back = (int)nodes.size(), nodes.emplace_back();
                work.emplace_back(nodes[(size_t)nd].back, std::move(back));
            }
        }
    }
    void invert() {
        for (Node& n : nodes) {
            for (Poly& p : n.polys) p = flipped(p);
            n.pn = n.pn * -1.0, n.pw = -n.pw;
            std::swap(n.front, n.back);
        }
    }
    // the polygons with what's inside this solid taken away
    std::vector<Poly> clip(std::vector<Poly> in) const {
        std::vector<Poly> out;
        std::vector<std::pair<int, std::vector<Poly>>> work{{0, std::move(in)}};
        while (!work.empty()) {
            auto [nd, ps] = std::move(work.back());
            work.pop_back();
            const Node& n = nodes[(size_t)nd];
            if (!n.has) {
                for (Poly& p : ps) out.push_back(std::move(p));
                continue;
            }
            std::vector<Poly> front, back;
            for (const Poly& p : ps) split(n.pn, n.pw, p, front, back, front, back);
            if (n.front >= 0) work.emplace_back(n.front, std::move(front));
            else for (Poly& p : front) out.push_back(std::move(p));
            if (n.back >= 0) work.emplace_back(n.back, std::move(back));  // (no back: inside, gone)
        }
        return out;
    }
};

std::vector<Poly> to_polys(const std::vector<CsgPoly>& in, bool keep_src) {
    std::vector<Poly> out;
    for (size_t i = 0; i < in.size(); i++) {
        Poly p;
        for (const CsgCorner& c : in[i].corners) {
            Corner k;
            k.pos = d3(c.pos), k.normal = d3(c.normal), k.ref = c.ref;
            std::copy(c.extra, c.extra + 4, k.extra);
            p.c.push_back(k);
        }
        if (p.c.size() < 3) continue;
        const D3 n = newell(p.c);
        const double ln = std::sqrt(dotd(n, n));
        if (ln <= 0) continue;
        p.n = n * (1.0 / ln), p.w = dotd(p.n, p.c[0].pos), p.tag = in[i].tag, p.src = keep_src ? (int)i : -1;
        out.push_back(std::move(p));
    }
    return out;
}
CsgPoly from_poly(const Poly& p) {
    CsgPoly q;
    q.tag = p.tag;
    for (const Corner& k : p.c) {
        CsgCorner c;
        c.pos = v3(k.pos), c.normal = v3(k.normal), c.ref = k.ref;
        std::copy(k.extra, k.extra + 4, c.extra);
        q.corners.push_back(c);
    }
    return q;
}

}  // namespace

std::vector<CsgPoly> csg_subtract(const std::vector<CsgPoly>& a_in, const std::vector<CsgPoly>& b_in) {
    const std::vector<Poly> a = to_polys(a_in, true), b = to_polys(b_in, false);
    if (b.empty()) return a_in;
    D3 lo{1e30, 1e30, 1e30}, hi{-1e30, -1e30, -1e30};
    for (const Poly& p : b)
        for (const Corner& k : p.c)
            lo = {std::min(lo.x, k.pos.x), std::min(lo.y, k.pos.y), std::min(lo.z, k.pos.z)},
            hi = {std::max(hi.x, k.pos.x), std::max(hi.y, k.pos.y), std::max(hi.z, k.pos.z)};
    const double pad = 1e-4;
    std::vector<Poly> near;
    std::map<int, double> full;  // (each near polygon's own area)
    std::vector<CsgPoly> out;
    for (const Poly& p : a) {
        D3 plo{1e30, 1e30, 1e30}, phi{-1e30, -1e30, -1e30};
        for (const Corner& k : p.c)
            plo = {std::min(plo.x, k.pos.x), std::min(plo.y, k.pos.y), std::min(plo.z, k.pos.z)},
            phi = {std::max(phi.x, k.pos.x), std::max(phi.y, k.pos.y), std::max(phi.z, k.pos.z)};
        const bool meets = phi.x >= lo.x - pad && phi.y >= lo.y - pad && phi.z >= lo.z - pad && plo.x <= hi.x + pad && plo.y <= hi.y + pad &&
                plo.z <= hi.z + pad;
        if (meets) full[p.src] = area(p), near.push_back(p);
        else out.push_back(a_in[(size_t)p.src]);  // (can't be inside what the box bounds: as it was)
    }
    if (near.empty()) return a_in;
    // A's, the pieces outside B; where all of a polygon's pieces are there, the polygon
    const std::vector<Poly> outside = Tree(b).clip(near);
    std::map<int, std::pair<double, std::vector<const Poly*>>> by;
    for (const Poly& p : outside) {
        auto& e = by[p.src];
        e.first += area(p), e.second.push_back(&p);
    }
    for (auto& [src, e] : by) {
        const double f = full[src];
        if (std::fabs(e.first - f) <= 1e-12 + 1e-6 * f) out.push_back(a_in[(size_t)src]);
        else for (const Poly* p : e.second) out.push_back(from_poly(*p));
    }
    // B's, the pieces inside A, turned round: the cut's walls
    Tree ta(a);
    ta.invert();
    for (const Poly& p : ta.clip(b)) out.push_back(from_poly(flipped(p)));
    return out;
}

std::vector<std::vector<CsgPoly>> csg_pieces(const std::vector<CsgPoly>& polys) {
    std::vector<int> up(polys.size());
    for (size_t i = 0; i < up.size(); i++) up[i] = (int)i;
    auto root = [&](int i) {
        while (up[(size_t)i] != i) i = up[(size_t)i] = up[(size_t)up[(size_t)i]];
        return i;
    };
    std::map<std::tuple<long long, long long, long long>, int> at;
    for (size_t i = 0; i < polys.size(); i++)
        for (const CsgCorner& c : polys[i].corners) {
            const auto key = std::make_tuple(std::llround(c.pos.x * 1e5), std::llround(c.pos.y * 1e5), std::llround(c.pos.z * 1e5));
            auto it = at.find(key);
            if (it == at.end()) at[key] = (int)i;
            else up[(size_t)root((int)i)] = root(it->second);
        }
    std::map<int, size_t> which;
    std::vector<std::vector<CsgPoly>> out;
    for (size_t i = 0; i < polys.size(); i++) {
        const int r = root((int)i);
        auto it = which.find(r);
        if (it == which.end()) it = which.emplace(r, out.size()).first, out.emplace_back();
        out[it->second].push_back(polys[i]);
    }
    return out;
}

}  // namespace rz
