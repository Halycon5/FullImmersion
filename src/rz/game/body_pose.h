// RZ Engine: your body's movement, made as you go (no animation files yet): a walk and a run that keep pace with
// your feet, crouching, sliding, the air, hands reaching for what they hold while you climb, and your head following
// your look. It speaks in humanoid bones (VRM's), so it fits any avatar; pose_model() puts it on one.
//
// In the spirit of Overgrowth (Milk, 2026-10-20: "i doooo love overgrowth... the walking always felt nice"): the feet
// stand where they land (game/feet.h) and the legs reach them; the stride's length and pace come from how fast you go
// and how long your legs are; the hips bob and sway over the foot that's down; the body leans into speeding up, slowing
// down and turning, on springs, so it overshoots a little and settles; a landing sinks into the knees and bounces back;
// the head stays level through all of it.
//
// And with weight, as Overgrowth's bodies have (Milk, 2026-10-20: "there are positions where the bones are meant to
// be... but the actual bones themselves are subject to physics, and can spring-joint behind the absolute position by a
// very small amount... giving every bone a bit of weight, and making a max-speed any bone could move at"): the hips,
// the knees and the feet's roll each follow where they're meant to be on a spring, with a top speed, so they trail a
// little and settle. The feet themselves stay tight: wherever they're put, the legs reach them.
#pragma once
#include <vector>

#include "../asset/model.h"
#include "../core/math.h"
#include "feet.h"

namespace rz {

// What the body is doing, each frame. "Body space": metres from your feet, x to your right, y up, -z ahead.
struct BodyState {
    float speed = 0;     // over the ground, m/s
    float forward = 1;   // the share of that which is ahead of you (-1: walking backwards)
    float run = 0;       // 0 walking .. 1 running (how the gait looks)
    bool on_ground = true;
    bool ducked = false;
    bool sliding = false;
    bool tuck = false;     // skating, crouched on the ground: tucked down on the knees, gliding (no walking, no bob)
    bool climbing = false;
    bool tablet = false;   // flying the drone: looking down at a tablet held in both hands
    int gun_hand = -1;     // a hand holding the gun out, aimed where you look (0 left, 1 right)
    bool two_hands = false;  // ... a gun that takes both: the other hand on its fore-end (Milk's list, Tweaks: "Two handed
                             // weapons should use a two handed animation")
    // the gun placed by its hold (game/holds.h; R19, Milk, 2026-10-27: "guns are still held at weird awkward angles, often
    // one-handed"): the hands reach these wrists (body space, as the body stands; carried with its hips) instead of
    // pointing along the look, the gun hand's to its grip, the other's (`two_hands`) to its fore-end
    bool gun_reach = false;
    Vec3 gun_wrist[2];
    // a hand holding a spear (the black staff; something swung) at the ready, its point ahead and up (Milk, 2026-10-24:
    // "Spear needs a stab animation"): `stab` 0..1 how far out it's driven (the arm straight out where you look, the
    // shoulder turned into it), `spear_draw` 0..1 how far it's drawn back over the shoulder to throw
    int spear_hand = -1;
    float stab = 0, spear_draw = 0;
    bool sweep = false;  // (the bug net: its `stab` a sweep across in front, low, instead of a jab: R19)
    int carry = 0;         // carrying a prop: in 0, 1 or 2 hands...
    int carry_hand = 1;    // ... (one: which)
    float rise = 0;      // vertical speed, m/s (up is positive)
    float look_pitch = 0;
    float look_yaw = 0;    // where you look, turned from where the body faces (radians, + to its left): seen from behind,
                           // the camera's free of the body, and the head, neck and chest turn toward it
    float height = 1.75f;  // metres (a taller body takes longer strides)
    bool holding[2] = {false, false};  // a hand (0 left, 1 right) holding on
    Vec3 hold_at[2];                   // where, in body space
    // hauling over a ledge (Overgrowth's ledge-mount: Milk, 2026-10-21): how far through (0..1; below 0, not), and where
    // the hands are planted on its top (body space)
    float mantle = -1;
    Vec3 mantle_hand[2];
    const Model* model = nullptr;  // (its body's shape: hanging arms aimed clear of its hips and thighs, so the arms'
                                   // springs carry them round smoothly)
    float lean_side = 0;   // -1..1: leaning out to its left (-) or right (+) from the hips, its head past a corner (an
                           // NPC peeking round one: Milk's dream, 2026-10-27)
    bool alert = false;    // something's about (a threat near, a noise heard): standing, at the ready, not at ease
    bool noise = false;    // a noise heard just now (this frame), from `noise_yaw` (radians from facing, + to its left): the
    float noise_yaw = 0;   // head turns to it a moment
    bool idle_free = true; // standing, free to glance about and fidget (not posed for the mirror)
    float hurt = 0;        // 0..1: how badly hurt (a labored gait: a limp, a hunch, short quick steps, arms held in)
    float limp = 0;        // 0..1: a leg hurt (that leg favoured: a short, light step onto it; nothing else of hurt's)
    int limp_side = 1;     // ... which (0 left, 1 right); hurt's limp favours it too
    // where the body is, for its feet to stand in the world (without these, its legs swing as before, feet unplanted)
    const LegRig* legs = nullptr;
    GroundFn ground;
    Vec3 pos;              // its feet's middle (world)
    float yaw = 0;         // the way it faces
    Vec3 vel;              // world, m/s
};

// The pose, in humanoid bones. Each bone is either turned (in body axes, carried by its parents' turns: identity is
// as it hangs at rest) or aimed (its length pointed along a direction, or at a point). Both bones of an arm aimed
// at one point reach it: the elbow bends when it's near, and the arm stretches when it's far.
struct BodyPose {
    Quat turn[kHumanBones];
    int aim[kHumanBones] = {};   // 0: turned; 1: along aim_dir; 2: at aim_point (body space, metres); 3: turned by
                                 // `turn` from its rest in body space, whatever its parents do (a foot kept level).
                                 // A leg's two bones at one point: the knee bends toward the upper leg's aim_dir
    Vec3 aim_dir[kHumanBones];
    Vec3 aim_point[kHumanBones];
    Vec3 hips_offset;            // metres, body axes
    bool feet_on_ground = true;  // move the whole body so the lower foot is where it was at rest
    bool stretch_arms = true;    // an arm reaching further than it's long stretches to it (the climbing's stretchy arms)
    bool hide_head = false;      // shrink the head (and neck) away: seeing out of it
    int hide_arm = -1;           // shrink an arm away from the shoulder (0 left, 1 right): lost (a fate's)
};

class BodyAnimator {
public:
    void update(const BodyState& s, float dt);
    const BodyPose& pose() const { return pose_; }
    float phase() const { return phase_; }
    float tablet() const { return tablet_; }  // 0..1: how far into holding the tablet
    const Feet& feet() const { return feet_; }  // (where they stand, and which came down this update: footsteps)

private:
    BodyPose pose_;
    float phase_ = 0;
    float walk_ = 0, run_ = 0, duck_ = 0, slide_ = 0, air_ = 0, fall_ = 0, climb_ = 0, tuck_ = 0;
    float hold_[2] = {0, 0};
    float tablet_ = 0;
    float pitch_ = 0;
    float hurt_ = 0, limp_ = 0, clock_ = 0;
    // (standing still: how much, and at the ready (a gun out, alert) rather than at ease; at ease, the weight on one leg
    // (`shift_`: -1 the left, 1 the right) and shifting to the other now and then; the idle's own clock and dice)
    float idle_ = 0, ready_ = 0, shift_ = 0, shift_v_ = 0, shift_to_ = -1, shift_in_ = 5, idle_t_ = 0;
    unsigned rng_ = 0x9e3779b9u;
    // (glances: where the head's turned, and to, of its own: yaw, pitch; how long it holds, and till the next. Fidgets:
    // which (-1 none), with which hand, how far through, and till the next)
    float glance_[2] = {0, 0}, glance_to_[2] = {0, 0}, glance_hold_ = 0, glance_in_ = 4;
    int fidget_ = -1, fidget_side_ = 1;
    float fidget_t_ = 0, fidget_in_ = 25;
    float stance_ = 0.6f;  // (the share of a stride each foot's down, as used: it lengthens only so fast, slowing)
    float legs_off_ = 0;  // (the hips and legs turned toward where you're going, from your facing: radians)
    float steep_ = 0;  // (how steep the way ahead is: stairs, a slope; shorter steps)
    // (the feet, and the springs: the lean and the landing)
    Feet feet_;
    Vec3 prev_vel_, acc_;
    Vec3 push_{};  // (speeding up and slowing down, smoothed slower than acc_: what the trunk leans into)
    float lean_ = 0, lean_v_ = 0, roll_ = 0, roll_v_ = 0;
    float land_ = 0, land_v_ = 0, last_rise_ = 0;
    float stumble_ = 0, stumble_side_ = 1;  // (a hard landing: off balance a moment, arms out, which way)
    bool was_air_ = false, was_moving_ = false;
    // (the weight: where the hips, the knees and the feet's roll are, trailing where they're meant to be)
    bool weight_ok_ = false;
    Vec3 hips_, hips_v_;
    // (the arms' weight: each bone's direction (body space) on a spring after where it's meant to point, swinging back
    // when you speed up, trailing when you turn; and the look, the head quick, the trunk slower)
    bool arms_ok_ = false;
    Vec3 arm_dir_[2][2], arm_v_[2][2];  // [side][upper, lower]
    float last_yaw_ = 0;
    float look_head_ = 0, look_trunk_ = 0, twist_ = 0, twist_v_ = 0, along_ = 1;
    Vec3 knee_[2], knee_v_[2];
    float toe_[2] = {0, 0}, toe_v_[2] = {0, 0};
};

// The model's nodes, posed: where each is in the model (its units), for a body `metres_per_unit` big. `eye`, if
// given, gets where its eyes are, posed (before a hidden head is shrunk away). Hanging arms are kept out from the hips
// and thighs (Model::side_clear), so they don't pass through them.
void pose_model(const Model& m, const BodyPose& pose, float metres_per_unit, std::vector<Mat4>* node_world, Vec3* eye = nullptr);
// A node and all that hangs from it shrunk to nothing where it starts (`node_world`: each node, posed): a head seen out
// of, an arm lost (an NPC's ragdoll's arm taken off too)
void shrink_from(const Model& m, int top, std::vector<Mat4>* node_world);
// What the GPU skins with: each joint's node, posed, times its inverse bind.
void joint_matrices(const Model& m, const std::vector<Mat4>& node_world, std::vector<Mat4>* out);

}  // namespace rz
