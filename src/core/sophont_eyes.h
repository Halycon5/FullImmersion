// A sophont's ring eyes, as RZ Engine moves them (its game/ring_eyes.{h,cpp}, which src/rz doesn't vendor; ported here
// without the parts for an eye shot out). The RZ core's glowing eyes are rings: 16 points round each socket's middle,
// each on a bone of its own (eyering00_L .. eyering15_L, then two middles the glow is filled from; _R the same), and the
// model's "eye" part is that fill skinned to them. Left alone the bones hold Milk's round ring; moving them gives it
// another shape. The shapes come from the avatar's eyes.txt, each the same points in the same order, so any one tweens
// into any other point by point; idle.txt's `blink` and `gaze` lines time the blinks and small glances.
#pragma once
#include "rz/asset/model.h"
#include "rz/core/math.h"

#include <cstdint>
#include <string>
#include <vector>

namespace fi {

class SophontEyes {
 public:
  // Reads `avatar_dir`'s eyes.txt (and idle.txt's timing) and finds the rings' bones in `m`. False, with `err` set,
  // for an avatar whose eyes aren't rings; the body then wears its eye part as it was made.
  bool load(const std::string& avatar_dir, const rz::Model& m, std::string* err = nullptr);
  bool ready() const { return n_ > 0 && !shapes_.empty() && eye_[0] >= 0 && eye_[1] >= 0; }

  // A shape's number by its name (any case), -1 if there's none; and the names, in eyes.txt's order.
  int shape(const std::string& name) const;
  std::vector<std::string> shape_names() const;
  // Begins resting in `rest` (-1: eyes.txt's own) from the first frame, its blinks and glances seeded so that a crowd
  // doesn't blink as one.
  void start(int rest, uint32_t seed);
  // Rests in another shape, eased into it (the Look's Eye shape changed).
  void rest_in(int shape);
  // An expression for `seconds`, then back to rest (-1: back to rest now).
  void express(int shape, float seconds);
  void blink_now() { blinking_ = 0; }

  // A step: the tween, the blinks and glances, and the look. `look` is where it looks within its head (-1..1: to the
  // model's right, up).
  void tick(float dt, const float look[2]);
  // Moves the rings' bones to the shape now, each round its eye as the eye is posed (`nodes`: the posed model's node
  // worlds, before joint_matrices).
  void apply(const rz::Model& m, std::vector<rz::Mat4>* nodes) const;

  // Now: 0 open .. 1 shut; the shape it rests in.
  float blink() const { return blink_; }
  int resting() const { return rest_ >= 0 ? rest_ : rest0_; }

 private:
  struct Shape {
    std::string name;
    std::vector<rz::Vec2> pts;  // the ring's points, then its two middles: u out from the nose, v up, in its radius
  };
  // The shape now round its eye's middle (model units): tweened, blinking.
  std::vector<rz::Vec2> shape_now() const;

  // eyes.txt and idle.txt
  int n_ = 0;
  float radius_ = 0;
  int rest0_ = 0;
  std::vector<Shape> shapes_;
  float blink_lo_ = 2.2f, blink_hi_ = 5.5f, blink_for_ = 0.16f, twice_ = 0.18f, shut_ = 0.45f;
  float gaze_lo_ = 0.7f, gaze_hi_ = 3.2f, away_ = 0.6f, across_ = 0.35f, up_ = 0.25f, dart_ = 22.0f;
  // the bones: each side's eye (0 the model's left), its ring's points and middles
  int eye_[2] = {-1, -1};
  std::vector<int> bone_[2];
  float head_x_ = 0;  // the head's middle at rest, to tell which way is out from the nose

  // how they are now
  int rest_ = -1, shape_ = -1, from_ = -1;
  float tween_ = 1, hold_ = 0;
  float blink_ = 0, blinking_ = -1, next_blink_ = 2.5f;
  float look_[2] = {0, 0}, glance_[2] = {0, 0}, next_glance_ = 1.2f;
  uint32_t seed_ = 0x5eed1u;
};

}  // namespace fi
