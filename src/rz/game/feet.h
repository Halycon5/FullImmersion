// RZ Engine: feet that stand where they're put (Milk, 2026-10-20: walking and running "in the spirit of Overgrowth",
// her favourite: "the walking always felt nice"). After David Rosen's way of animating Overgrowth's characters: few
// poses, everything else made from how the body is actually moving. Here, the feet:
// - Walking or running, each foot is down for part of each stride (it stands still on the ground where it landed,
//   so it never slides) and in the air for the rest, swung to where it'll land next: under its hip, half a step
//   ahead, on whatever's there (a stair, a slope).
// - Standing, the feet stay put. Turn, or get pushed, far enough and a foot steps back under you, one at a time.
// - A stride's foot rolls up onto its toes before it lifts (the heel first), swings up and through on an arc that's
//   highest early (running: the heel kicked up behind, then the knee driving it through), and lands heel first.
// - Nothing teleports (Milk, 2026-10-20: "alot of teleporting of feet when taking a stride"): a foot has a top speed,
//   like every bone in Overgrowth. If where it's meant to be ever jumps (a stair's edge, turning round mid-stride,
//   stopping), it trails behind and catches up on a spring instead.
// The legs then reach their feet (two-bone IK, knees forward), and the hips lower where they have to.
#pragma once
#include <functional>

#include "../asset/model.h"
#include "../core/math.h"

namespace rz {

// A model's legs, in metres (body space, at rest: x to its right, y up, -z ahead, its feet at y 0).
struct LegRig {
    bool ok = false;
    Vec3 hip[2];          // where each leg starts (0 left, 1 right)
    float thigh = 0.4f, shin = 0.4f;
    float ankle = 0.08f;  // how high the ankle is over the ground, standing
    float foot = 0.15f;   // from the ankle to the ball of the foot (where it rolls up onto its toes)
    float leg() const { return thigh + shin; }
};
LegRig leg_rig(const Model& m, float metres_per_unit);

// The ground's height under (x, z), near height y (what the feet stand on).
using GroundFn = std::function<float(float x, float z, float y)>;

struct FeetInput {
    Vec3 pos;            // the body (its feet's middle), in the world
    float yaw = 0;       // the way it faces (radians about +y; 0 looks down -z)
    Vec3 vel;            // how it's moving (world, m/s)
    float phase = 0;     // where in the stride it is (radians; a full turn is two steps, the left foot's first)
    float cycle = 1.5f;  // metres a full stride covers
    float stance = 0.5f; // the share of a stride each foot is down
    float lift = 0.08f;  // how high a swinging foot is lifted (m)
    float width = 1.0f;  // feet apart, as a share of the hips' width
    float hip_low = 0;   // how far the hips are lowered (crouching), m
    float run = 0;       // 0 walking .. 1 running (how the stride looks: a run kicks the heel up behind)
    bool moving = false; // walking or running (else standing)
    bool grounded = true;
    float dt = 0;
    float steep = 0;     // how steep the way ahead is (rise over run): stairs, a slope
    float tidy = 0;      // 0..1: standing, how readily a foot steps to where it'd stand (1: at the ready, set squarely)
};

class Feet {
public:
    void update(const LegRig& rig, const FeetInput& in, const GroundFn& ground);
    Vec3 at(int f) const { return foot_[f].shown; }        // where the foot is (world: the point under its ankle)
    float yaw(int f) const { return foot_[f].cur_yaw; }    // which way it points (world)
    float toe(int f) const { return foot_[f].cur_toe; }    // its toes up (+) or down (-), radians
    bool down(int f) const { return foot_[f].valid && !foot_[f].step && !foot_[f].phased; }
    // a foot in a stride's swing: how far through it (0..1), and where it'll land, from where you'll be then (world
    // axes). Down, or stepping: 0
    float swing(int f) const { return foot_[f].valid && foot_[f].phased ? foot_[f].q : 0.0f; }
    Vec3 landing(int f) const { return foot_[f].phased ? foot_[f].land_rel : Vec3{}; }
    // a foot that's down, late in a stride: how far it may roll up onto its toes (0..1), how far it has (radians), and
    // the ball of the foot it rolls on (world). The legs roll it further if they must, to reach it.
    float may_roll(int f) const { return down(f) ? foot_[f].may_roll : 0.0f; }
    float rolled(int f) const { return down(f) ? foot_[f].rolled : 0.0f; }
    Vec3 ball(int f) const { return foot_[f].ball; }
    float air(int f) const { return foot_[f].valid ? foot_[f].air : 0.0f; }  // 0 down .. 1 off the ground (quickly, either end of a swing)
    void reset() { foot_[0] = foot_[1] = Foot{}; }
    // 0..1: a foot that's down has been left further behind than a stride leaves one (setting off from standing, or
    // speeding up): hurry the stride along, so it steps rather than being dragged
    float hurry() const { return hurry_; }
    // a foot that came down in this update (Milk, 2026-10-22: footsteps "only when the foot actually settles down"):
    // landing from a stride's swing, or a step taken standing (`shuffled`: that, the softer kind); where it stands now
    // and which way it points
    bool planted(int f) const { return planted_[f]; }
    bool shuffled(int f) const { return shuffled_[f]; }
    Vec3 plant(int f) const { return foot_[f].plant; }
    float plant_yaw(int f) const { return foot_[f].plant_yaw; }

private:
    struct Foot {
        bool valid = false;
        Vec3 plant;            // where it stands
        float plant_yaw = 0;
        bool phased = false;   // in the air, in a stride
        bool step = false;     // in the air, stepping (standing still)
        Vec3 from, to;
        float from_yaw = 0, t = 0, dur = 0.2f;
        Vec3 cur;
        float cur_yaw = 0, cur_toe = 0;
        float from_toe = 0;   // its toes as it lifted (down: it pushed off them)
        float q = 0;          // how far through its swing
        float q0 = 0;         // (where through it it was picked up: turned round mid-swing)
        float back = 1;       // (the way its swing runs: -1 walking backwards)
        float may_roll = 0, rolled = 0;
        Vec3 land_rel;
        Vec3 ball;
        float from_air = 0;   // (a step that began mid-stride: already off it)
        float air = 0;        // how off the ground (0 at either end of a swing, 1 most of the way through)
        // where it's shown: where it's meant to be, plus what's left of a jump, easing out on a spring
        bool shown_ok = false;
        Vec3 shown, raw_prev, off, off_v;
    };
    // a foot's top speed: anything faster is left behind, then caught up (no teleports)
    static void settle(Foot& ft, float top_speed, float dt);
    Foot foot_[2];
    float hurry_ = 0;
    float way_yaw_ = 0, way_rate_ = 0;  // (the way you're going, and how fast it turns: radians a second, as yaw turns)
    bool have_way_ = false;
    bool planted_[2] = {false, false}, shuffled_[2] = {false, false};
};

}  // namespace rz
