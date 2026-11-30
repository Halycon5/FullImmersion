// RZ Engine: how a sophont walks and runs (Milk, 2026-11-15: "The walking animation has the arms nearly teleport front
// and back with no realistic cadence or movement. And the running is even derpier. I'd like for the character to lean
// forwards a bit more, leaning into the animal-hybrid nature of Sophonts ... less derpy and more realistic"). The
// numbers of a gait from how fast you go and how much of a run it is, and the arms' swing through it; body_pose.cpp
// poses the body from them, feet.cpp plants the feet on them. Pure: no state, no model.
// - The stride: steps no longer than the legs make believable (a walk's about a leg, a run's up to 1.7 legs), so a
//   fast body steps quicker rather than doing the splits; the share of each stride a foot is down from 60% (a walk:
//   both down between steps) to 30% (a run: in the air between them).
// - The lean: the trunk forward from the hips, a little walking and well into a run, as an animal-hybrid carries
//   itself; the head kept level against it.
// - The arms: each swung from the shoulder on a smooth, offset curve (further forward than back), a beat behind the
//   opposite leg, the elbow soft walking and held near a right angle running, bending a little more as the arm comes
//   forward. Never a snap: the curve is continuous, and how far it swings follows the gait's blend.
#pragma once

namespace rz {

struct Gait {
    float step = 1;         // metres a step (a full stride is two)
    float cadence = 2;      // steps a second
    float stance = 0.6f;    // the share of a stride each foot is down
    float lift = 0.15f;     // how high a swinging foot is lifted, in legs
    float lean = 0;         // the trunk forward from the hips (radians): spine's share and chest's (`chest_share`)
    float hip_drop = 0;     // the hips lowered, in legs (a run sits lower)
    float bounce = 0.012f;  // the hips' own dip mid-stance, in legs (a walk's slight; a run's spring)
    float arm_fwd = 0.3f;   // how far an arm swings forward of hanging, and back (radians)
    float arm_back = 0.25f;
    float elbow = 0.25f;    // the elbow's bend at the swing's middle (radians), and how much more swung forward
    float elbow_fwd = 0.2f;
    float arm_lag = 0.35f;  // the arms a beat behind the legs (radians of the stride)
};

constexpr float kGaitChestShare = 0.3f;  // (of the lean, the chest's; the hips' below; the rest the spine's)
constexpr float kGaitHipShare = 0.3f;    // (... the hips': the whole body tipped forward from the legs, as a runner leans)
constexpr float kGaitArmsWithChest = 0.75f;  // (running, how far the arms' swing turns with the leaning trunk; walking, less)

// The gait at `speed` (m/s over the ground) for a leg `leg` metres long; `run` 0 a walk .. 1 a run (how it looks;
// faster than a brisk walk reads as a run whatever's asked), `hurt` 0..1 (short quick steps).
Gait gait_at(float speed, float run, float leg, float hurt);
// How far a gait reads as a run (0..1) at that speed, asked `run`.
float gait_run_share(float speed, float run);
// How far it's a sprint (0..1): past the run's speed, for legs `leg` long (Milk, 2026-11-16: a sprint its own gait).
float gait_sprint_share(float speed, float leg);
// An arm's swing at stride `phase` (radians; the left foot lands at 0): `side` 0 left, 1 right. Its upper arm's turn
// forward from hanging (radians, + forward) and its elbow's bend (radians).
void arm_swing(const Gait& g, float phase, int side, float* swing, float* elbow);

}  // namespace rz
