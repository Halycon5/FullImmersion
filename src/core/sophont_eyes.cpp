// A sophont's ring eyes (core/sophont_eyes.h): RZ Engine's game/ring_eyes.cpp, ported.
#include "core/sophont_eyes.h"

#include "rz/core/rng.h"
#include "rz/core/text.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace fi {

namespace {

// idle.txt's spans: "lo-hi", or one number for both
void span(const std::string& v, float* lo, float* hi) {
  const size_t dash = v.find('-', 1);
  float a = 0, b = 0;
  if (dash == std::string::npos) {
    if (rz::parse_float(v, &a) && a > 0) *lo = *hi = a;
  } else if (rz::parse_float(v.substr(0, dash), &a) && rz::parse_float(v.substr(dash + 1), &b) && a > 0 && b >= a) {
    *lo = a, *hi = b;
  }
}

}  // namespace

bool SophontEyes::load(const std::string& dir, const rz::Model& m, std::string* err) {
  *this = SophontEyes{};
  std::string text;
  if (!rz::read_text_file(dir + "eyes.txt", &text)) {
    if (err) *err = "no eyes.txt";
    return false;
  }
  std::string rest_name, bad;
  rz::for_each_line(text, [&](const std::string& raw) {
    const std::string l = rz::trim(raw);
    if (l.empty() || l[0] == '#') return;
    std::istringstream in(l);
    std::string key;
    in >> key;
    if (key == "ring") in >> n_;
    else if (key == "radius") in >> radius_;
    else if (key == "rest") in >> rest_name;
    else if (key == "shape") {
      Shape s;
      in >> s.name;
      rz::Vec2 p;
      while (in >> p.x >> p.y) s.pts.push_back(p);
      shapes_.push_back(std::move(s));
    }
  });
  for (const Shape& s : shapes_)
    if ((int)s.pts.size() != n_ + 2) bad = s.name;
  if (n_ <= 0 || radius_ <= 0 || shapes_.empty() || !bad.empty()) {
    if (err) *err = bad.empty() ? "eyes.txt: a ring, its radius and a shape are needed" : "eyes.txt: shape " + bad + " hasn't its ring's points and two middles";
    *this = SophontEyes{};
    return false;
  }
  rest0_ = std::max(0, shape(rest_name));

  if (rz::read_text_file(dir + "idle.txt", &text))
    rz::for_each_line(text, [&](const std::string& raw) {
      std::istringstream words(rz::trim(raw));
      std::string kind;
      words >> kind;
      if (kind != "blink" && kind != "gaze") return;
      for (std::string key, value; words >> key >> value;) {
        float v = 0;
        if (key == "every") {
          span(value, kind == "blink" ? &blink_lo_ : &gaze_lo_, kind == "blink" ? &blink_hi_ : &gaze_hi_);
          continue;
        }
        if (!rz::parse_float(value, &v)) continue;
        if (kind == "blink") {
          if (key == "for" && v > 0) blink_for_ = v;
          else if (key == "twice") twice_ = rz::clampf(v, 0, 1);
          else if (key == "shut") shut_ = rz::clampf(v, 0.05f, 0.95f);
        } else {
          if (key == "away") away_ = rz::clampf(v, 0, 1);
          else if (key == "across") across_ = rz::clampf(v, 0, 1);
          else if (key == "up") up_ = rz::clampf(v, 0, 1);
          else if (key == "dart" && v > 0) dart_ = v;
        }
      }
    });

  for (int side = 0; side < 2; ++side) {
    const char* sfx = side == 0 ? "_L" : "_R";
    eye_[side] = m.bone(side == 0 ? rz::HumanBone::LeftEye : rz::HumanBone::RightEye);
    bone_[side].assign((size_t)n_ + 2, -1);
    for (int k = 0; k < n_ + 2; ++k) {
      char want[32];
      if (k < n_) std::snprintf(want, sizeof want, "eyering%02d%s", k, sfx);
      else std::snprintf(want, sizeof want, "eyeringm%d%s", k - n_, sfx);
      for (size_t i = 0; i < m.nodes.size(); ++i)
        if (m.nodes[i].name == want) bone_[side][(size_t)k] = (int)i;
      if (bone_[side][(size_t)k] < 0) eye_[side] = -1;  // (one missing: none of that eye moves)
    }
  }
  const int head = m.bone(rz::HumanBone::Head);
  head_x_ = head >= 0 ? rz::mat_origin(m.nodes[(size_t)head].rest_world).x : 0.0f;
  if (!ready()) {
    if (err) *err = "the model hasn't the rings' bones";
    return false;
  }
  start(-1, 0x5eed1u);
  return true;
}

int SophontEyes::shape(const std::string& name) const {
  for (size_t i = 0; i < shapes_.size(); ++i)
    if (rz::lower(shapes_[i].name) == rz::lower(name)) return (int)i;
  return -1;
}

std::vector<std::string> SophontEyes::shape_names() const {
  std::vector<std::string> out;
  for (const Shape& s : shapes_) out.push_back(s.name);
  return out;
}

void SophontEyes::start(int rest, uint32_t seed) {
  rest_ = shape_ = from_ = rest;  // (already in it, not tweened in from eyes.txt's own)
  tween_ = 1, hold_ = 0;
  blink_ = 0, blinking_ = -1;
  look_[0] = look_[1] = glance_[0] = glance_[1] = 0;
  seed_ = rz::lowbias32(seed ^ 0x9e3779b9u) | 1u;
  next_blink_ = rz::rnd_range(seed_, 0.2f, blink_hi_);
  next_glance_ = rz::rnd_range(seed_, 0.1f, gaze_hi_);
}

void SophontEyes::express(int s, float seconds) {
  const int to = s >= 0 ? s : rest_;
  if (to != shape_) from_ = shape_, shape_ = to, tween_ = 0;
  hold_ = s >= 0 ? std::max(0.0f, seconds) : 0.0f;
}

void SophontEyes::rest_in(int s) {
  if (s == rest_) return;
  const bool resting = hold_ <= 0;
  rest_ = s;
  if (resting) express(-1, 0);
}

void SophontEyes::tick(float dt, const float look[2]) {
  if (!ready()) return;
  constexpr float kTween = 0.14f;  // s a shape takes to turn into another (RZ's)
  tween_ = std::min(1.0f, tween_ + dt / kTween);
  if (hold_ > 0 && (hold_ -= dt) <= 0) express(-1, 0);
  // Blinks: a few seconds apart, now and then twice; shutting takes `shut_` of one, opening the rest.
  if (blinking_ >= 0) {
    blinking_ += dt;
    const float k = blinking_ / std::max(1e-3f, blink_for_);
    blink_ = k < shut_ ? rz::smooth01(k / shut_) : rz::smooth01(1 - (k - shut_) / (1 - shut_));
    if (k >= 1) blinking_ = -1, blink_ = 0;
  } else if ((next_blink_ -= dt) <= 0) {
    blinking_ = 0;
    next_blink_ = rz::rnd01_or(&seed_, 0x5eed1u) < twice_ ? blink_for_ + 0.08f : rz::rnd_range(seed_, blink_lo_, blink_hi_);
  }
  // Glances: small looks of their own, back to the middle as often as away.
  if ((next_glance_ -= dt) <= 0) {
    const bool away = rz::rnd01_or(&seed_, 0x5eed1u) < away_;
    glance_[0] = away ? rz::rnd_range(seed_, -across_, across_) : 0.0f;
    glance_[1] = away ? rz::rnd_range(seed_, -up_, up_) : 0.0f;
    next_glance_ = rz::rnd_range(seed_, gaze_lo_, gaze_hi_);
  }
  for (int a = 0; a < 2; ++a) look_[a] = rz::approach(look_[a], rz::clampf(look[a] + glance_[a], -1, 1), dart_, dt);
}

std::vector<rz::Vec2> SophontEyes::shape_now() const {
  const auto pick = [&](int s) {
    const int i = s >= 0 ? s : rest_ >= 0 ? rest_ : rest0_;
    return &shapes_[(size_t)std::clamp(i, 0, (int)shapes_.size() - 1)];
  };
  const Shape *a = pick(from_), *b = pick(shape_);
  const float t = rz::smooth01(tween_);
  std::vector<rz::Vec2> uv((size_t)n_ + 2);
  float lo = 1e9f, hi = -1e9f;
  for (size_t k = 0; k < uv.size(); ++k) {
    uv[k] = rz::Vec2{rz::lerpf(a->pts[k].x, b->pts[k].x, t), rz::lerpf(a->pts[k].y, b->pts[k].y, t)};
    if ((int)k < n_) lo = std::min(lo, uv[k].y), hi = std::max(hi, uv[k].y);
  }
  // A blink shuts it to a line a little below its middle, as a lid comes further down than up.
  const float mid = rz::lerpf(0.5f * (lo + hi), lo, 0.25f), open = 1 - 0.93f * blink_;
  for (rz::Vec2& p : uv) p = rz::Vec2{p.x * radius_, (mid + (p.y - mid) * open) * radius_};
  return uv;
}

void SophontEyes::apply(const rz::Model& m, std::vector<rz::Mat4>* nodes) const {
  if (!ready() || nodes->size() != m.nodes.size()) return;
  constexpr float kAcross = 0.85f, kUp = 1.10f;  // how far a look moves the ring in its socket, in radii (RZ's)
  const std::vector<rz::Vec2> uv = shape_now();
  const rz::Vec2 look{look_[0] * kAcross * radius_, look_[1] * kUp * radius_};
  for (int side = 0; side < 2; ++side) {
    const int e = eye_[side];
    const rz::Mat4& eye_rest = m.nodes[(size_t)e].rest_world;
    const rz::Vec3 c = rz::mat_origin(eye_rest);
    const float out = c.x >= head_x_ ? 1.0f : -1.0f;  // (u runs out from the nose: mirrored for the other eye)
    const rz::Mat4 to_eye = rz::mat_inverse_affine(eye_rest);
    // Each point placed at rest round the eye's middle, then carried with the eye as it's posed.
    for (size_t k = 0; k < uv.size(); ++k) {
      const rz::Vec3 at = c + rz::Vec3{out * uv[k].x + look.x, uv[k].y + look.y, 0.0f};
      (*nodes)[(size_t)bone_[side][k]] = (*nodes)[(size_t)e] * rz::mat_translate(rz::mat_point(to_eye, at));
    }
  }
}

}  // namespace fi
