// RP_City8 itself: the world's geometry, converted from its FBX parts by tools/fbx_to_fisc.py into a .fisc
// (kept out of git with its textures, in assets/city8/map). Here: reading it, choosing how each of its
// materials looks from the textures we have, and standing and walking in it (a floor under you, walls that stop
// you). No platform, no GPU.
#pragma once
#include "core/scene.h"
#include <array>
#include <functional>
#include <set>
#include <string>
#include <vector>

namespace fi {

// A .fisc: "FISC", u32 version (1), u32 vertices, u32 indices, u32 batches; the vertices (SceneVertex); the
// indices (u32); each batch: u32 first, u32 count, u16 name length, the name (the material's texture, lower
// case, no extension). Batches come in as Lit, untextured: give them looks with dress_map().
bool read_fisc(const std::string& bytes, Scene& out, std::string& err);

struct MaterialLook {
  bool skip = false;      // not drawn (tool textures, fog volumes)
  std::string texture;    // a file under the scene's asset folder
  Shade shade = Shade::Lit;
  float tint[3] = {1, 1, 1};
  float strength = 1;
};
// How a material looks: its own texture if we have it (`have`: the names in assets/city8/map, lower case,
// no extension), or a stand-in of its kind (metal, brick, concrete, wood, glass...) tinted to suit.
MaterialLook look_of(const std::string& material, const std::set<std::string>& have);
void dress_map(Scene& s, const std::set<std::string>& have);  // looks for every batch; skipped ones dropped

// The map comes with no lights: its signs and screens light what's round them. One light for each patch of
// glowing triangles (`cell` metres square), in the colour `colour_of` gives for the batch's texture (its
// average), half a metre out from the sign. After place_map. Added to the scene's lights.
void light_from_signs(Scene& s, const std::function<std::array<float, 3>(const std::string&)>& colour_of,
                      float cell = 4.0f);

// What a floor sounds like underfoot.
enum class StepKind { Concrete, Metal, Wood, Glass, Soft, Dirt, Stone };
StepKind step_kind(const std::string& material);  // from a material's name ("woodfloor001a": Wood)

// The floor and walls, for walking. Built once from the scene's triangles.
class Collider {
 public:
  void build(const Scene& s);
  bool empty() const { return tris_.empty(); }
  size_t triangle_count() const { return tris_.size(); }
  void triangle(size_t i, Vec3& a, Vec3& b, Vec3& c) const { a = tris_[i].a, b = tris_[i].b, c = tris_[i].c; }
  // The highest floor at (x, z) no higher than `top`. False if there's none within `depth` below it.
  bool ground(float x, float z, float top, float depth, float& y) const;
  StepKind floor_kind(float x, float z, float top, float depth) const;  // what that floor is made of
  // True if a wall is between `a` and `b` (a line at one height), with `radius` to spare.
  bool blocked(Vec3 a, Vec3 b, float radius) const;
  // The first surface on the line from `a` to `b`: how far along (0..1), and which way it faces (towards `a`).
  // Only walls (upright, give or take 30 degrees) unless `any`: floors, tables and ceilings too. False if none.
  bool wall_on(Vec3 a, Vec3 b, float& along, Vec3& facing, bool any = false) const;
  // Walk from `feet` by (dx, dz): sliding along walls, up steps of `step` at most, never off an edge higher
  // than `drop`. Returns where your feet end up.
  Vec3 walk(Vec3 feet, float dx, float dz, float step = 0.45f, float drop = 1.5f, float radius = 0.25f) const;

  // A body that can leave the floor: you, jumping and falling (RZ Engine's feel: its gravity and jump, in metres).
  struct Fall {
    float vy = 0;  // m/s, + up
    bool on_ground = true;
    static constexpr float kGravity = 15.24f;   // RZ's 800 units/s^2
    static constexpr float kJump = 5.75f;       // RZ's jump speed: about 1.1 m high
  };
  // A step of a body that can fall: on the floor, as walk() (up steps of `step`, down drops of `drop`), but past a
  // higher edge you step off it and fall (unless there's no floor under it at all: the world's edge). In the air,
  // walls stop you from the shins up (a ledge under your feet doesn't), and a ledge at your knees as you come down
  // you climb onto.
  Vec3 move(Vec3 feet, float dx, float dz, Fall& f, float step = 0.45f, float drop = 0.6f, float radius = 0.25f) const;
  // Its fall over `dt` seconds: gravity, a ceiling over your `head` (metres above the feet) stopping a jump, and
  // landing on the floor. True when it lands.
  bool fall(Vec3& feet, Fall& f, float dt, float head = 1.8f) const;

 private:
  struct Tri {
    Vec3 a, b, c, n;
    StepKind kind = StepKind::Concrete;
  };
  std::vector<Tri> tris_;
  float x0_ = 0, z0_ = 0, cell_ = 2;
  int nx_ = 0, nz_ = 0;
  std::vector<std::vector<uint32_t>> grid_;
  void cells(float xa, float za, float xb, float zb, std::vector<uint32_t>& out) const;
};

// The City 8 map placed round your desk: `spawn` (the map's own coordinates, on a floor) goes to under your
// eyes, the floor `floor_y` below them; facing `spawn_yaw` (radians) becomes facing ahead. Lights, haze and
// the night sky's light are set for it.
void place_map(Scene& s, Vec3 spawn, float spawn_yaw, float floor_y);

}  // namespace fi
