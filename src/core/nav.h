// Where people can walk, and the way from here to there: a grid of floor cells round the desk, each linked to the
// neighbours you can step to (no wall between, no ledge too high or too deep), found by walking out from the desk.
// The city's NPCs (src/core/crowd.h) follow its routes, so they never cut through a wall or step off a roof.
// No platform, no GPU: built from the map's floors and walls (src/core/map.h's Collider), or from a plain
// rectangle when there's no map.
#pragma once
#include "core/vec.h"
#include <cstdint>
#include <functional>
#include <vector>

namespace fi {

class NavGrid {
 public:
  // The floor under (x, z): the highest no higher than `top`, within `depth` below it; false if none.
  using GroundFn = std::function<bool(float x, float z, float top, float depth, float& y)>;
  // A wall between two points at one height, with `radius` to spare.
  using BlockedFn = std::function<bool(Vec3 a, Vec3 b, float radius)>;

  // Every cell reachable on foot from `start` (feet on a floor), within `half` metres of it (x and z), `cell`
  // metres square; steps up or down of `step` at most; `radius` clear of walls.
  void build(Vec3 start, float half, float cell, const GroundFn& ground, const BlockedFn& blocked,
             float step = 0.45f, float radius = 0.3f);
  // A plain floor: the rectangle, all of it walkable, at height y.
  void build_flat(float min_x, float max_x, float min_z, float max_z, float y, float cell);
  bool empty() const { return reachable_ == 0; }
  size_t reachable() const { return reachable_; }

  // The walkable cell nearest `p` (by flat distance, its floor within 2.5 m of p's height if `level`), within
  // `max` metres; its middle, on its floor.
  bool nearest(Vec3 p, Vec3& out, float max = 4.0f, bool level = true) const;
  // The floor's height under p (its cell's), or `fallback` off the grid.
  float height(float x, float z, float fallback) const;
  bool walkable(Vec3 p) const;  // on a reachable cell, its floor within a metre of p
  // A walk from `from` to `to`: corners only (the first is the first place to head for, the last is `to` or the
  // walkable spot nearest it). Empty if there's no way (or either end is off the grid).
  std::vector<Vec3> path(Vec3 from, Vec3 to) const;
  // Walking straight from a to b keeps to linked cells all the way.
  bool line_clear(Vec3 a, Vec3 b) const;
  // Where a ray first meets a walkable floor (within `max` metres along it).
  bool ray_hit(const Ray& r, Vec3& out, float max = 40.0f) const;
  // A reachable spot about `dist` metres (flat) from `from`, the same every time for the same grid.
  bool spot_away(Vec3 from, float dist, Vec3& out) const;

 private:
  int index(int ix, int iz) const { return iz * nx_ + ix; }
  bool cell_of(float x, float z, int& ix, int& iz) const;
  Vec3 centre(int i) const;
  bool linked(int i, int dir) const { return (links_[size_t(i)] >> dir) & 1; }  // dir 0..7: see kDx/kDz
  int nx_ = 0, nz_ = 0;
  float x0_ = 0, z0_ = 0, cell_ = 0.5f;
  std::vector<float> y_;         // each cell's floor; NaN where nobody can walk
  std::vector<uint8_t> links_;   // a bit for each neighbour you can step to
  size_t reachable_ = 0;
};

}  // namespace fi
