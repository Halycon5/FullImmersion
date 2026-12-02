// RZ Engine's player movement over a FullImmersion map: see mover.h.
#include "core/mover.h"
#include "rz/core/collide.h"
#include "rz/game/movement.h"
#include <algorithm>
#include <cmath>

namespace fi {

namespace {
constexpr float kTick = 1.0f / 120.0f;  // RZ's fixed tick
constexpr float kSlab = 0.02f;          // each triangle's brush reaches this far either side of it
rz::Vec3 R(Vec3 v) { return {v.x, v.y, v.z}; }
Vec3 F(rz::Vec3 v) { return {v.x, v.y, v.z}; }

// A triangle as a thin convex brush: its two faces, and a side up each edge.
bool slab(Vec3 fa, Vec3 fb, Vec3 fc, rz::Brush& b) {
  rz::Vec3 a = R(fa), bb = R(fb), c = R(fc);
  rz::Vec3 n = rz::cross(bb - a, c - a);
  if (rz::length(n) < 1e-6f) return false;
  n = rz::normalize(n);
  b = rz::Brush{};
  b.planes.push_back({n, rz::dot(n, a) + kSlab});
  b.planes.push_back({-n, -rz::dot(n, a) + kSlab});
  const rz::Vec3 v[3] = {a, bb, c};
  for (int i = 0; i < 3; ++i) {
    rz::Vec3 p = v[i], q = v[(i + 1) % 3], r = v[(i + 2) % 3];
    rz::Vec3 e = rz::cross(q - p, n);
    if (rz::length(e) < 1e-7f) return false;
    e = rz::normalize(e);
    if (rz::dot(e, r - p) > 0) e = -e;
    b.planes.push_back({e, rz::dot(e, p)});
  }
  return rz::build_brush(b);
}
}  // namespace

struct Mover::Impl {
  std::vector<rz::Brush> world;
  rz::BrushTree tree;
  rz::MoveTuning tune = rz::tuning_for_height(1.75f);
  rz::Player p;
  Vec3 prev, cur;
  float acc = 0;
  float impact = 0;

  rz::MoveInput input(const MoverKeys& k) const {
    rz::MoveInput in;
    in.forward = std::clamp(k.forward, -1.0f, 1.0f);
    in.side = std::clamp(k.side, -1.0f, 1.0f);
    in.jump = k.jump, in.duck = k.duck, in.run = k.run;
    in.grab[0] = k.grab[0], in.grab[1] = k.grab[1];
    in.yaw = -k.yaw;  // RZ turns the other way round (both look down -z at 0)
    in.pitch = k.pitch;
    return in;
  }
  struct Trees {  // the tree for this world, for these queries only
    explicit Trees(const Impl& d) { rz::collide_trees(&d.world, &d.tree); }
    ~Trees() { rz::collide_trees(nullptr, nullptr); }
  };
};

Mover::Mover() : d_(std::make_unique<Impl>()) {}
Mover::~Mover() = default;
Mover::Mover(Mover&&) noexcept = default;
Mover& Mover::operator=(Mover&&) noexcept = default;

void Mover::build(const Collider& c) {
  Impl& d = *d_;
  d.world.clear();
  std::vector<int> walls;  // upright ones with a level top edge: maybe a ledge
  std::vector<float> wall_top;
  std::vector<Vec3> wall_mid, wall_n;
  for (size_t i = 0; i < c.triangle_count(); ++i) {
    Vec3 a, b, t;
    c.triangle(i, a, b, t);
    rz::Brush br;
    if (!slab(a, b, t, br)) continue;
    rz::Vec3 n = br.planes[0].n;
    br.climbable = std::fabs(n.y) > 0.7f;  // a top's edge can be held (above your middle: not the floor you're on)
    if (std::fabs(n.y) < 0.3f) {
      float top = std::max({a.y, b.y, t.y});
      Vec3 up[3];
      int k = 0;
      for (Vec3 v : {a, b, t})
        if (v.y > top - 0.01f && k < 3) up[k++] = v;
      if (k == 2) {
        walls.push_back(int(d.world.size()));
        wall_top.push_back(top);
        wall_mid.push_back((up[0] + up[1]) * 0.5f);
        wall_n.push_back(normalize(Vec3{n.x, 0, n.z}));
      }
    }
    d.world.push_back(std::move(br));
  }
  d.tree.build(d.world, 0, int(d.world.size()));
  Impl::Trees on(d);
  // A wall is a ledge where a floor runs back from its top, on either side: a hand can hold its edge.
  for (size_t w = 0; w < walls.size(); ++w)
    for (float s : {1.0f, -1.0f}) {
      Vec3 from = wall_mid[w] + wall_n[w] * (0.15f * s) + Vec3{0, 0.12f, 0};
      rz::RayHit h = rz::raycast(d.world, R(from), {0, -1, 0}, 0.3f);
      if (h.hit && h.normal.y > 0.7f && std::fabs(h.point.y - wall_top[w]) < 0.08f) {
        d.world[size_t(walls[w])].climbable = true;
        break;
      }
    }
}

bool Mover::empty() const { return d_->world.empty(); }
size_t Mover::brushes() const { return d_->world.size(); }

void Mover::set_height(float metres) {
  rz::MoveProfile way = d_->p.profile;
  d_->tune = rz::tuning_for_height(metres);
  d_->p.profile = way;
}

void Mover::place(Vec3 feet) {
  rz::MoveProfile way = d_->p.profile;
  d_->p = rz::Player{};
  d_->p.profile = way;
  d_->p.fuel = d_->tune.skate_fuel;
  d_->p.dash_charges = d_->tune.dash_charges;
  d_->p.feet = R(feet);
  d_->prev = d_->cur = feet;
  d_->acc = 0;
}

void Mover::step(const MoverKeys& k, float dt) {
  Impl& d = *d_;
  d.acc = std::min(d.acc + std::max(dt, 0.0f), 0.25f);  // (a stall: dropped, not caught up in a burst)
  if (d.world.empty() || d.acc < kTick) return;
  Impl::Trees on(d);
  rz::MoveInput in = d.input(k);
  while (d.acc >= kTick) {
    d.acc -= kTick;
    d.prev = F(d.p.feet);
    rz::move_player(d.p, in, kTick, d.world, d.tune);
    if (d.p.landed) d.impact = d.p.impact;
    d.cur = F(d.p.feet);
  }
}

Vec3 Mover::feet() const {
  float t = d_->acc / kTick;
  if (length(d_->cur - d_->prev) > 1.0f) return d_->cur;  // a jump of place: no smoothing across it
  return d_->prev + (d_->cur - d_->prev) * t;
}
Vec3 Mover::vel() const { return F(d_->p.vel); }
bool Mover::on_ground() const { return d_->p.on_ground; }
bool Mover::ducked() const { return d_->p.ducked; }
bool Mover::sliding() const { return d_->p.sliding || d_->p.dash_slide > 0 || d_->p.tucked; }
bool Mover::climbing() const { return d_->p.climbing(); }
float Mover::eye_share() const { return d_->p.eye(d_->tune) / d_->tune.eye_height; }

bool Mover::hold_in_reach(int hand, const MoverKeys& k) const {
  const Impl& d = *d_;
  if (hand < 0 || hand > 1 || d.world.empty()) return false;
  if (d.p.hands[hand].holding) return true;
  Impl::Trees on(d);
  rz::Grip g[2];
  bool ok[2] = {false, false};
  rz::hand_aims(d.p, d.input(k), d.world, d.tune, g, ok);
  return ok[hand];
}

float Mover::take_impact() {
  float i = d_->impact;
  d_->impact = 0;
  return i;
}

void Mover::set_way(MoveWay w) {
  d_->p.profile = w == MoveWay::Skate ? rz::MoveProfile::Skate : w == MoveWay::Triple ? rz::MoveProfile::Triple : rz::MoveProfile::Basic;
  d_->p.skating = d_->p.jetting = d_->p.tucked = false;
}
MoveWay Mover::way() const {
  return d_->p.profile == rz::MoveProfile::Skate ? MoveWay::Skate : d_->p.profile == rz::MoveProfile::Triple ? MoveWay::Triple : MoveWay::Basic;
}

const wchar_t* way_name(MoveWay w) {
  return w == MoveWay::Skate ? L"Skating" : w == MoveWay::Triple ? L"Triple jump and dash" : L"Run, slide and hop";
}

}  // namespace fi
