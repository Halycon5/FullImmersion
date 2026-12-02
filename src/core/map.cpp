#include "core/map.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <map>
#include <tuple>

namespace fi {

namespace {

template <class T>
bool take(const std::string& b, size_t& at, T& v) {
  if (at + sizeof(T) > b.size()) return false;
  std::memcpy(&v, b.data() + at, sizeof(T));
  at += sizeof(T);
  return true;
}

bool has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }
bool starts(const std::string& s, const char* part) { return s.rfind(part, 0) == 0; }

Vec3 cross3(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

void tint(MaterialLook& l, float r, float g, float b) { l.tint[0] = r, l.tint[1] = g, l.tint[2] = b; }

// Where a line from `o` along `d` (t in 0..1) meets a triangle, or a negative number.
float hit(Vec3 o, Vec3 d, Vec3 a, Vec3 b, Vec3 c) {
  Vec3 e1 = b - a, e2 = c - a, p = cross3(d, e2);
  float det = dot(e1, p);
  if (std::fabs(det) < 1e-9f) return -1;
  float inv = 1 / det;
  Vec3 s = o - a;
  float u = dot(s, p) * inv;
  if (u < 0 || u > 1) return -1;
  Vec3 q = cross3(s, e1);
  float v = dot(d, q) * inv;
  if (v < 0 || u + v > 1) return -1;
  return dot(e2, q) * inv;
}

}  // namespace

bool read_fisc(const std::string& b, Scene& s, std::string& err) {
  size_t at = 0;
  if (b.size() < 20 || b.compare(0, 4, "FISC") != 0) {
    err = "not a .fisc";
    return false;
  }
  at = 4;
  uint32_t version = 0, nv = 0, ni = 0, nb = 0;
  take(b, at, version), take(b, at, nv), take(b, at, ni), take(b, at, nb);
  if (version != 1) {
    err = "unknown .fisc version";
    return false;
  }
  if (uint64_t(nv) * sizeof(SceneVertex) + uint64_t(ni) * 4 > b.size()) {
    err = "a .fisc cut short";
    return false;
  }
  s = Scene{};
  s.vertices.resize(nv);
  std::memcpy(s.vertices.data(), b.data() + at, size_t(nv) * sizeof(SceneVertex));
  at += size_t(nv) * sizeof(SceneVertex);
  s.indices.resize(ni);
  std::memcpy(s.indices.data(), b.data() + at, size_t(ni) * 4);
  at += size_t(ni) * 4;
  for (uint32_t i : s.indices)
    if (i >= nv) {
      err = "a .fisc index out of range";
      return false;
    }
  for (uint32_t k = 0; k < nb; ++k) {
    SceneBatch batch;
    uint16_t len = 0;
    if (!take(b, at, batch.first) || !take(b, at, batch.count) || !take(b, at, len) || at + len > b.size()) {
      err = "a .fisc batch cut short";
      return false;
    }
    batch.texture.assign(b.data() + at, len);
    batch.material = batch.texture;
    at += len;
    if (uint64_t(batch.first) + batch.count > ni) {
      err = "a .fisc batch out of range";
      return false;
    }
    s.batches.push_back(batch);
  }
  return true;
}

MaterialLook look_of(const std::string& m, const std::set<std::string>& have) {
  MaterialLook l;
  // Never drawn: the tools' textures, fog volumes, screen overlays.
  if (starts(m, "tools") || has(m, "nodraw") || has(m, "skybox") || has(m, "clip") || has(m, "trigger") ||
      m == "fog" || m == "none" || starts(m, "dev_envcubemap") || has(m, "vignette") || has(m, "overlay") ||
      m == "unbreakable" || m == "loading") {
    l.skip = true;
    return l;
  }
  bool own = have.count(m) > 0;
  bool shines = has(m, "sign") || has(m, "monitor") || has(m, "console") || has(m, "display") ||
                has(m, "screen") || has(m, "animated") || has(m, "logo") || has(m, "c3a2b_reac") ||
                m == "theater" || m == "union" || m == "deus" || m == "pacific" || m == "bluehotel" ||
                starts(m, "dystopia") || m == "bluec8cca" || m == "animatedfactoryinfo" || m == "city8sky";
  if (has(m, "glass") || has(m, "window")) {  // see-through, with a faint sheen: added on
    l.texture = "white";
    l.shade = Shade::Add;
    tint(l, 0.018f, 0.024f, 0.03f);
    return l;
  }
  if (own) {
    l.texture = "map/" + m + ".png";
    if (shines) l.shade = Shade::Glow, l.strength = 0.9f;
    return l;
  }
  if (shines) {
    l.texture = "white";
    l.shade = Shade::Glow;
    tint(l, 0.25f, 0.45f, 0.55f);
    l.strength = 0.6f;
    return l;
  }
  // A stand-in of its kind, tinted. Plaster and wallpaper vary from room to room.
  size_t h = std::hash<std::string>{}(m);
  if (has(m, "water") || has(m, "slime")) {
    l.texture = "concretewall08.png";
    tint(l, 0.08f, 0.14f, 0.15f);
  } else if (has(m, "citadel") || has(m, "combine") || has(m, "comshield")) {
    l.texture = "metalwall054a.png";  // the Combine's dark blue-grey plates (not the door's logo, tiled)
    tint(l, 0.34f, 0.4f, 0.5f);
  } else if (has(m, "carpet") || has(m, "redrunner")) {
    l.texture = "labfloor02.png";
    tint(l, 0.5f, 0.28f, 0.25f);
  } else if (has(m, "wood") || has(m, "shelf") || has(m, "mailbox") || has(m, "shingle") || has(m, "decwd")) {
    l.texture = "plasterwall005c.png";
    tint(l, 0.55f, 0.36f, 0.2f);
  } else if (has(m, "floor") || has(m, "tile") || has(m, "stair") || has(m, "flr")) {
    l.texture = "labfloor02.png";
    tint(l, 0.72f, 0.7f, 0.64f);
  } else if (has(m, "metal") || has(m, "truss") || has(m, "hull") || has(m, "pipe") || has(m, "vent") ||
             has(m, "grate") || has(m, "rail") || has(m, "train") || has(m, "nuk") || has(m, "door") ||
             has(m, "crate") || has(m, "track") || has(m, "roof") || has(m, "arch") || has(m, "panel") ||
             has(m, "hazard") || has(m, "breaker") || has(m, "lighthouse") || has(m, "prod") || has(m, "forest_metal")) {
    l.texture = "metalwall054a.png";
    tint(l, 0.6f, 0.63f, 0.68f);
  } else if (has(m, "brick") || has(m, "building_template") || has(m, "storefront") || has(m, "tides")) {
    l.texture = "concretewall08.png";
    const float brick[3][3] = {{0.62f, 0.38f, 0.28f}, {0.52f, 0.42f, 0.34f}, {0.66f, 0.5f, 0.38f}};
    tint(l, brick[h % 3][0], brick[h % 3][1], brick[h % 3][2]);
  } else if (has(m, "plaster") || has(m, "wallpaper") || has(m, "c15_") || has(m, "offwll") || has(m, "drtrim") ||
             has(m, "ceiling") || has(m, "wall")) {
    bool concrete = has(m, "concrete") || has(m, "bunker") || has(m, "stone") || has(m, "milwall");
    l.texture = concrete ? "concretewall08.png" : "plasterwall005a.png";
    const float paint[5][3] = {{0.78f, 0.74f, 0.64f}, {0.56f, 0.64f, 0.56f}, {0.64f, 0.58f, 0.5f},
                               {0.52f, 0.58f, 0.66f}, {0.7f, 0.66f, 0.6f}};
    if (concrete) tint(l, 0.72f, 0.72f, 0.7f);
    else tint(l, paint[h % 5][0], paint[h % 5][1], paint[h % 5][2]);
  } else if (has(m, "dirt") || has(m, "grass") || has(m, "gravel") || has(m, "mud") || has(m, "debris") ||
             has(m, "rubble") || has(m, "ash") || has(m, "trash") || has(m, "ground") || has(m, "blend") ||
             has(m, "forest") || has(m, "canal") || has(m, "rock") || has(m, "cliff") || has(m, "road")) {
    l.texture = "concretewall08.png";
    tint(l, 0.4f, 0.36f, 0.28f);
  } else {
    l.texture = "concretewall08.png";
    tint(l, 0.62f, 0.62f, 0.6f);
  }
  return l;
}

void dress_map(Scene& s, const std::set<std::string>& have) {
  std::vector<SceneBatch> kept;
  for (auto& b : s.batches) {
    MaterialLook l = look_of(b.texture, have);
    if (l.skip) continue;
    b.texture = l.texture;
    b.shade = l.shade;
    std::memcpy(b.tint, l.tint, sizeof b.tint);
    b.strength = l.strength;
    kept.push_back(b);
  }
  s.batches = std::move(kept);  // the skipped triangles stay in the buffers, never drawn
}

void light_from_signs(Scene& s, const std::function<std::array<float, 3>(const std::string&)>& colour_of,
                      float cell) {
  struct Patch {
    Vec3 at{}, out{};
    float area = 0, rgb[3] = {0, 0, 0};
  };
  std::map<std::tuple<int, int, int>, Patch> patches;
  for (auto& b : s.batches) {
    if (b.shade != Shade::Glow) continue;
    auto c = colour_of(b.texture);
    float k[3] = {c[0] * b.tint[0], c[1] * b.tint[1], c[2] * b.tint[2]};
    for (uint32_t i = b.first; i + 2 < b.first + b.count; i += 3) {
      auto P = [&](uint32_t j) {
        const SceneVertex& v = s.vertices[s.indices[j]];
        return Vec3{v.px, v.py, v.pz};
      };
      Vec3 a = P(i), e = P(i + 1), f = P(i + 2);
      Vec3 n = cross3(e - a, f - a);
      float area = length(n) * 0.5f;
      if (area < 1e-4f) continue;
      Vec3 m = (a + e + f) * (1.0f / 3);
      auto key = std::make_tuple(int(std::floor(m.x / cell)), int(std::floor(m.y / cell)), int(std::floor(m.z / cell)));
      Patch& p = patches[key];
      p.at = p.at + m * area;
      const SceneVertex& v = s.vertices[s.indices[i]];
      p.out = p.out + Vec3{v.nx, v.ny, v.nz} * area;
      p.area += area;
      for (int q = 0; q < 3; ++q) p.rgb[q] += k[q] * area;
    }
  }
  for (auto& [key, p] : patches) {
    if (p.area < 0.05f) continue;  // a speck
    SceneLight l;
    Vec3 out = length(p.out) > 1e-4f ? normalize(p.out) : Vec3{0, 0, 0};
    l.pos = p.at * (1.0f / p.area) + out * 0.5f;
    // Brighter the more sign there is; a big screen reaches further than a small one.
    float size = std::min(1.0f, std::sqrt(p.area) / 2.0f);
    for (int q = 0; q < 3; ++q) l.rgb[q] = p.rgb[q] / p.area * (1.2f + 1.8f * size);
    l.radius = 4.0f + 6.0f * size;
    s.lights.push_back(l);
  }
}

void place_map(Scene& s, Vec3 spawn, float yaw, float floor_y) {
  // Turn by -yaw round the spawn (facing `yaw` becomes facing ahead, -z), then put it under the eyes.
  float c = std::cos(yaw), sn = std::sin(yaw);
  auto turn = [&](float x, float z, float& ox, float& oz) {
    ox = x * c + z * sn;
    oz = -x * sn + z * c;
  };
  for (auto& v : s.vertices) {
    float x = v.px - spawn.x, z = v.pz - spawn.z;
    turn(x, z, v.px, v.pz);
    v.py = v.py - spawn.y + floor_y;
    float nx = v.nx, nz = v.nz;
    turn(nx, nz, v.nx, v.nz);
  }
  s.floor_y = floor_y;
  s.walk_min_x = s.walk_min_z = -1e6f, s.walk_max_x = s.walk_max_z = 1e6f;  // the collider says where you can go
  s.ambient[0] = 0.07f, s.ambient[1] = 0.075f, s.ambient[2] = 0.1f;
  s.ground[0] = 0.04f, s.ground[1] = 0.032f, s.ground[2] = 0.026f;
  s.sun_dir = normalize(Vec3{0.35f, 0.8f, 0.25f});
  s.sun[0] = 0.16f, s.sun[1] = 0.18f, s.sun[2] = 0.24f;  // a cold moon through the smog
  s.fog[0] = 0.16f, s.fog[1] = 0.085f, s.fog[2] = 0.05f;
  s.fog_density = 0.012f;
  s.lights.clear();
  s.light({0, floor_y + 2.6f, 0}, 1.0f, 0.82f, 0.62f, 7.0f);  // a warm lamp over your desk
}

void Collider::build(const Scene& s) {
  tris_.clear();
  float lo_x = 1e9f, lo_z = 1e9f, hi_x = -1e9f, hi_z = -1e9f;
  for (auto& b : s.batches) {
    if (b.shade == Shade::Add) continue;  // glass you can see through still stops you; signs added on don't
    for (uint32_t i = b.first; i + 2 < b.first + b.count; i += 3) {
      auto P = [&](uint32_t k) {
        const SceneVertex& v = s.vertices[s.indices[k]];
        return Vec3{v.px, v.py, v.pz};
      };
      Tri t{P(i), P(i + 1), P(i + 2), {}, step_kind(b.material.empty() ? b.texture : b.material)};
      t.n = normalize(cross3(t.b - t.a, t.c - t.a));
      tris_.push_back(t);
      for (Vec3 p : {t.a, t.b, t.c}) lo_x = std::min(lo_x, p.x), hi_x = std::max(hi_x, p.x), lo_z = std::min(lo_z, p.z), hi_z = std::max(hi_z, p.z);
    }
  }
  for (auto& b : s.batches) {  // glass, too: you can't walk through windows
    if (b.shade != Shade::Add || b.texture != "white") continue;
    for (uint32_t i = b.first; i + 2 < b.first + b.count; i += 3) {
      auto P = [&](uint32_t k) {
        const SceneVertex& v = s.vertices[s.indices[k]];
        return Vec3{v.px, v.py, v.pz};
      };
      Tri t{P(i), P(i + 1), P(i + 2), {}, StepKind::Glass};
      t.n = normalize(cross3(t.b - t.a, t.c - t.a));
      tris_.push_back(t);
    }
  }
  grid_.clear();
  if (tris_.empty()) return;
  x0_ = lo_x, z0_ = lo_z;
  nx_ = std::max(1, int((hi_x - lo_x) / cell_) + 1), nz_ = std::max(1, int((hi_z - lo_z) / cell_) + 1);
  grid_.assign(size_t(nx_) * nz_, {});
  for (uint32_t k = 0; k < tris_.size(); ++k) {
    const Tri& t = tris_[k];
    float ax = std::min({t.a.x, t.b.x, t.c.x}), bx = std::max({t.a.x, t.b.x, t.c.x});
    float az = std::min({t.a.z, t.b.z, t.c.z}), bz = std::max({t.a.z, t.b.z, t.c.z});
    int i0 = std::clamp(int((ax - x0_) / cell_), 0, nx_ - 1), i1 = std::clamp(int((bx - x0_) / cell_), 0, nx_ - 1);
    int j0 = std::clamp(int((az - z0_) / cell_), 0, nz_ - 1), j1 = std::clamp(int((bz - z0_) / cell_), 0, nz_ - 1);
    for (int j = j0; j <= j1; ++j)
      for (int i = i0; i <= i1; ++i) grid_[size_t(j) * nx_ + i].push_back(k);
  }
}

void Collider::cells(float xa, float za, float xb, float zb, std::vector<uint32_t>& out) const {
  out.clear();
  if (grid_.empty()) return;
  int i0 = std::clamp(int((std::min(xa, xb) - x0_) / cell_), 0, nx_ - 1);
  int i1 = std::clamp(int((std::max(xa, xb) - x0_) / cell_), 0, nx_ - 1);
  int j0 = std::clamp(int((std::min(za, zb) - z0_) / cell_), 0, nz_ - 1);
  int j1 = std::clamp(int((std::max(za, zb) - z0_) / cell_), 0, nz_ - 1);
  for (int j = j0; j <= j1; ++j)
    for (int i = i0; i <= i1; ++i) {
      auto& c = grid_[size_t(j) * nx_ + i];
      out.insert(out.end(), c.begin(), c.end());
    }
  std::sort(out.begin(), out.end());
  out.erase(std::unique(out.begin(), out.end()), out.end());
}

StepKind step_kind(const std::string& material) {
  auto has = [&](const char* k) { return material.find(k) != std::string::npos; };
  if (has("glass")) return StepKind::Glass;
  if (has("metal") || has("citadel") || has("grate") || has("train") || has("combine") || has("hull") ||
      has("vent") || has("pipe") || has("rail"))
    return StepKind::Metal;
  if (has("wood") || has("plank") || has("shelf")) return StepKind::Wood;
  if (has("carpet") || has("rug") || has("runner")) return StepKind::Soft;
  if (has("grass") || has("dirt") || has("mud") || has("gravel") || has("debris") || has("rubble") || has("ash") ||
      has("blend") || has("forest") || has("sand"))
    return StepKind::Dirt;
  if (has("rock") || has("stone") || has("cliff") || has("brick")) return StepKind::Stone;
  return StepKind::Concrete;
}

StepKind Collider::floor_kind(float x, float z, float top, float depth) const {
  std::vector<uint32_t> near;
  cells(x, z, x, z, near);
  float best = -1e9f;
  StepKind kind = StepKind::Concrete;
  Vec3 o{x, top, z}, d{0, -depth, 0};
  for (uint32_t k : near) {
    const Tri& t = tris_[k];
    if (std::fabs(t.n.y) < 0.5f) continue;
    float u = hit(o, d, t.a, t.b, t.c);
    if (u < 0 || u > 1) continue;
    float h = top - u * depth;
    if (h > best) best = h, kind = t.kind;
  }
  return kind;
}

bool Collider::ground(float x, float z, float top, float depth, float& y) const {
  std::vector<uint32_t> near;
  cells(x, z, x, z, near);
  bool found = false;
  Vec3 o{x, top, z}, d{0, -depth, 0};
  for (uint32_t k : near) {
    const Tri& t = tris_[k];
    if (std::fabs(t.n.y) < 0.5f) continue;  // a wall, not a floor
    float u = hit(o, d, t.a, t.b, t.c);
    if (u < 0 || u > 1) continue;
    float h = top - u * depth;
    if (!found || h > y) y = h, found = true;
  }
  return found;
}

bool Collider::blocked(Vec3 a, Vec3 b, float radius) const {
  Vec3 d = b - a;
  float len = length(Vec3{d.x, 0, d.z});
  if (len < 1e-5f) return false;
  Vec3 dir = d * (1 / len);
  Vec3 reach = d + dir * radius;  // stop short of the wall
  std::vector<uint32_t> near;
  cells(a.x - radius, a.z - radius, b.x + radius, b.z + radius, near);
  for (uint32_t k : near) {
    const Tri& t = tris_[k];
    if (std::fabs(t.n.y) > 0.7f) continue;  // floors and ceilings don't stop you walking
    float u = hit(a, reach, t.a, t.b, t.c);
    if (u >= 0 && u <= 1) return true;
  }
  return false;
}

bool Collider::wall_on(Vec3 a, Vec3 b, float& along, Vec3& facing, bool any_way) const {
  std::vector<uint32_t> near;
  cells(a.x, a.z, b.x, b.z, near);
  bool any = false;
  Vec3 d = b - a;
  for (uint32_t k : near) {
    const Tri& t = tris_[k];
    if (!any_way && std::fabs(t.n.y) > 0.5f) continue;
    float u = hit(a, d, t.a, t.b, t.c);
    if (u < 0 || u > 1 || (any && u >= along)) continue;
    any = true;
    along = u;
    facing = dot(t.n, d) > 0 ? t.n * -1.0f : t.n;
  }
  return any;
}

Vec3 Collider::walk(Vec3 feet, float dx, float dz, float step, float drop, float radius) const {
  if (empty()) return {feet.x + dx, feet.y, feet.z + dz};
  auto try_to = [&](float mx, float mz, Vec3& out) {
    Vec3 to{feet.x + mx, feet.y, feet.z + mz};
    // A wall at the knee or the chest stops you (a step under the knee doesn't).
    for (float h : {step + 0.1f, 1.2f})
      if (blocked(Vec3{feet.x, feet.y + h, feet.z}, Vec3{to.x, feet.y + h, to.z}, radius)) return false;
    float g;
    if (!ground(to.x, to.z, feet.y + step, step + drop, g)) return false;  // no floor there: an edge
    out = {to.x, g, to.z};
    return true;
  };
  Vec3 out;
  if (try_to(dx, dz, out)) return out;
  if (std::fabs(dx) > 1e-5f && try_to(dx, 0, out)) return out;  // slide along the wall
  if (std::fabs(dz) > 1e-5f && try_to(0, dz, out)) return out;
  return feet;
}

Vec3 Collider::move(Vec3 feet, float dx, float dz, Fall& f, float step, float drop, float radius) const {
  if (empty()) return {feet.x + dx, feet.y, feet.z + dz};
  auto wall = [&](Vec3 to, float h) {
    return blocked(Vec3{feet.x, feet.y + h, feet.z}, Vec3{to.x, feet.y + h, to.z}, radius);
  };
  float g;
  auto try_to = [&](float mx, float mz, Vec3& out, Fall& now) {
    Vec3 to{feet.x + mx, feet.y, feet.z + mz};
    if (wall(to, step + 0.1f) || wall(to, 1.2f)) return false;
    if (now.on_ground) {
      if (ground(to.x, to.z, feet.y + step, step + drop, g)) return out = {to.x, g, to.z}, true;
      if (!ground(to.x, to.z, feet.y, 200, g)) return false;  // nothing below at all: the world's edge
      out = to, now.on_ground = false, now.vy = 0;  // off the edge
      return true;
    }
    if (!ground(to.x, to.z, feet.y + step, 200, g)) return false;
    if (!wall(to, 0.15f)) return out = to, true;
    // Shins against a ledge: onto it if it's at your knees and you're not still going up fast.
    if (now.vy < 1.0f && g >= feet.y - 0.01f && g <= feet.y + step) {
      out = {to.x, g, to.z}, now.on_ground = true, now.vy = 0;
      return true;
    }
    return false;
  };
  Vec3 out;
  const float tries[3][2] = {{dx, dz}, {dx, 0}, {0, dz}};
  for (auto& m : tries) {  // else slide along the wall
    if (std::fabs(m[0]) + std::fabs(m[1]) < 1e-5f) continue;
    Fall now = f;
    if (try_to(m[0], m[1], out, now)) return f = now, out;
  }
  return feet;
}

bool Collider::fall(Vec3& feet, Fall& f, float dt, float head) const {
  float g;
  if (f.on_ground) {
    if (empty() || ground(feet.x, feet.z, feet.y + 0.05f, 0.65f, g)) return false;
    f.on_ground = false, f.vy = 0;  // the floor went from under you
  }
  float dy = f.vy * dt - 0.5f * Fall::kGravity * dt * dt;
  f.vy = std::max(f.vy - Fall::kGravity * dt, -50.0f);
  if (empty()) {
    feet.y += dy;
    return false;
  }
  if (dy > 0) {  // a ceiling stops a jump
    float along;
    Vec3 facing;
    Vec3 top{feet.x, feet.y + head, feet.z};
    if (wall_on(top, top + Vec3{0, dy, 0}, along, facing, true) && facing.y < 0)
      dy = std::max(0.0f, dy * along - 0.01f), f.vy = 0;
    feet.y += dy;
    return false;
  }
  if (ground(feet.x, feet.z, feet.y + 0.05f, 0.05f - dy, g)) {
    feet.y = g, f.vy = 0, f.on_ground = true;
    return true;
  }
  feet.y += dy;
  return false;
}

}  // namespace fi
