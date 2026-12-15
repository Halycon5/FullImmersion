// Scenes made from code: triangles gathered by look (texture, shade, colour, strength) and made into one batch per
// look at the end, so a scene of many small things (the mind space's stars, the library's books) draws in a few
// calls. No platform, no GPU.
#pragma once
#include "core/room.h"
#include "core/scene.h"
#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace fi {

struct SceneBuilder {
  Scene sc;
  // Triangles gathered by look (texture, shade, colour, strength), made into batches at the end.
  struct Group {
    std::string tex;
    Shade shade;
    float rgb[3];
    float strength;
    std::vector<uint32_t> idx;
  };
  std::vector<Group> groups;
  Group& group(const std::string& tex, Shade shade, const float rgb[3], float strength) {
    for (auto& g : groups)
      if (g.tex == tex && g.shade == shade && g.strength == strength && g.rgb[0] == rgb[0] && g.rgb[1] == rgb[1] &&
          g.rgb[2] == rgb[2])
        return g;
    groups.push_back({tex, shade, {rgb[0], rgb[1], rgb[2]}, strength, {}});
    return groups.back();
  }
  uint32_t vert(Vec3 p, Vec3 n, float u, float v) {
    sc.vertices.push_back({p.x, p.y, p.z, n.x, n.y, n.z, u, v});
    return uint32_t(sc.vertices.size() - 1);
  }
  // A square facing you, `half` each way from `c`.
  void facing(Group& g, Vec3 c, Vec3 right, Vec3 up, float half) {
    Vec3 n = cross(right, up);
    Vec3 r = right * half, u = up * half;
    uint32_t a = vert(c - r + u, n, 0, 0), b = vert(c + r + u, n, 1, 0), d = vert(c + r - u, n, 1, 1),
             e = vert(c - r - u, n, 0, 1);
    for (uint32_t i : {a, b, d, a, d, e}) g.idx.push_back(i);
  }
  // A star facing you: `points` points round, `inner` of the way in between them, `h` thick each way (towards you
  // and away), a point up.
  void star(Group& g, Vec3 c, Vec3 right, Vec3 up, float r, int points, float inner, float h) {
    Vec3 toward = cross(right, up);  // (towards the camera)
    std::vector<Vec3> ring;
    for (int k = 0; k < points * 2; ++k) {
      float a = float(k) * kPi / float(points);
      float rr = k % 2 ? r * inner : r;
      ring.push_back(c + right * (std::sin(a) * rr) + up * (std::cos(a) * rr));
    }
    Vec3 front = c + toward * h, back = c - toward * h;
    for (size_t k = 0; k < ring.size(); ++k) {
      Vec3 a = ring[k], b = ring[(k + 1) % ring.size()];
      for (Vec3 apex : {front, back}) {
        Vec3 n = normalize(cross(a - apex, b - apex));
        if (dot(n, apex - c) < 0) n = n * -1.0f;  // outwards
        uint32_t i0 = vert(apex, n, 0.5f, 0.5f), i1 = vert(a, n, 0.5f, 0.5f), i2 = vert(b, n, 0.5f, 0.5f);
        g.idx.push_back(i0), g.idx.push_back(i1), g.idx.push_back(i2);
      }
    }
  }
  // A box round `c`: `ax`, `ay` and `az` are its half-extents along its own three ways (at right angles), each
  // face lit by its own normal.
  void box(Group& g, Vec3 c, Vec3 ax, Vec3 ay, Vec3 az) {
    const Vec3 axes[3] = {ax, ay, az};
    for (int k = 0; k < 3; ++k)
      for (float s : {1.0f, -1.0f}) {
        Vec3 n = axes[k] * s, a = axes[(k + 1) % 3], b = axes[(k + 2) % 3];
        Vec3 f = c + n;
        Vec3 nn = normalize(n);
        // wound so the face looks out along n
        if (dot(cross(a, b), n) < 0) std::swap(a, b);
        uint32_t i0 = vert(f - a - b, nn, 0, 1), i1 = vert(f + a - b, nn, 1, 1), i2 = vert(f + a + b, nn, 1, 0),
                 i3 = vert(f - a + b, nn, 0, 0);
        for (uint32_t i : {i0, i2, i1, i0, i3, i2}) g.idx.push_back(i);
      }
  }
  // A flat disc of `r` round `c`, facing up, in `segs` slices.
  void disc(Group& g, Vec3 c, float r, int segs) {
    uint32_t mid = vert(c, {0, 1, 0}, 0.5f, 0.5f);
    std::vector<uint32_t> rim;
    for (int k = 0; k <= segs; ++k) {
      float a = 2 * kPi * float(k) / float(segs);
      rim.push_back(vert(c + Vec3{std::sin(a) * r, 0, -std::cos(a) * r}, {0, 1, 0}, 0.5f + 0.5f * std::sin(a), 0.5f - 0.5f * std::cos(a)));
    }
    for (int k = 0; k < segs; ++k) g.idx.push_back(mid), g.idx.push_back(rim[size_t(k)]), g.idx.push_back(rim[size_t(k + 1)]);
  }
  Scene finish() {
    for (Shade pass : {Shade::Lit, Shade::Glow, Shade::Add})
      for (auto& g : groups) {
        if (g.shade != pass || g.idx.empty()) continue;
        SceneBatch b;
        b.texture = g.tex;
        b.shade = g.shade;
        b.tint[0] = g.rgb[0], b.tint[1] = g.rgb[1], b.tint[2] = g.rgb[2];
        b.strength = g.strength;
        b.first = uint32_t(sc.indices.size());
        b.count = uint32_t(g.idx.size());
        sc.indices.insert(sc.indices.end(), g.idx.begin(), g.idx.end());
        sc.batches.push_back(b);
      }
    return std::move(sc);
  }
};


// `from`'s triangles and batches added to `into` (its lights and settings stay `into`'s).
inline void append_scene(Scene& into, const Scene& from) {
  uint32_t base = uint32_t(into.vertices.size()), first = uint32_t(into.indices.size());
  into.vertices.insert(into.vertices.end(), from.vertices.begin(), from.vertices.end());
  for (uint32_t i : from.indices) into.indices.push_back(base + i);
  for (SceneBatch b : from.batches) {
    b.first += first;
    into.batches.push_back(b);
  }
}

}  // namespace fi
