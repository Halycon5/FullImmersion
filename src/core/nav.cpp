#include "core/nav.h"
#include <algorithm>
#include <cmath>
#include <deque>
#include <limits>
#include <queue>

namespace fi {

namespace {

// The eight neighbours: four straight (0..3), then the diagonals (4..7).
constexpr int kDx[8] = {1, -1, 0, 0, 1, -1, 1, -1};
constexpr int kDz[8] = {0, 0, 1, -1, 1, 1, -1, -1};
constexpr int kBack[8] = {1, 0, 3, 2, 7, 6, 5, 4};
const float kNone = std::numeric_limits<float>::quiet_NaN();

int dir_of(int dx, int dz) {
  for (int d = 0; d < 8; ++d)
    if (kDx[d] == dx && kDz[d] == dz) return d;
  return -1;
}

}  // namespace

bool NavGrid::cell_of(float x, float z, int& ix, int& iz) const {
  if (nx_ == 0) return false;
  ix = int(std::floor((x - x0_) / cell_));
  iz = int(std::floor((z - z0_) / cell_));
  return ix >= 0 && iz >= 0 && ix < nx_ && iz < nz_;
}

Vec3 NavGrid::centre(int i) const {
  return {x0_ + (float(i % nx_) + 0.5f) * cell_, y_[size_t(i)], z0_ + (float(i / nx_) + 0.5f) * cell_};
}

void NavGrid::build(Vec3 start, float half, float cell, const GroundFn& ground, const BlockedFn& blocked, float step,
                    float radius) {
  cell_ = cell;
  nx_ = nz_ = std::max(1, int(std::ceil(2 * half / cell)));
  x0_ = start.x - half;
  z0_ = start.z - half;
  y_.assign(size_t(nx_) * nz_, kNone);
  links_.assign(y_.size(), 0);
  std::vector<uint8_t> tried(y_.size(), 0);
  reachable_ = 0;
  int sx, sz;
  float sy;
  if (!cell_of(start.x, start.z, sx, sz)) return;
  Vec3 c0 = centre(index(sx, sz));
  if (!ground(c0.x, c0.z, start.y + 0.6f, 2.0f, sy)) return;
  std::deque<int> todo{index(sx, sz)};
  y_[size_t(todo.front())] = sy;
  reachable_ = 1;
  // Out from the desk: a neighbour is walkable if there's floor there within a step, and no wall in between at
  // the knee or the chest.
  while (!todo.empty()) {
    int i = todo.front();
    todo.pop_front();
    int ix = i % nx_, iz = i / nx_;
    Vec3 a = centre(i);
    for (int d = 0; d < 4; ++d) {
      if ((tried[size_t(i)] >> d) & 1) continue;
      int jx = ix + kDx[d], jz = iz + kDz[d];
      if (jx < 0 || jz < 0 || jx >= nx_ || jz >= nz_) continue;
      int j = index(jx, jz);
      tried[size_t(i)] |= uint8_t(1 << d);
      tried[size_t(j)] |= uint8_t(1 << kBack[d]);
      float bx = x0_ + (float(jx) + 0.5f) * cell_, bz = z0_ + (float(jz) + 0.5f) * cell_, by;
      if (!ground(bx, bz, a.y + step + 0.05f, 2 * step + 0.05f, by)) continue;
      if (std::fabs(by - a.y) > step) continue;
      if (!std::isnan(y_[size_t(j)]) && std::fabs(y_[size_t(j)] - by) > 0.3f) continue;  // another level there
      bool wall = false;
      for (float h : {step + 0.1f, 1.2f})
        if (blocked(Vec3{a.x, a.y + h, a.z}, Vec3{bx, by + h, bz}, radius)) wall = true;
      if (wall) continue;
      links_[size_t(i)] |= uint8_t(1 << d);
      links_[size_t(j)] |= uint8_t(1 << kBack[d]);
      if (std::isnan(y_[size_t(j)])) {
        y_[size_t(j)] = by;
        ++reachable_;
        todo.push_back(j);
      }
    }
  }
  // Diagonals: where both ways round the corner are open.
  for (int i = 0; i < (int)y_.size(); ++i) {
    if (std::isnan(y_[size_t(i)])) continue;
    int ix = i % nx_, iz = i / nx_;
    for (int d = 4; d < 8; ++d) {
      int jx = ix + kDx[d], jz = iz + kDz[d];
      if (jx < 0 || jz < 0 || jx >= nx_ || jz >= nz_) continue;
      int sx_dir = dir_of(kDx[d], 0), sz_dir = dir_of(0, kDz[d]);
      int ax = index(jx, iz), az = index(ix, jz);
      if (linked(i, sx_dir) && linked(i, sz_dir) && linked(ax, sz_dir) && linked(az, sx_dir))
        links_[size_t(i)] |= uint8_t(1 << d);
    }
  }
}

void NavGrid::build_flat(float min_x, float max_x, float min_z, float max_z, float y, float cell) {
  cell_ = cell;
  x0_ = min_x;
  z0_ = min_z;
  nx_ = std::max(1, int((max_x - min_x) / cell));
  nz_ = std::max(1, int((max_z - min_z) / cell));
  y_.assign(size_t(nx_) * nz_, y);
  links_.assign(y_.size(), 0);
  reachable_ = y_.size();
  for (int i = 0; i < (int)y_.size(); ++i)
    for (int d = 0; d < 8; ++d) {
      int jx = i % nx_ + kDx[d], jz = i / nx_ + kDz[d];
      if (jx >= 0 && jz >= 0 && jx < nx_ && jz < nz_) links_[size_t(i)] |= uint8_t(1 << d);
    }
}

bool NavGrid::nearest(Vec3 p, Vec3& out, float max, bool level) const {
  int cx, cz;
  if (nx_ == 0) return false;
  cx = std::clamp(int(std::floor((p.x - x0_) / cell_)), 0, nx_ - 1);
  cz = std::clamp(int(std::floor((p.z - z0_) / cell_)), 0, nz_ - 1);
  float best = max * max;
  int found = -1;
  int rings = int(std::ceil(max / cell_)) + 1;
  for (int r = 0; r <= rings; ++r) {
    if (found >= 0 && (float(r) - 1) * cell_ > std::sqrt(best)) break;
    for (int dz = -r; dz <= r; ++dz)
      for (int dx = -r; dx <= r; ++dx) {
        if (std::max(std::abs(dx), std::abs(dz)) != r) continue;
        int ix = cx + dx, iz = cz + dz;
        if (ix < 0 || iz < 0 || ix >= nx_ || iz >= nz_) continue;
        int i = index(ix, iz);
        float y = y_[size_t(i)];
        if (std::isnan(y) || (level && std::fabs(y - p.y) > 2.5f)) continue;
        Vec3 c = centre(i);
        float d2 = (c.x - p.x) * (c.x - p.x) + (c.z - p.z) * (c.z - p.z);
        if (d2 < best) best = d2, found = i;
      }
  }
  if (found < 0) return false;
  out = centre(found);
  // Its own cell: keep the exact point.
  int px, pz;
  if (cell_of(p.x, p.z, px, pz) && index(px, pz) == found) out = {p.x, out.y, p.z};
  return true;
}

float NavGrid::height(float x, float z, float fallback) const {
  int ix, iz;
  if (!cell_of(x, z, ix, iz)) return fallback;
  float y = y_[size_t(index(ix, iz))];
  return std::isnan(y) ? fallback : y;
}

bool NavGrid::walkable(Vec3 p) const {
  int ix, iz;
  if (!cell_of(p.x, p.z, ix, iz)) return false;
  float y = y_[size_t(index(ix, iz))];
  return !std::isnan(y) && std::fabs(y - p.y) < 1.0f;
}

bool NavGrid::line_clear(Vec3 a, Vec3 b) const {
  int ix, iz;
  if (!cell_of(a.x, a.z, ix, iz) || std::isnan(y_[size_t(index(ix, iz))])) return false;
  float len = std::hypot(b.x - a.x, b.z - a.z);
  int n = std::max(1, int(std::ceil(len / (cell_ * 0.35f))));
  for (int k = 1; k <= n; ++k) {
    float t = float(k) / float(n);
    int jx, jz;
    if (!cell_of(a.x + (b.x - a.x) * t, a.z + (b.z - a.z) * t, jx, jz)) return false;
    if (jx == ix && jz == iz) continue;
    int d = dir_of(jx - ix, jz - iz);
    if (d < 0 || !linked(index(ix, iz), d)) return false;
    ix = jx, iz = jz;
  }
  return true;
}

std::vector<Vec3> NavGrid::path(Vec3 from, Vec3 to) const {
  std::vector<Vec3> out;
  Vec3 a, b;
  if (!nearest(from, a, 3.0f) || !nearest(to, b, 6.0f)) return out;
  int ax, az, bx, bz;
  cell_of(a.x, a.z, ax, az);
  cell_of(b.x, b.z, bx, bz);
  int s = index(ax, az), g = index(bx, bz);
  if (s == g) {
    out.push_back(b);
    return out;
  }
  // A*, eight ways, a little dearer up and down.
  std::vector<float> cost(y_.size(), std::numeric_limits<float>::infinity());
  std::vector<int> from_cell(y_.size(), -1);
  using Item = std::pair<float, int>;
  std::priority_queue<Item, std::vector<Item>, std::greater<Item>> open;
  auto guess = [&](int i) {
    float dx = std::fabs(float(i % nx_ - bx)), dz = std::fabs(float(i / nx_ - bz));
    return (std::max(dx, dz) + 0.4142f * std::min(dx, dz)) * cell_;
  };
  cost[size_t(s)] = 0;
  open.push({guess(s), s});
  bool reached = false;
  while (!open.empty()) {
    auto [f, i] = open.top();
    open.pop();
    if (i == g) {
      reached = true;
      break;
    }
    if (f - guess(i) > cost[size_t(i)] + 1e-4f) continue;  // stale
    int ix = i % nx_, iz = i / nx_;
    for (int d = 0; d < 8; ++d) {
      if (!linked(i, d)) continue;
      int j = index(ix + kDx[d], iz + kDz[d]);
      float c = cost[size_t(i)] + (d < 4 ? 1.0f : 1.4142f) * cell_ + std::fabs(y_[size_t(j)] - y_[size_t(i)]) * 0.5f;
      if (c < cost[size_t(j)]) {
        cost[size_t(j)] = c;
        from_cell[size_t(j)] = i;
        open.push({c + guess(j), j});
      }
    }
  }
  if (!reached) return out;
  std::vector<int> cells;
  for (int i = g; i != -1; i = from_cell[size_t(i)]) cells.push_back(i);
  std::reverse(cells.begin(), cells.end());
  // Corners only: from each, on to the farthest cell still in a straight, clear line.
  Vec3 here = from;
  size_t k = 0;
  while (k + 1 < cells.size()) {
    size_t far = k + 1;
    for (size_t j = std::min(cells.size() - 1, k + 80); j > k + 1; --j)
      if (line_clear(here, j + 1 == cells.size() ? b : centre(cells[j]))) {
        far = j;
        break;
      }
    here = far + 1 == cells.size() ? b : centre(cells[far]);
    out.push_back(here);
    k = far;
  }
  if (out.empty() || std::hypot(out.back().x - b.x, out.back().z - b.z) > 1e-3f) out.push_back(b);
  return out;
}

bool NavGrid::ray_hit(const Ray& r, Vec3& out, float max) const {
  float stepd = cell_ * 0.2f;
  for (float t = stepd; t <= max; t += stepd) {
    Vec3 p = r.origin + r.dir * t;
    int ix, iz;
    if (!cell_of(p.x, p.z, ix, iz)) continue;
    float y = y_[size_t(index(ix, iz))];
    if (std::isnan(y)) continue;
    if (p.y <= y + 0.02f && p.y > y - 0.6f) {
      out = {p.x, y, p.z};
      return true;
    }
  }
  return false;
}

bool NavGrid::spot_away(Vec3 from, float dist, Vec3& out) const {
  float best = 1e9f;
  int found = -1;
  for (int i = 0; i < (int)y_.size(); ++i) {
    if (std::isnan(y_[size_t(i)])) continue;
    Vec3 c = centre(i);
    if (std::fabs(c.y - from.y) > 3.0f) continue;
    float d = std::fabs(std::hypot(c.x - from.x, c.z - from.z) - dist);
    // Among those the right way off, one with all its neighbours open (not jammed in a corner).
    if (links_[size_t(i)] != 0xFF) d += 2;
    if (d < best) best = d, found = i;
  }
  if (found < 0) return false;
  out = centre(found);
  return true;
}

}  // namespace fi
