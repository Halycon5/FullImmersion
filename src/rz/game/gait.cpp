// RZ Engine: how a sophont walks and runs (Milk, 2026-11-15: "less derpy and more realistic"): the gait's numbers
// and the arms' swing; see gait.h
#include "gait.h"

#include <algorithm>
#include <cmath>

namespace rz {

namespace {
float lerpf(float a, float b, float t) { return a + (b - a) * t; }
float clamp01(float x) { return std::min(1.0f, std::max(0.0f, x)); }
}  // namespace

namespace {
constexpr float kG = 9.81f;
// speed made dimensionless by the legs (v / sqrt(g leg)): bodies of any size switch gait at the same value of it, as
// animals do (a Froude number v^2 / g leg of 0.5 is about 0.71 here: people break into a run at about 2.0 m/s)
float leg_speed(float speed, float leg) { return std::max(0.0f, speed) / std::sqrt(kG * std::max(0.3f, leg)); }
float smooth01(float x) { x = clamp01(x); return x * x * (3 - 2 * x); }
}  // namespace

float gait_run_share(float speed, float run) {
    // (a run's mechanics, flight and a springing stance, when asked, or past the walk-run switch: Froude 0.35 to 0.6, for
    // the 0.9 m legs this is asked without; Milk, 2026-11-16: "Keep 2.9, show a jog")
    const float u = leg_speed(speed, 0.9f);
    return clamp01(std::max(run, smooth01((u - 0.59f) / (0.77f - 0.59f))));
}

float gait_sprint_share(float speed, float leg) {
    // (past the run's 6.1 m/s on 0.9 m legs: Milk, 2026-11-16, a sprint "its own gait")
    return smooth01((leg_speed(speed, leg) - 2.1f) / 0.6f);
}

Gait gait_at(float speed, float run, float leg, float hurt) {
    Gait g;
    const float v = std::max(0.0f, speed), u = leg_speed(v, leg), sim = std::sqrt(0.9f / std::max(0.3f, leg));
    const float r = clamp01(std::max(run, smooth01((u - 0.59f) / (0.77f - 0.59f))));
    const float q = gait_sprint_share(v, leg);
    // how hard a run's driven (0 a jog, at the run's slowest, to 1 a run, about 6 m/s on 0.9 m legs): a jog's the
    // same mechanics, flight and a springing stance, done easily: a longer time down, so less flight; the foot kept
    // low behind; the arms swung short from bent elbows; the trunk barely leaning (Milk, 2026-11-17: the jog "appears
    // a bit off", "reduce the energy of the animation")
    const float e = smooth01((u - 0.98f) / (1.9f - 0.98f));
    // the walk: steps of about 0.8 of a leg at 1.4 m/s (110 a minute), longer the faster ✎
    const float walk_step = leg * std::min(1.0f, 0.45f + 0.25f * v / sim);
    // the run: a runner's cadence barely rises with speed (about 165 steps a minute jogging to 178 at 6 m/s: runners'
    // 170-180), so the step grows with speed instead; a sprint quickens it again (✎ the slope); a longer-legged body steps
    // slower, as bodies alike in shape do
    const float run_rate = (2.75f + 0.07f * std::max(0.0f, v / sim - 3.0f) + 0.6f * q) * sim;
    const float run_step = v > 0.05f ? v / run_rate : leg * 0.5f;
    g.step = lerpf(walk_step, run_step, r) * (1.0f - 0.25f * clamp01(hurt));
    // (slow, the steps shorten rather than the pace dropping below 1.4 a second)
    if (v < 1.4f * g.step) g.step = std::max(0.05f, v / 1.4f);
    g.cadence = v / g.step;
    // a foot's time down: walking, 60% of a stride; running, a contact of a quarter second jogging to a sixth at 6 m/s
    // and a tenth sprinting (✎), as a share of the stride
    const float contact = lerpf(0.29f, std::clamp(0.33f - 0.025f * v / sim, 0.09f, 0.3f), e) / sim;
    const float run_stance = std::clamp(contact * g.cadence * 0.5f, 0.15f, 0.48f);
    g.stance = lerpf(0.6f, run_stance, r);
    g.lift = lerpf(0.12f, lerpf(0.22f, 0.40f, e), r);
    // the lean: a little walking, more running, as a Sophont (Milk, 2026-11-16: about 12-15 degrees at a steady run, the
    // big lean saved for speeding up); more sprinting. The trunk shows about two thirds of it (the hips take a share)
    g.lean = 0.08f + 0.04f * std::min(v, 2.0f) + r * (lerpf(0.02f, 0.12f, e) + 0.06f * clamp01((u - 0.98f) / 1.07f)) + 0.12f * q;
    g.hip_drop = 0.01f * r * r;  // (a walk not at all, a run a little: their legs nearly straight landing. G5)
    g.bounce = lerpf(0.012f, lerpf(0.07f, 0.075f, e), r);  // (the hips' own dip mid-stance, the run's the spring: G5)
    // the arms (✎): walking, swung about as far forward as back, the elbow soft; running, further forward, the elbow
    // held near a right angle
    // (running, the elbow driven well back, the hand by the hip, then up in front of the chest: Milk, 2026-11-16, "use
    // their arms properly")
    g.arm_fwd = lerpf(0.26f + 0.05f * std::min(v, 3.0f), lerpf(0.45f, 0.8f, e), r);
    g.arm_back = lerpf(0.22f + 0.045f * std::min(v, 3.0f), lerpf(0.5f, 1.0f, e), r);
    g.elbow = lerpf(0.25f, lerpf(1.45f, 1.3f, e), r);
    g.elbow_fwd = lerpf(0.3f, lerpf(0.25f, 0.5f, e), r);
    // (a beat behind walking; running, with the opposite leg, as a runner's arms keep its time: the arms' springs' own
    // trailing is led out in body_pose.cpp. Naka, 2026-11-16, the gait study's G3)
    g.arm_lag = lerpf(0.3f, -0.15f, r);
    return g;
}

void arm_swing(const Gait& g, float phase, int side, float* swing, float* elbow) {
    // the left foot lands at 0 (its leg forward): the left arm's back then, the right's forward; a beat behind
    const float c = (side == 0 ? -1.0f : 1.0f) * std::cos(phase - g.arm_lag);
    const float mid = 0.5f * (g.arm_fwd - g.arm_back), amp = 0.5f * (g.arm_fwd + g.arm_back);
    *swing = mid + amp * c;
    *elbow = g.elbow + g.elbow_fwd * 0.5f * (1.0f + c);
}

}  // namespace rz
