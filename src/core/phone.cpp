#include "core/phone.h"
#include <algorithm>
#include <cmath>

namespace fi {

namespace {
constexpr float kLongSide = 0.16f;  // metres: the screen's long side, held
float ease(float t) {
  t = std::clamp(t, 0.0f, 1.0f);
  return t * t * (3 - 2 * t);
}
Vec3 lerp(Vec3 a, Vec3 b, float t) { return a + (b - a) * t; }
}  // namespace

void Phone::next() {
  switch (state) {
    case State::Away: state = State::Held; break;
    case State::Held: state = State::Raised; break;
    case State::Raised: state = State::Away; break;
  }
}

void Phone::update(float dt) {
  float rate = std::clamp(dt * 5.5f, 0.0f, 1.0f);  // about a fifth of a second
  auto toward = [&](float& v, float target) {
    v += (target - v) * rate;
    if (std::fabs(target - v) < 0.002f) v = target;
  };
  toward(shown, out() ? 1.0f : 0.0f);
  // Raised and put away together: it comes down as it goes, so it doesn't vanish in front of your face.
  toward(raise, state == State::Raised ? 1.0f : 0.0f);
}

Panel Phone::facing(Vec3 centre, Vec3 eye, float width, float aspect) {
  Panel p;
  p.width = width;
  p.aspect = aspect;
  Vec3 d = centre - eye;
  float flat = std::sqrt(d.x * d.x + d.z * d.z);
  if (flat < 0.02f) {  // right above or below your eyes: face back along where it is, a little ahead
    flat = 0.02f;
    if (std::fabs(d.x) + std::fabs(d.z) < 1e-6f) d = {0, 0, -1};
  }
  p.yaw = std::atan2(d.x, -d.z);
  p.distance = flat;
  p.height = 0;
  p.anchor = centre - p.forward() * flat;  // so centre() comes back exactly
  return p;
}

void Phone::finish(Vec3 centre, Vec3 eye, float width, Vec3 pocket) {
  centre = lerp(pocket, centre, ease(shown));
  screen_ = facing(centre, eye, width, aspect);
  // The case: a little bigger all round, a few millimetres behind the screen.
  bool landscape = aspect < 1;
  float h = width * aspect;
  float cw = width + 2 * case_margin + (landscape ? 2 * case_chin : 0);
  float ch = h + 2 * case_margin + (landscape ? 0 : 2 * case_chin);
  Vec3 behind = screen_.forward() * 0.004f;
  case_ = facing(centre + behind, eye, cw, ch / cw);
}

void Phone::place_flat(const Camera& cam, float view_aspect) {
  Vec3 f, r, u;
  cam.basis(f, r, u);
  Vec3 eye = cam.pos;
  float held_w = aspect < 1 ? kLongSide : kLongSide / aspect;
  Vec3 held = eye + f * 0.42f + r * 0.10f - u * 0.11f;
  // Raised: as big as fits the view with a little room round it.
  float d = 0.34f;
  float th = std::tan(cam.fov_y / 2), tw = th * std::max(0.2f, view_aspect);
  float raised_w = std::min(0.9f * 2 * d * tw, 0.84f * 2 * d * th / aspect);
  Vec3 up_front = eye + f * d;
  float k = ease(raise);
  Vec3 centre = lerp(held, up_front, k);
  float width = held_w + (raised_w - held_w) * k;
  finish(centre, eye, width, centre - u * 0.35f);
}

void Phone::place_in_hand(const Pose& hand, Vec3 head) {
  Vec3 hand_up = rotate(hand.orientation, {0, 1, 0}), hand_fwd = rotate(hand.orientation, {0, 0, -1});
  Vec3 centre = hand.position + hand_up * 0.07f + hand_fwd * 0.02f;
  float width = aspect < 1 ? kLongSide : kLongSide / aspect;
  finish(centre, head, width, hand.position - Vec3{0, 0.25f, 0});
}

std::optional<Hit> Phone::pick(const Ray& ray) const {
  if (shown < 0.9f) return std::nullopt;  // not in your hand yet
  const Panel& p = screen_;
  Vec3 n = p.forward() * -1.0f;  // the screen faces you
  float denom = dot(ray.dir, n);
  if (denom >= -1e-6f) return std::nullopt;
  float t = dot(p.centre() - ray.origin, n) / denom;
  if (t <= 0) return std::nullopt;
  Vec3 local = ray.origin + ray.dir * t - p.centre();
  float u = dot(local, p.right()) / p.width + 0.5f;
  float v = 0.5f - local.y / p.panel_height();
  if (u < 0 || u > 1 || v < 0 || v > 1) return std::nullopt;
  Hit h;
  h.panel = -1;
  h.u = u, h.v = v, h.t = t;
  return h;
}

}  // namespace fi
