// Your phone: a handheld screen you pull out anywhere, showing a real window (Discord) that you can use.
// This is its pose and its states only: no platform, no GPU, tested on its own (the window side is
// src/app/phone_screen.h).
//
// Flat, it hangs off your view: "held" low and to the right where you can glance at it, "raised" up in front of
// your face, big enough to read. In the headset it sits in your left hand, screen towards your eyes.
// It's drawn as two bare panels: its case, and the window's picture on it a few millimetres in front.
#pragma once
#include "core/room.h"
#include <optional>

namespace fi {

struct Phone {
  enum class State { Away, Held, Raised };
  State state = State::Away;
  float shown = 0;    // 0: in your pocket, 1: in your hand; eased towards where `state` wants it
  float raise = 0;    // 0: held low, 1: raised in front of your face (flat only); eased too
  float aspect = 9.0f / 16.0f;  // the window's height / width
  float case_margin = 0.008f;   // metres of case round the screen
  float case_chin = 0.014f;     // ... and a little more at the bottom (and top, held landscape: its sides)

  // P (or the left hand's A): out, then up to your face, then away.
  void next();
  void put_away() { state = State::Away; }
  bool out() const { return state != State::Away; }
  bool visible() const { return shown > 0.01f; }
  // Eases `shown` and `raise` towards the state over about a fifth of a second.
  void update(float dt);

  // Lays the phone out for this frame. Flat: from the camera (where you look, and how wide the view is).
  void place_flat(const Camera& cam, float view_aspect);
  // Headset: in a hand, its screen turned to your eyes (`head`), held a little above and ahead of the grip.
  void place_in_hand(const Pose& hand_aim, Vec3 head);

  const Panel& screen() const { return screen_; }
  const Panel& body() const { return case_; }
  // Where a ray meets the screen (front side, while it's out): u, v across and down the window's picture.
  std::optional<Hit> pick(const Ray& ray) const;

  // A panel whose middle is at `centre`, upright, turned to face `eye`. Exposed for the tests.
  static Panel facing(Vec3 centre, Vec3 eye, float width, float aspect);

 private:
  void finish(Vec3 centre, Vec3 eye, float width, Vec3 pocket);
  Panel screen_, case_;
};

}  // namespace fi
