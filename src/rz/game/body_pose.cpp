#include "body_pose.h"

#include "gait.h"

#include <algorithm>
#include <cmath>

namespace rz {

namespace {


// a weight on a spring, following where it's meant to be: `hz` how quickly, `damp` 1 for no overshoot (less, a little
// bounce), and never faster than `top` (units a second). Stepped finely so it's steady at any frame rate.
template <class T>
void follow(T& x, T& v, const T& target, float hz, float damp, float top, float dt, float (*len)(const T&)) {
    const float w = 2 * kPi * hz;
    const int n = std::max(1, (int)std::ceil(dt * 240.0f));
    const float h = dt / n;
    for (int i = 0; i < n; i++) {
        v = v + ((target - x) * (w * w) - v * (2 * damp * w)) * h;
        const float sp = len(v);
        if (sp > top) v = v * (top / sp);
        x = x + v * h;
    }
}
constexpr float kHipsHz = 4.5f, kHipsDamp = 0.55f;  // (the hips' spring: they follow where they're meant to be on it)
constexpr float kLegsTurn = 1.0f;  // (how far the hips and legs turn from your facing toward where you're going: radians)
constexpr float kFidgetFor[4] = {3.2f, 1.9f, 2.4f, 2.2f};  // (a fidget's seconds: a stretch, a shoulder roll, a scratch, the hands ✎)
constexpr float kArmHz = 3.8f, kArmDamp = 0.72f;     // (a free upper arm's: below, "the arms' weight")
// how far (radians) a spring of `hz` and `damp` trails what it follows, driven round at `w_drive` radians a second: what
// a beat it keeps has to be led by, so it lands on the beat (Naka, 2026-11-16, the gait study)
float spring_lag(float w_drive, float hz, float damp) {
    const float r = w_drive / (2 * kPi * hz);
    return std::atan2(2 * damp * r, 1 - r * r);
}
float len_f(const float& f) { return std::fabs(f); }
float len_v(const Vec3& v) { return length(v); }
// A hanging arm's direction (body space), kept clear of the body: out to the side at least as far as it needs at its
// swing (Model::arm_out), and where that's a lot, a touch forward instead if it needs less there (a wide-hipped body's
// arms rest a little in front of its thighs); all of it hanging, fading out as the arm comes up level. sgn: -1 left.
Vec3 clear_of_body(const Model& m, Vec3 want, float sgn) {
    if (m.arm_out.empty()) return want;
    const Vec3 d = normalize(want);
    if (d.y > -0.2f) return want;
    const float th_now = std::asin(clampf(d.x * sgn, -1.0f, 1.0f));
    const float phi = std::atan2(-d.z, -d.y);
    const float best_phi = phi + clampf(1.5f * (m.arm_out_at(phi) - m.arm_out_at(phi + 0.3f)), 0.0f, 0.3f);
    const float hanging = smooth01((-d.y - 0.2f) / 0.4f);
    const float th = th_now + std::max(0.0f, m.arm_out_at(best_phi) - th_now) * hanging;
    const float ph = phi + (best_phi - phi) * hanging;
    if (th <= th_now + 1e-4f && ph == phi) return want;
    const float yz = std::cos(th);
    return Vec3{std::sin(th) * sgn, -yz * std::cos(ph), -yz * std::sin(ph)};
}

Quat rot_x(float a) { return axis_angle(Vec3{1, 0, 0}, a); }
Quat rot_y(float a) { return axis_angle(Vec3{0, 1, 0}, a); }
Vec3 turn_x(const Vec3& v, float a) { return rotate(rot_x(a), v); }

using B = HumanBone;

// each bone's next one down the limb (what "its length" points at)
int child_of(HumanBone b) {
    switch (b) {
        case B::LeftUpperArm: return (int)B::LeftLowerArm;
        case B::LeftLowerArm: return (int)B::LeftHand;
        case B::RightUpperArm: return (int)B::RightLowerArm;
        case B::RightLowerArm: return (int)B::RightHand;
        case B::LeftUpperLeg: return (int)B::LeftLowerLeg;
        case B::LeftLowerLeg: return (int)B::LeftFoot;
        case B::RightUpperLeg: return (int)B::RightLowerLeg;
        case B::RightLowerLeg: return (int)B::RightFoot;
        default: return -1;
    }
}

}  // namespace

// (a smooth hump: 0 before `a`, up to 1 halfway to `b`, back to 0 at `b`)
static float bump(float u, float a, float b) {
    if (u <= a || u >= b) return 0.0f;
    return std::sin(kPi * (u - a) / (b - a));
}

void BodyAnimator::update(const BodyState& s, float dt) {
    const bool grounded = s.on_ground && !s.climbing;
    // the blends, eased so nothing snaps
    // (tucked on skates: no walking at all, nor its bob: Milk, 2026-10-22)
    walk_ = approach(walk_, grounded && !s.sliding && !s.tuck ? clampf(s.speed / 2.2f, 0, 1) : 0, 8, dt);
    run_ = approach(run_, s.tuck ? 0.0f : s.run, 5, dt);
    duck_ = approach(duck_, grounded && s.ducked && !s.sliding && !s.tuck ? 1.0f : 0.0f, 12, dt);
    tuck_ = approach(tuck_, grounded && s.tuck ? 1.0f : 0.0f, 10, dt);
    slide_ = approach(slide_, s.sliding ? 1.0f : 0.0f, 10, dt);
    air_ = approach(air_, !s.on_ground && !s.climbing ? 1.0f : 0.0f, 9, dt);
    fall_ = approach(fall_, clampf(-s.rise / 12.0f, 0, 1), 4, dt);
    climb_ = approach(climb_, s.climbing ? 1.0f : 0.0f, 10, dt);
    for (int h = 0; h < 2; h++) hold_[h] = approach(hold_[h], s.holding[h] ? 1.0f : 0.0f, 16, dt);
    tablet_ = approach(tablet_, s.tablet && !s.climbing ? 1.0f : 0.0f, 8, dt);
    pitch_ = approach(pitch_, s.look_pitch, 14, dt);
    hurt_ = approach(hurt_, clampf(s.hurt, 0, 1), 2, dt);
    limp_ = approach(limp_, clampf(s.limp, 0, 1), 2, dt);
    clock_ += dt;
    if (clock_ > 1000) clock_ -= 1000;
    // standing still (Milk, 2026-11-17: the idle and the standing pose "a bit more alive"; her calls: at ease when safe and
    // unarmed, at the ready with a gun out or something about; calm, animal-alert). At ease, the weight on one leg, the
    // other knee soft, the hips and shoulders tilted opposite ways (contrapposto), shifting to the other leg every 8-15 s
    // (✎); breathing you can see; a slow sway, as a standing body never quite stops balancing
    const bool standing = grounded && !s.sliding && !s.tuck && !s.climbing && s.mantle < 0 && s.speed < 0.3f;
    idle_ = approach(idle_, standing ? 1.0f : 0.0f, standing ? 2.0f : 6.0f, dt);
    ready_ = approach(ready_, s.gun_hand >= 0 || s.spear_hand >= 0 || s.alert ? 1.0f : 0.0f, 4, dt);
    idle_t_ += dt;
    if (idle_t_ > 3600) idle_t_ -= 3600;
    if (standing) {
        shift_in_ -= dt;
        if (shift_in_ <= 0) {
            rng_ = rng_ * 1664525u + 1013904223u;
            shift_to_ = -shift_to_;
            shift_in_ = 8 + 7 * float(rng_ >> 8) / float(1u << 24);
        }
    } else {
        shift_in_ = std::max(shift_in_, 2.0f);  // (setting down again: a moment on whichever leg, before shifting)
    }
    {
        // (shifting over in about a second and a quarter, settling without a bounce: a critically damped spring ✎)
        const float wn = 2 * kPi * 0.8f, to = shift_to_ * (1 - ready_);
        shift_v_ += (wn * wn * (to - shift_) - 2 * wn * shift_v_) * std::min(dt, 0.05f);
        shift_ += shift_v_ * std::min(dt, 0.05f);
    }
    // glances: every so often, standing, the head turns to look about a moment and back (the eyes lead it: the ring
    // eyes' own gaze); a noise heard turns it to the noise, standing or not, as an animal's would (Milk's "calm,
    // animal-alert": ✎ at ease every 5-10 s, at the ready 3-6 s and not so far)
    auto dice = [this]() {
        rng_ = rng_ * 1664525u + 1013904223u;
        return float(rng_ >> 8) / float(1u << 24);
    };
    if (s.noise) {
        glance_to_[0] = clampf(s.noise_yaw, -1.3f, 1.3f), glance_to_[1] = 0.05f;
        glance_hold_ = 1.6f, glance_in_ = 3 + 3 * dice();
    } else if (glance_hold_ > 0) {
        glance_hold_ -= dt;
        if (glance_hold_ <= 0) glance_to_[0] = glance_to_[1] = 0;
    } else if (standing && s.idle_free && fidget_ < 0) {
        glance_in_ -= dt;
        if (glance_in_ <= 0) {
            glance_to_[0] = (0.35f + 0.55f * dice()) * (dice() < 0.5f ? -1.0f : 1.0f) * (1 - 0.4f * ready_);
            glance_to_[1] = -0.1f + 0.25f * dice();
            glance_hold_ = 0.7f + 1.1f * dice();
            glance_in_ = (5 + 5 * dice()) * (1 - ready_) + (3 + 3 * dice()) * ready_;
        }
    }
    // (eased, and no faster than a head turns of its own: ✎ 2 radians a second)
    for (int k = 0; k < 2; k++) glance_[k] += clampf((glance_to_[k] - glance_[k]) * clampf(7 * dt, 0.0f, 1.0f), -2.0f * dt, 2.0f * dt);
    // fidgets: at ease a while (✎ 20-40 s), now and then one of a few (Milk's list: a stretch, a shoulder roll, a
    // scratch behind an ear, a look at the hands), then still again; anything else (moving, a gun out) ends one
    const bool at_ease = standing && s.idle_free && ready_ < 0.3f && s.gun_hand < 0 && s.spear_hand < 0 && s.carry == 0 &&
                         !s.holding[0] && !s.holding[1] && hurt_ < 0.5f && s.tablet == false;
    if (fidget_ >= 0) {
        fidget_t_ += dt;
        if (fidget_t_ >= kFidgetFor[fidget_] || !at_ease) fidget_ = -1;
    } else if (at_ease) {
        fidget_in_ -= dt;
        if (fidget_in_ <= 0) {
            fidget_ = std::min(3, (int)(4 * dice()));
            fidget_side_ = dice() < 0.5f ? 0 : 1;
            fidget_t_ = 0;
            fidget_in_ = 20 + 20 * dice();
            glance_hold_ = 0, glance_to_[0] = glance_to_[1] = 0;
        }
    } else if (!standing) {
        fidget_in_ = std::max(fidget_in_, 12.0f);  // (setting down again: a while before one)
    }
    const float fk = fidget_ >= 0 ? smooth01(fidget_t_ / 0.6f) * smooth01((kFidgetFor[fidget_] - fidget_t_) / 0.7f) : 0.0f;
    const float fsx = fidget_side_ == 0 ? -1.0f : 1.0f;

    // the stride (a full cycle is two steps): its pace from how fast you go (quicker for shorter legs, and hurt), its
    // length what that pace leaves; each foot's share of it on the ground from what the legs can reach (a walk keeps a
    // foot down most of the time; a run is mostly in the air)
    const bool planted_legs = s.legs && s.legs->ok && s.ground;
    const float L = planted_legs ? s.legs->leg() : 0.5f * s.height;
    // (the gait's numbers: game/gait.h, Milk 2026-11-15: steps a leg can make, quicker rather than longer when fast;
    // the lean; the arms' swing)
    const Gait g = gait_at(s.speed, run_, L, hurt_);
    const float gait_run = gait_run_share(s.speed, run_);
    // (up or down stairs, or a steep slope: shorter, quicker steps, a stair's worth each, so a foot that's down isn't left
    // steps below or above you; Milk, 2026-11-16: "Stairs and quick turns still make the procedural legs go crazy". How
    // steep: the ground a leg ahead of you against under you ✎)
    float steep = 0;
    if (s.legs && s.legs->ok && s.ground && s.speed > 0.25f) {
        const Vec3 way = normalize(flat(s.vel));
        const float here = s.ground(s.pos.x, s.pos.z, s.pos.y + 0.3f * L);
        for (float k : {0.5f, 1.0f}) {
            const Vec3 at = s.pos + way * (k * L);
            steep = std::max(steep, std::fabs(s.ground(at.x, at.z, s.pos.y + 0.3f * L) - here) / (k * L));
        }
        steep = std::min(steep, 1.5f);
    }
    steep_ = approach(steep_, steep, 8, dt);
    // the legs go the way you're going, the trunk the way you face (the gait study's orientation warping, G7; Naka,
    // 2026-11-16): moving off to the side of your facing, the hips and legs turn toward where you're going, as far as a
    // trunk twists (about 57 degrees), and the spine and chest twist back, so a strafe or a diagonal doesn't step the
    // feet across each other. Backwards and back-diagonal, toward the way straight back instead. Going further off them
    // than that (a strafe straight to the side), the feet step wider apart, a sidestep. (In the gait sim, jogging on a
    // diagonal the feet were across each other a third of the time, walking one way and facing another; now never.
    // Strafing at a jog, 162 frames of 480; now about 12)
    float side_left = 0;  // (how far off the legs' way you're going, past what they turn: a sidestep)
    {
        float legs_to = 0;
        const float sp = length(flat(s.vel));
        if (grounded && !s.sliding && !s.tuck && !s.climbing && sp > 0.3f) {
            float d = std::remainder(std::atan2(-s.vel.x, -s.vel.z) - s.yaw, 2 * kPi);
            if (std::fabs(d) > 0.5f * kPi + 0.2f) d = std::remainder(d + kPi, 2 * kPi);  // (going backwards: from straight back)
            legs_to = clampf(d, -kLegsTurn, kLegsTurn) * smooth01((sp - 0.3f) / 0.7f);
            side_left = std::max(0.0f, std::fabs(d) - kLegsTurn) * smooth01((sp - 0.3f) / 0.7f);
        }
        legs_off_ += clampf((legs_to - legs_off_) * clampf(8 * dt, 0.0f, 1.0f), -5 * dt, 5 * dt);
    }
    const float cycle = std::max(2.0f * g.step / (1.0f + 1.6f * steep_), 0.4f * L);
    // (each foot down 62% of a walk's stride, so both are down between steps; 30% of a run's, so between its steps
    // you're in the air; never longer than the leg can sweep through)
    // (slowing from a run, a foot's time down lengthens toward a walk's over about half a second, not at once: it was
    // at once, and the foot behind you as you pulled up stayed down for a walk's share of the stride, left 10 cm out of
    // reach behind you. The gait study's G6, Naka, 2026-11-16)
    const float stance_to = clampf(std::min(g.stance, 0.95f * L / cycle), 0.25f, 0.62f);
    stance_ = stance_to < stance_ ? stance_to : stance_ + (stance_to - stance_) * clampf(dt / 0.6f, 0.0f, 1.0f);
    const float stance = stance_;
    const bool moving = grounded && !s.sliding && !s.tuck && s.speed > 0.25f;
    const float stride = cycle;  // (metres a cycle)
    if (moving && !was_moving_ && planted_legs) {
        // setting off: the stride starts with the foot that's furthest behind lifting
        const Vec3 way = normalize(flat(s.vel));
        const int back_foot = dot(feet_.at(0) - s.pos, way) < dot(feet_.at(1) - s.pos, way) ? 0 : 1;
        // (walking backwards, the stride runs the other way: a foot's swing starts at the far end of it)
        phase_ = 2 * kPi * ((s.forward < -0.3f ? 0.999f : stance) - (back_foot == 1 ? 0.5f : 0.0f));
        if (phase_ < 0) phase_ += 2 * kPi;
    }
    was_moving_ = moving;
    if (moving) {
        float dir = s.forward < -0.3f ? -1.0f : 1.0f;
        phase_ += dir * 2 * kPi * (s.speed / stride) * dt * (1 + 0.4f * (planted_legs ? feet_.hurry() : 0.0f));
        if (phase_ > 2 * kPi) phase_ -= 2 * kPi;
        if (phase_ < 0) phase_ += 2 * kPi;
    }
    // ---- the springs: leaning into speeding up and slowing down (forward and back) and into turns (sideways); a
    // landing sinking into the knees, then bouncing back
    if (dt > 1e-5f) {
        const Vec3 a = (flat(s.vel) - prev_vel_) / dt;
        acc_ += (a - acc_) * clampf(dt * 4.0f, 0.0f, 1.0f);  // (smoothed: the movement's 120 ticks make it come in steps)
        prev_vel_ = flat(s.vel);
        const Vec3 fwd = yaw_fwd(s.yaw), right = yaw_right(s.yaw);
        const float al = grounded ? dot(acc_, right) : 0.0f;
        // (the trunk leans into speeding up, and back against slowing down, on a slower measure of it than the hips' and
        // arms' push: the game's movement is at its speed in a tenth of a second, and a lean that short never showed.
        // Milk, 2026-11-16: about 12-15 degrees at a steady run, "the big lean saved for speeding up"; Naka, the gait
        // study's G4 ✎ how slow, how far)
        push_ += (a - push_) * clampf(dt * 1.8f, 0.0f, 1.0f);
        const float pf = grounded ? dot(push_, fwd) : 0.0f;
        const float lean_to = clampf(-pf * (0.03f + 0.02f * run_), -0.5f, 0.3f), roll_to = clampf(-al * 0.03f, -0.22f, 0.22f);
        // (these springs, and the landing's below, stepped no longer than a 60th of a second at a time, as the chest's twist
        // is: a quarter-second frame (headless, a hitch, a debug build on the stress plane) stepped them in one, and they ran
        // away to no number at all, the whole body with them (claude/life, the reset: 341 of your 342 joints))
        const int springs = std::max(1, (int)std::ceil(dt * 60.0f));
        const float sh = dt / (float)springs;
        for (int st = 0; st < springs; st++) {
            lean_v_ += ((lean_to - lean_) * 90.0f - lean_v_ * 11.0f) * sh;  // (a little under critically damped)
            lean_ += lean_v_ * sh;
            roll_v_ += ((roll_to - roll_) * 90.0f - roll_v_ * 11.0f) * sh;
            roll_ += roll_v_ * sh;
        }
        if (!grounded && !s.climbing) last_rise_ = s.rise;
        if (grounded && was_air_) {
            land_v_ -= std::min(14.0f, std::max(0.0f, -last_rise_)) * 0.11f;
            // a hard one (✎ over 7 m/s down): a stumble, thrown forward and to one side, arms out, a step or two
            // to catch yourself (the feet step under you on their own)
            if (-last_rise_ > 7.0f) {
                const float k = clampf((-last_rise_ - 7.0f) / 7.0f, 0.3f, 1.0f);
                stumble_ = std::max(stumble_, k);
                stumble_side_ = std::fmod(clock_ * 7.31f, 2.0f) < 1.0f ? -1.0f : 1.0f;
                lean_v_ -= 2.2f * k;
                roll_v_ += 1.6f * k * stumble_side_;
            }
        }
        // setting off into the air from the ground (a jump): the push-off, legs driving out from a crouch
        if (!s.on_ground && !s.climbing && !was_air_ && s.rise > 1.5f) {
            land_ = -0.1f * L;
            land_v_ = 1.6f;
        }
        stumble_ = std::max(0.0f, stumble_ - dt * 1.6f);
        was_air_ = !s.on_ground && !s.climbing;
        for (int st = 0; st < springs; st++) {
            land_v_ += (-land_ * 160.0f - land_v_ * 12.0f) * sh;
            land_ += land_v_ * sh;
            land_ = clampf(land_, -0.4f * L, 0.1f * L);
        }
    }

    BodyPose p;
    for (Quat& q : p.turn) q = Quat{};
    const float w = walk_, r = run_ * walk_, sn = std::sin(phase_), cs = std::cos(phase_);

    // ---- legs: a swing (forward is a turn about +x), a knee that bends as the leg comes through, a foot kept level.
    // (With the feet standing in the world, the legs reach them instead: below. The arms swing against these either
    // way: the left foot lands at the cycle's start.)
    float thigh[2], knee[2];
    const float amp = (0.42f + 0.33f * run_) * w;
    thigh[0] = amp * (planted_legs ? std::cos(phase_) : sn);
    thigh[1] = -thigh[0];
    knee[0] = -w * (0.10f + (0.75f + 0.6f * run_) * std::max(0.0f, cs));
    knee[1] = -w * (0.10f + (0.75f + 0.6f * run_) * std::max(0.0f, -cs));
    // hurt, or a leg hurt: a limp, that leg favoured (Claude's suggestion, Milk approved it, 2026-10-24: "favour the leg
    // actually hit instead, with a shorter, lighter step on that side, so you can see which leg you hit"; hurt all over
    // and no leg hit, the right ✎): it swings less and stays stiffer, the other carries on further, and the step onto it is
    // short (the hips dipping as it takes the weight, below)
    const int ls = s.limp_side == 0 ? 0 : 1, os = 1 - ls;
    const float hu = hurt_ * w, lg = std::max(hu, limp_ * w);
    thigh[ls] *= 1.0f - 0.45f * lg;
    knee[ls] *= 1.0f - 0.55f * lg;
    thigh[os] += 0.12f * lg * std::max(0.0f, os == 0 ? sn : -sn);
    for (int side = 0; side < 2; side++) {
        // crouching: down on bent knees
        thigh[side] += 1.55f * duck_;
        knee[side] += -2.45f * duck_;
        // sliding: legs out ahead
        thigh[side] = thigh[side] * (1 - slide_) + slide_ * (side == 0 ? 1.45f : 1.25f);
        knee[side] = knee[side] * (1 - slide_) + slide_ * (side == 0 ? -0.25f : -0.55f);
        // tucked: down on the knees, the shins back along the ground
        thigh[side] = thigh[side] * (1 - tuck_) + tuck_ * 0.35f;
        knee[side] = knee[side] * (1 - tuck_) + tuck_ * -1.75f;
        // the air: knees up a little, one more than the other; hanging on: legs loose beneath
        thigh[side] += air_ * (side == 0 ? 0.8f : 0.3f) * (1 - 0.6f * fall_) + climb_ * 0.3f;
        knee[side] += air_ * (side == 0 ? -1.3f : -0.7f) * (1 - 0.5f * fall_) - climb_ * 0.6f;
        // hauling over a ledge: the leading knee (the right) comes up onto it, the other follows it over
        if (s.mantle >= 0) {
            const float lead = bump(s.mantle, 0.3f, 0.92f), follow_up = bump(s.mantle, 0.55f, 1.0f);
            thigh[side] += side == 1 ? 1.4f * lead : 0.6f * follow_up;
            knee[side] -= side == 1 ? 1.9f * lead : 0.9f * follow_up;
        }
    }
    p.turn[(int)B::LeftUpperLeg] = rot_x(thigh[0]);
    p.turn[(int)B::RightUpperLeg] = rot_x(thigh[1]);
    p.turn[(int)B::LeftLowerLeg] = rot_x(knee[0]);
    p.turn[(int)B::RightLowerLeg] = rot_x(knee[1]);
    p.turn[(int)B::LeftFoot] = rot_x(-(thigh[0] + knee[0]) * 0.75f);
    p.turn[(int)B::RightFoot] = rot_x(-(thigh[1] + knee[1]) * 0.75f);

    // ---- planted: each foot where it stands in the world (or, in the air, sliding or hanging on, where those put it,
    // relative to its hip), the legs reaching them, the hips lowered where they must be
    Vec3 hips{0, 0, 0};
    if (planted_legs) {
        const LegRig& lr = *s.legs;
        const Quat qy = axis_angle(Vec3{0, 1, 0}, s.yaw), to_body = conj(qy);
        FeetInput fi;
        fi.pos = s.pos;
        fi.yaw = s.yaw + legs_off_;
        fi.vel = s.vel;
        fi.phase = phase_;
        fi.cycle = stride;
        fi.stance = stance;
        fi.lift = L * g.lift * (1 - 0.5f * duck_);  // (a run's foot higher, its heel up behind: game/gait.h)
        fi.run = gait_run;
        fi.width = (1.0f + 0.3f * duck_) * (1.0f + 3.0f * std::sin(side_left));
        fi.width *= 1.0f + 0.6f * ready_;  // (at the ready, the feet apart: ✎ about shoulders' width)
        fi.tidy = idle_ * ready_;
        fi.hip_low = duck_ * 0.36f * L;
        fi.moving = moving;
        fi.grounded = grounded && !s.sliding && !s.tuck;
        fi.dt = dt;
        fi.steep = steep_;
        feet_.update(lr, fi, s.ground);
        // the blend: standing (on the feet), the air, a slide, hanging on
        const float wa = air_ * (1 - climb_), ws = slide_ * (1 - air_), wc = climb_, wt = tuck_ * (1 - air_) * (1 - slide_);
        const float wg = std::max(0.0f, 1.0f - wa - ws - wc - wt), sum = std::max(1e-4f, wg + wa + ws + wc + wt);
        // (tucked: kneeling, the hips down to a thigh's height over the knees)
        const float hip_y = 0.5f * (lr.hip[0].y + lr.hip[1].y);
        const float tuck_drop = std::max(0.0f, hip_y - (0.92f * lr.thigh + 0.04f * L));
        // (the hips' own dip is mid-stance, walking or running: running, the leg's spring is most compressed there;
        // walking, the stance knee's a little bent there, lowering the top of the vault over it, while the reach of the
        // legs already brings the hips down as a foot lands. Walking, it used to dip as a foot lands too, on top of that:
        // a 10 cm bob. Naka, 2026-11-16, the gait study's G5)
        const float phase_off = kPi * stance;
        float foot_rels[2] = {0, 0};
        for (int f = 0; f < 2; f++) {
            const Vec3 hp = lr.hip[f];
            const float sx = f == 0 ? -1.0f : 1.0f;
            const Vec3 ground_t = fi.grounded ? rotate(to_body, feet_.at(f) - s.pos) + Vec3{0, lr.ankle, 0} : Vec3{hp.x, lr.ankle, hp.z};
            // the air: one knee up, the other leg hanging, straighter the faster you fall
            const Vec3 air_t = f == 0 ? hp + Vec3{0, -L * (0.6f + 0.3f * fall_), -L * (0.35f - 0.3f * fall_)} : hp + Vec3{0.03f * sx, -L * (0.86f + 0.1f * fall_), L * 0.08f};
            // sliding: the leading leg out ahead along the ground, the other folded under
            const Vec3 slide_t = f == 0 ? Vec3{hp.x, lr.ankle, hp.z - L * 0.95f} : Vec3{hp.x * 1.2f, lr.ankle + 0.05f * L, hp.z - L * 0.3f};
            // hanging on: legs loose beneath
            Vec3 climb_t = hp + Vec3{0.08f * sx * L, -L * 0.92f, L * 0.06f};
            if (s.mantle >= 0) {
                // (hauling over: the right knee up and forward onto the ledge, the left following it over)
                const float up_k = f == 1 ? bump(s.mantle, 0.3f, 0.92f) : 0.55f * bump(s.mantle, 0.55f, 1.0f);
                climb_t = hp + Vec3{0.06f * sx * L, -L * (0.92f - 0.62f * up_k), L * (0.06f - 0.6f * up_k)};
            }
            // tucked: each knee under its hip, a little ahead, the shin back along the ground behind it
            const Vec3 tuck_t{hp.x * 1.1f, std::max(0.02f, lr.ankle * 0.55f), hp.z - 0.08f * lr.thigh + 0.97f * lr.shin};
            const Vec3 t = (ground_t * wg + air_t * wa + slide_t * ws + climb_t * wc + tuck_t * wt) / sum;
            const B ul = f == 0 ? B::LeftUpperLeg : B::RightUpperLeg, ll = f == 0 ? B::LeftLowerLeg : B::RightLowerLeg;
            const B ft = f == 0 ? B::LeftFoot : B::RightFoot;
            p.aim[(int)ul] = p.aim[(int)ll] = 2;
            p.aim_point[(int)ul] = p.aim_point[(int)ll] = t;
            // knees forward, the way the foot points (a little out)
            const float foot_rel = wg * std::remainder(feet_.yaw(f) - s.yaw, 2 * kPi) / sum;
            // (and leaning into a turn with the body, a little: the knees go with it)
            Vec3 knee_to = normalize(rotate(rot_y(foot_rel), normalize(Vec3{0.12f * sx, 0, -1})) + Vec3{-0.5f * roll_, 0, 0});
            knee_to = normalize(lerp(knee_to, normalize(Vec3{0.1f * sx, -0.75f, -0.65f}), wt / sum));  // (tucked: down onto the ground)
            if (!weight_ok_) knee_[f] = knee_to, knee_v_[f] = Vec3{};
            follow(knee_[f], knee_v_[f], knee_to, 3.0f, 0.7f, 6.0f, dt, len_v);
            p.aim_dir[(int)ul] = unit_or(knee_[f], knee_to, 1e-3f);
            // the foot: level, turned the way it points; rolling heel to toe in a stride; pointed in the air
            const float toe_to = (feet_.toe(f) * wg - 0.45f * wa + 0.7f * ws - 0.9f * wt) / sum;
            if (!weight_ok_) toe_[f] = toe_to, toe_v_[f] = 0;
            follow(toe_[f], toe_v_[f], toe_to, 7.0f, 0.8f, 14.0f, dt, len_f);
            p.aim[(int)ft] = 3;
            p.turn[(int)ft] = rot_y(foot_rel) * rot_x(toe_[f]);
            foot_rels[f] = foot_rel;
        }
        // a foot late in its time down, behind you, rolls up onto its toes as far as it must for the leg to reach it
        // (the heel peeling up, the leg straight behind: pushing off), before the hips need come down to it
        auto rolled_to = [&](int f, float th) {
            const Vec3 ball = rotate(to_body, feet_.ball(f) - s.pos), ahead = rotate(rot_y(foot_rels[f]), Vec3{0, 0, -1});
            return ball - ahead * (lr.foot * std::cos(th)) + Vec3{0, lr.foot * std::sin(th) + lr.ankle, 0};
        };
        float roll_most[2];
        for (int f = 0; f < 2; f++) roll_most[f] = std::max(feet_.rolled(f), 1.15f * feet_.may_roll(f) * wg / sum);
        // the hips: down into a crouch, a slide or a landing; bobbing and swaying over the foot that's down (a run's
        // highest between its steps, in the air)
        // (the hips follow all this on a spring, below, which trails a bob as quick as a run's by a good part of a step:
        // the bob's led by that much, so they bottom out where they're meant to, not at a run's toe-off. Naka, 2026-11-16,
        // the gait study's G0 measure: they bottomed at 0.7-0.85 of a foot's time down, not mid-stance)
        const float w_step = 2 * kPi * s.speed / std::max(stride, 0.1f);  // (the stride's, radians a second)
        const float lag2 = moving ? spring_lag(2 * w_step, kHipsHz, kHipsDamp) : 0.0f, lag1 = moving ? spring_lag(w_step, kHipsHz, kHipsDamp) : 0.0f;
        // (walking, that dip's slight: a walk's stance leg is nearly straight, the knee bent 10-20 degrees at most, so the
        // hips are highest over it. Naka, 2026-11-16, the gait study's G5: it was 3.5% of the leg, and the walk's knees bent
        // 26-54 degrees all through its time down, a crouch. Running, it's the spring: from nearly straight as a foot
        // lands, to the knee bent about 45 degrees mid-stance, straightening again to push off; it sat 7% of the leg lower
        // as well, and ran on knees bent 36-65 degrees. How deep: game/gait.cpp's bounce)
        const float bob = g.bounce * L * w * (0.5f + 0.5f * std::cos(2 * (phase_ - phase_off) + lag2));
        const float dip = 0.05f * L * lg * std::max(0.0f, (ls == 1 ? -1.0f : 1.0f) * std::cos(phase_ - phase_off + lag1));  // (onto the bad leg)
        hips.y = (-duck_ * 0.36f * L - g.hip_drop * w * L - bob - dip + land_ - tuck_drop * wt / sum) * (1 - wa) - slide_ * 0.42f * L;
        hips.x = -0.04f * L * w * std::cos(phase_ - phase_off + lag1) * (1 - gait_run * 0.5f);
        {
            // (standing: over the leg that has the weight, the hips a little down so it's straight but never locked; at
            // the ready, lower on soft knees; and the sway, a centimetre or so, slow and never quite repeating ✎)
            const float ease = idle_ * (1 - ready_), set = idle_ * ready_;
            const float sway_x = std::sin(0.71f * idle_t_) + 0.6f * std::sin(1.63f * idle_t_ + 1.0f);
            const float sway_z = std::sin(0.53f * idle_t_ + 2.0f) + 0.5f * std::sin(1.27f * idle_t_);
            hips.x += 0.038f * L * shift_ * ease + 0.004f * L * sway_x * idle_;
            hips.z += 0.004f * L * sway_z * idle_;
            hips.y -= 0.012f * L * ease + 0.035f * L * set;
        }
        // (speeding up, they're left a touch behind; slowing, they carry on a touch: they've weight)
        const Vec3 fwd = yaw_fwd(s.yaw);
        hips.z = clampf(dot(acc_, fwd) * 0.004f, -0.05f, 0.05f) * L * (1 - wa);
        // and lower still if a foot that's down is out of reach (a stair down, a long stride): the legs can just reach.
        // (A foot in the air doesn't pull you down to it: the leg reaches toward it as far as it goes, below.)
        float swing_k[2];
        for (int f = 0; f < 2; f++) swing_k[f] = feet_.air(f) * wg / sum;
        // (where a swinging foot will land, too, as it comes down to it: the hips are already low enough to reach it
        // when it does, rather than dropping as it lands)
        Vec3 land_t[2];
        float land_k[2];
        for (int f = 0; f < 2; f++) {
            land_t[f] = rotate(to_body, feet_.landing(f)) + Vec3{0, lr.ankle, 0};
            if (s.forward < -0.3f) land_t[f] += Vec3{0, lr.foot * std::sin(0.9f), -lr.foot * (1 - std::cos(0.9f))};  // (backwards: onto its toes)
            land_k[f] = feet_.swing(f) > 0 ? smooth01((feet_.swing(f) - 0.5f) / 0.5f) * wg / sum : 0.0f;
        }
        auto reach_drop = [&](const Vec3& hp, const Vec3& t, float reach) {
            const float dxz = std::sqrt((t.x - hp.x) * (t.x - hp.x) + (t.z - hp.z) * (t.z - hp.z));
            return hp.y - (t.y + std::sqrt(std::max(0.0f, reach * reach - dxz * dxz)));
        };
        // (`ahead`: where they're meant to be, looking ahead to where a swinging foot will land; else the least they
        // must come down, now, for a foot that's down: one rolling up onto its toes reaches as far as it can, then
        // lets go of the ground a touch sooner rather than pulling you down to it)
        auto drop_for = [&](const Vec3& h, float reach, bool ahead) {
            float drop = 0;
            for (int f = 0; f < 2; f++) {
                const Vec3 hp = lr.hip[f] + h;
                if (feet_.swing(f) > 0) {
                    if (ahead && land_k[f] > 0) drop = std::max(drop, reach_drop(hp, land_t[f], reach) * land_k[f]);
                } else if (feet_.may_roll(f) > 0) {
                    drop = std::max(drop, reach_drop(hp, rolled_to(f, roll_most[f]), reach) * (ahead ? 1.0f : 1.0f - feet_.may_roll(f)));
                } else {
                    drop = std::max(drop, reach_drop(hp, p.aim_point[(int)(f == 0 ? B::LeftUpperLeg : B::RightUpperLeg)], reach) * (1 - swing_k[f]));
                }
            }
            return std::min(drop, 0.45f * L);
        };
        // (as far as a leg nearly straight reaches. G5: it was 96% of the leg, and a leg that reaches 96% is bent about 30
        // degrees: standing, walking and landing each running step on bent knees)
        hips.y -= drop_for(hips, (0.99f - 0.005f * gait_run) * L, true);
        // all of that's where they're meant to be; they follow it with weight (a little behind, a little bounce, and
        // no faster than a body's hips go), but never so far behind that a foot's out of reach: those stay tight
        if (!weight_ok_) hips_ = hips, hips_v_ = Vec3{};
        follow(hips_, hips_v_, hips, kHipsHz, kHipsDamp, 2.2f * L, dt, len_v);
        hips = hips_;
        const float still = drop_for(hips, 0.995f * L, false);
        hips.y -= still;
        hips_.y -= still;
        for (int f = 0; f < 2; f++) {
            if (feet_.may_roll(f) <= 0) continue;
            const B ul = f == 0 ? B::LeftUpperLeg : B::RightUpperLeg, ll = f == 0 ? B::LeftLowerLeg : B::RightLowerLeg;
            const Vec3 hp = lr.hip[f] + hips;
            const float th0 = feet_.rolled(f), most = 0.985f * L;
            if (length(rolled_to(f, th0) - hp) <= most || roll_most[f] <= th0) continue;
            float lo = th0, hi = roll_most[f];
            for (int i = 0; i < 14; i++) {
                const float mid = 0.5f * (lo + hi);
                (length(rolled_to(f, mid) - hp) > most ? lo : hi) = mid;
            }
            p.aim_point[(int)ul] = p.aim_point[(int)ll] = rolled_to(f, hi);
            p.turn[(int)(f == 0 ? B::LeftFoot : B::RightFoot)] = rot_y(foot_rels[f]) * rot_x(toe_[f] - (hi - th0));
        }
        for (int f = 0; f < 2; f++) {
            if (swing_k[f] <= 0) continue;
            const B ul = f == 0 ? B::LeftUpperLeg : B::RightUpperLeg, ll = f == 0 ? B::LeftLowerLeg : B::RightLowerLeg;
            const Vec3 hp = lr.hip[f] + hips, v = p.aim_point[(int)ul] - hp;
            const float d = length(v), most = 0.97f * L;
            if (d <= most) continue;
            p.aim_point[(int)ul] = p.aim_point[(int)ll] = hp + v * ((most + (d - most) * (1 - swing_k[f])) / d);
        }
        weight_ok_ = true;
    } else {
        weight_ok_ = false;
    }

    // ---- the trunk: a lean into a run or a crouch, back into a slide; hips and chest twisting against each other
    // (hurt: hunched over, the hips dipping toward the bad leg as it takes the weight, breathing hard)
    const float breath = std::sin(clock_ * 2 * kPi * (0.35f + 0.5f * hurt_));
    const float twist = planted_legs ? std::cos(phase_) : sn;
    // (Milk, 2026-10-20: "Spine is extremely rigid": now it gives. The hips and chest twist against each other more,
    // the chest swaying over each step and trailing when the body turns fast, breathing even at rest)
    // (at ease: the hip over the leg with the weight up, the other down, the shoulders the other way, the head level)
    const float hip_tilt = 0.075f * shift_ * idle_ * (1 - ready_);  // ✎
    p.turn[(int)B::Hips] = rot_y(0.09f * twist * w + legs_off_) * axis_angle(Vec3{0, 0, 1}, -0.07f * hu * std::max(0.0f, -twist) + roll_ * 0.4f + hip_tilt) *
                           rot_x(-kGaitHipShare * g.lean * w);  // (the whole body tipped forward a little: the legs reach the feet)
    const float lean = lean_ + land_ / std::max(0.1f, L) * 0.5f;  // (a landing bends you forward too)
    const float calm = 1 - std::max(hurt_, r);
    // (standing, a breath you can see: about 14 a minute at ease, a little quicker at the ready ✎)
    const float breath_in = std::sin(clock_ * 2 * kPi * (0.25f + 0.25f * r)) * (0.012f * calm + 0.02f * r) +
                            std::sin(idle_t_ * 2 * kPi * (0.23f + 0.05f * ready_)) * 0.022f * idle_;
    const float sway = (planted_legs ? std::sin(phase_) : cs) * 0.035f * w * (1 - duck_) * (1 - slide_);  // (over the foot that's down)
    const float bob = std::cos(2 * phase_) * 0.02f * w * (1 + run_);                                     // (each step's drop, taken up)
    // the look, shared out: the head and neck quickly, the chest and spine slower and less (✎ the shares and the limit)
    // Seen from in front (the camera looking back at you), the head looks at the camera, not along its look: the look
    // turned round (Milk, 2026-10-20: "Some modern games have it so that it's sorta inverted when you look behind so you
    // can get a good look at your face and it interpolates properly"). In between, side on, it passes through straight
    // ahead, so it never flips from one shoulder to the other; up and down turn round with it
    const float rel = std::remainder(s.look_yaw, 2.0f * kPi);
    along_ = approach(along_, smooth01((std::cos(rel) + 0.6f) / 1.2f), 6, dt);  // (1: the camera behind you; 0: in front)
    const float toward_camera = rel - (rel >= 0 ? kPi : -kPi);
    const float look_yaw_to = clampf(rel * along_ + toward_camera * (1 - along_), -1.45f, 1.45f) * (1 - tablet_);
    // (and no faster than a head turns: ✎ 2.5 radians a second, the trunk slower)
    look_head_ += clampf((look_yaw_to - look_head_) * clampf(12 * dt, 0.0f, 1.0f), -2.5f * dt, 2.5f * dt);
    look_trunk_ += clampf((look_yaw_to - look_trunk_) * clampf(4 * dt, 0.0f, 1.0f), -1.2f * dt, 1.2f * dt);
    float look = clampf(pitch_ * (2 * along_ - 1), -1.2f, 1.2f) * (1 - tablet_) - 0.75f * tablet_;  // (at a tablet: looking down at it)
    look += 0.18f * hurt_;  // (hurt: the head lifted against the hunch, so the look stays about level)
    look -= 0.7f * lean;    // (and against a lean: the head stays level)

    look += 0.75f * tuck_;  // (tucked, leaning well forward: the head up, looking where you go)
    // (hauling over: bent forward over the ledge as the arms push, upright again stepping onto it)
    const float over = s.mantle >= 0 ? std::sin(kPi * clampf(s.mantle, 0.0f, 1.0f)) : 0.0f;
    look += 0.5f * over;  // (the head stays up, looking where it's going)
    // (fidgeting: stretching, the head back; looking at the hands, down; and a glance's own up and down)
    look += fk * (fidget_ == 0 ? 0.25f : fidget_ == 3 ? -0.45f : 0.0f);
    const float arch = fk * (fidget_ == 0 ? 0.14f : 0.0f);  // (a stretch's arch, back ✎)
    const float roll_t = fidget_ == 1 ? 2 * kPi * fidget_t_ / 0.95f : 0.0f;  // (a shoulder roll: twice round ✎)
    const float shoulders_x = fidget_ == 1 ? 0.07f * fk * std::sin(roll_t) : 0.0f, shoulders_z = fidget_ == 1 ? 0.05f * fk * std::cos(roll_t) : 0.0f;
    const float head_tilt = fk * (fidget_ == 2 ? -0.17f * fsx : fidget_ == 1 ? 0.12f * std::sin(0.5f * roll_t) : 0.0f);  // (to the scratching hand; a neck stretched)
    p.turn[(int)B::Spine] = rot_x(-0.55f * over) * rot_y(0.12f * look_trunk_ - 0.55f * legs_off_) *
                            rot_x(-(1 - kGaitChestShare - kGaitHipShare) * g.lean * w - 0.42f * duck_ - 0.62f * tuck_ + 0.35f * slide_ + 0.1f * air_ * fall_ - 0.22f * hurt_ * (1 - slide_) -
                                  0.025f * hurt_ * breath + lean + bob - 0.07f * idle_ * ready_ + arch) *
                            axis_angle(Vec3{0, 0, 1}, roll_ * 0.6f - sway - 0.32f * s.lean_side - 1.4f * hip_tilt);  // (peeking round a corner ✎)
    p.turn[(int)B::Chest] = rot_y(-0.14f * twist * w + 0.18f * look_trunk_ + twist_ - 0.45f * legs_off_) *
                            rot_x(-kGaitChestShare * g.lean * w - 0.06f * hurt_ - 0.02f * hurt_ * breath + breath_in + 0.12f * look + 0.6f * arch + shoulders_x) *
                            axis_angle(Vec3{0, 0, 1}, 0.6f * sway - 0.18f * s.lean_side + shoulders_z) * rot_y(0.1f * glance_[0]);
    // (the gait's lean is the trunk's: the neck and head tip back against most of it, so the gaze stays about level)
    const float head_up = 0.42f * g.lean * w;
    p.turn[(int)B::Neck] = rot_y(0.3f * look_head_ + 0.35f * glance_[0]) * rot_x(look * 0.3f + head_up + 0.4f * glance_[1]) *
                           axis_angle(Vec3{0, 0, 1}, 0.4f * hip_tilt + 0.5f * head_tilt);
    p.turn[(int)B::Head] = rot_y(0.4f * look_head_ + 0.55f * glance_[0] + fk * (fidget_ == 3 ? 0.15f * fsx : 0.0f)) *
                           rot_x(look * 0.33f + head_up + 0.6f * glance_[1]) * axis_angle(Vec3{0, 0, 1}, 0.5f * head_tilt);
    if (s.spear_hand >= 0 && s.stab > 0) {
        // a stab: the shoulder of the stabbing arm turned into it, the chest leaning after it (✎), the head staying on
        const float k = clampf(s.stab, 0.0f, 1.0f), sx = s.spear_hand == 0 ? -1.0f : 1.0f;
        p.turn[(int)B::Chest] = rot_y(0.42f * k * sx) * rot_x(-0.16f * k) * p.turn[(int)B::Chest];
        p.turn[(int)B::Head] = rot_y(-0.3f * k * sx) * p.turn[(int)B::Head];
    }

    // ---- arms: hanging, swung against the legs; bent at the elbow in a run; out for balance in the air
    for (int side = 0; side < 2; side++) {
        const float sx = side == 0 ? -1.0f : 1.0f;  // (the left arm is on -x)
        // (Milk, 2026-10-20: "Arms are rigid and a bit far out with little interpolation or natural weightyness": they
        // hang closer now (pose_model still keeps them clear of the hips), the elbow softer and bending more as the arm
        // comes forward, and every free arm is on a spring, below)
        Vec3 hang = normalize(Vec3{0.11f * sx, -1, 0.03f});
        // (the gait's swing, a smooth curve a beat behind the opposite leg: game/gait.h; Milk, 2026-11-15: the arms
        // "nearly teleport front and back")
        float swing = 0, bend = 0;
        // (led by what its spring, below, will trail it by: G0 measured the arms a quarter of a stride behind the legs)
        const float arm_lead = moving ? spring_lag(2 * kPi * s.speed / std::max(stride, 0.1f), kArmHz, kArmDamp) : 0.0f;
        arm_swing(g, (planted_legs ? phase_ : phase_ - 0.5f * kPi) + arm_lead, side, &swing, &bend);
        swing *= w * (1 - duck_) * (1 - slide_) * (1 - 0.6f * hurt_);
        // (setting off, the arms left behind a moment, as weight is; pulling up, thrown forward ✎)
        swing -= clampf(dot(acc_, yaw_fwd(s.yaw)) * 0.03f, -0.3f, 0.3f) * (1 - duck_) * (1 - slide_);
        float elbow = 0.18f + (bend - 0.18f) * w + 0.6f * duck_ + 0.5f * hurt_ * (side == 1 ? 1.4f : 0.6f);  // (one held in close)
        // (the swing turned with the trunk as it leans: a runner's arms pump along the leaning chest, so the elbow drives
        // back past the hip; walking, mostly hanging as they would)
        const float with_trunk = -g.lean * w * kGaitArmsWithChest * (0.35f + 0.65f * gait_run) * (1 - duck_) * (1 - slide_);
        Vec3 up_dir = turn_x(hang, swing + with_trunk), low_dir = turn_x(hang, swing + elbow + with_trunk);
        up_dir = normalize(up_dir + Vec3{-0.06f * sx * std::max(0.0f, swing), 0, 0});  // (swinging forward, a little across the body)
        if (s.model) {  // (clear of the body before the springs, so they carry the arm round it)
            up_dir = normalize(clear_of_body(*s.model, up_dir, sx));
            low_dir = normalize(clear_of_body(*s.model, low_dir, sx));
        }
        // the air: arms up and out, more the faster you fall
        Vec3 flail = normalize(Vec3{0.7f * sx, -0.1f + 0.8f * fall_, -0.15f});
        up_dir = normalize(lerp(up_dir, flail, air_ * (0.2f + 0.6f * fall_)));
        low_dir = normalize(lerp(low_dir, normalize(flail + Vec3{0, 0.4f, -0.4f}), air_ * (0.2f + 0.6f * fall_)));
        // stumbling: arms thrown out to catch your balance
        const Vec3 catch_dir = normalize(Vec3{0.8f * sx, 0.15f, -0.45f});
        up_dir = normalize(lerp(up_dir, catch_dir, 0.8f * stumble_));
        low_dir = normalize(lerp(low_dir, normalize(catch_dir + Vec3{0, 0.3f, -0.2f}), 0.8f * stumble_));
        // sliding: one hand trailing down to the ground, the other out ahead
        Vec3 slide_up = side == 0 ? normalize(Vec3{-0.45f, -0.85f, 0.25f}) : normalize(Vec3{0.55f, -0.25f, -0.8f});
        up_dir = normalize(lerp(up_dir, slide_up, slide_));
        low_dir = normalize(lerp(low_dir, slide_up, slide_));
        // climbing with a free hand: ready at your side (Milk, 2026-10-21: "it should sit ready at your side, like it's
        // ready, rather than just sticking straight up"): the upper arm down and a little out, the forearm up and forward,
        // the hand at the chest's height, out to the side, as a climber's free hand waits for the next hold
        const Vec3 ready_up = normalize(Vec3{0.38f * sx, -0.62f, -0.42f}), ready_low = normalize(Vec3{0.12f * sx, 0.62f, -0.62f});
        up_dir = normalize(lerp(up_dir, ready_up, climb_ * (1 - hold_[side])));
        low_dir = normalize(lerp(low_dir, ready_low, climb_ * (1 - hold_[side])));
        // tucked: the arms in, the hands together low in front (a speed skater's tuck), held steady
        const Vec3 tuck_up = normalize(Vec3{0.18f * sx, -0.6f, -0.78f}), tuck_low = normalize(Vec3{-0.45f * sx, 0.25f, -0.86f});
        up_dir = normalize(lerp(up_dir, tuck_up, tuck_ * (1 - air_)));
        low_dir = normalize(lerp(low_dir, tuck_low, tuck_ * (1 - air_)));
        // fidgeting (only ever with free hands: at ease, nothing held): both arms up overhead, stretching; one hand up
        // behind its ear, scratching; both forearms up in front, the hands looked at
        if (fk > 0 && (fidget_ == 0 || fidget_ == 3 || (fidget_ == 2 && side == fidget_side_))) {
            Vec3 fu, fl;
            if (fidget_ == 0) {
                fu = normalize(Vec3{0.22f * sx, 1, 0.06f}), fl = normalize(Vec3{-0.2f * sx, 1, 0.04f});
            } else if (fidget_ == 2) {
                const float scr = 0.12f * std::sin(fidget_t_ * 2 * kPi * 3.2f);  // (the scratching ✎)
                fu = normalize(Vec3{0.8f * sx, 0.53f, -0.28f}), fl = normalize(Vec3{-0.82f * sx, 0.18f + scr, 0.54f});  // (the elbow up and out, the hand back behind the ear: a two-bone reach worked out for a usual arm ✎)
            } else {
                fu = normalize(Vec3{0.14f * sx, -0.8f, -0.55f}), fl = normalize(Vec3{-0.28f * sx, 0.3f, -0.9f});
            }
            up_dir = normalize(lerp(up_dir, fu, fk));
            low_dir = normalize(lerp(low_dir, fl, fk));
        }
        const B upper = side == 0 ? B::LeftUpperArm : B::RightUpperArm, lower = side == 0 ? B::LeftLowerArm : B::RightLowerArm;
        const bool carrying = s.carry == 2 || (s.carry == 1 && s.carry_hand == side);
        if (s.spear_hand == side && !s.holding[side] && tablet_ < 0.5f) {
            // a spear at the ready: the elbow down at the side, the forearm up and ahead, its point ahead and up; driven
            // straight out in a stab, the whole arm along your look; drawn back over the shoulder to throw (✎ all)
            const float k = clampf(s.stab, 0.0f, 1.0f), d = clampf(s.spear_draw, 0.0f, 1.0f) * (1 - k);
            const Vec3 aim{0.04f * sx, std::sin(pitch_), -std::cos(pitch_)};
            Vec3 up = lerp(Vec3{0.24f * sx, -0.85f, -0.3f}, normalize(aim + Vec3{0.06f * sx, -0.12f, 0}), k);
            Vec3 low = lerp(Vec3{0.02f * sx, 0.4f, -0.92f}, aim, k);
            if (s.sweep) {
                // (the bug net: up at the side, swept across in front and down, as first person's is (app/frame_draw.cpp))
                up = lerp(Vec3{0.3f * sx, -0.8f, -0.25f}, Vec3{0.05f * sx, -0.45f, -0.9f}, k);
                low = lerp(Vec3{-0.3f * sx, 0.6f, -0.75f}, Vec3{0.45f * sx, -0.05f, -1.0f}, k);
            }
            up = lerp(up, Vec3{0.5f * sx, 0.25f, 0.55f}, d);
            low = lerp(low, Vec3{0.12f * sx, 0.9f, -0.25f}, d);
            p.aim[(int)upper] = p.aim[(int)lower] = 1;
            p.aim_dir[(int)upper] = normalize(up);
            p.aim_dir[(int)lower] = normalize(low);
        } else if (s.gun_reach && (s.gun_hand == side || (s.two_hands && s.gun_hand == 1 - side)) && !s.holding[side] && tablet_ < 0.5f) {
            // the gun placed by its hold (game/holds.h): the whole arm reaching its wrist's place, carried with the hips
            p.aim[(int)upper] = p.aim[(int)lower] = 2;
            p.aim_point[(int)upper] = p.aim_point[(int)lower] = s.gun_wrist[side] + hips;
        } else if (s.gun_hand == side && !s.holding[side] && tablet_ < 0.5f) {
            // the gun, held out where you look
            Vec3 aim = normalize(Vec3{0.12f * sx, std::sin(pitch_), -std::cos(pitch_)});
            p.aim[(int)upper] = p.aim[(int)lower] = 1;
            p.aim_dir[(int)upper] = normalize(aim + Vec3{0, -0.35f, 0});
            p.aim_dir[(int)lower] = aim;
        } else if (s.two_hands && s.gun_hand == 1 - side && !s.holding[side] && tablet_ < 0.5f) {
            // the gun's other hand (Milk's list, Tweaks: "Two handed weapons should use a two handed animation. holding a
            // two handed gun with one arm looks a bit wonky"): across the chest, under its fore-end, ahead of the hand
            // that holds it (✎ by eye)
            const float gx = -sx;  // (the gun hand's side)
            const Vec3 aim = normalize(Vec3{0.12f * gx, std::sin(pitch_), -std::cos(pitch_)});
            p.aim[(int)upper] = p.aim[(int)lower] = 1;
            p.aim_dir[(int)upper] = normalize(aim + Vec3{-0.3f * sx, -0.75f, 0.2f});
            p.aim_dir[(int)lower] = normalize(aim + Vec3{-0.62f * sx, 0.12f, 0});
        } else if (carrying && !s.holding[side] && tablet_ < 0.5f) {
            // carrying something: out in front, low (both hands at its sides, or one under it)
            Vec3 out = normalize(Vec3{(s.carry == 2 ? 0.05f : 0.1f) * sx, -0.45f, -1});
            p.aim[(int)upper] = p.aim[(int)lower] = 1;
            p.aim_dir[(int)upper] = normalize(out + Vec3{0, -0.5f, 0.3f});
            p.aim_dir[(int)lower] = normalize(out + Vec3{-0.15f * sx, 0.25f, 0});
        } else if (tablet_ > 0.5f && !s.holding[side]) {
            // a tablet held in both hands, low in front of the chest
            const float k = s.height / 1.75f;
            p.aim[(int)upper] = p.aim[(int)lower] = 2;
            p.aim_point[(int)upper] = p.aim_point[(int)lower] = Vec3{0.11f * sx * k, 0.66f * s.height, -0.3f * k};
        } else if (s.mantle >= 0 && s.mantle < 0.8f) {
            // hauling over: both hands planted on the ledge's top, the arms pulling, then pushing down
            p.aim[(int)upper] = p.aim[(int)lower] = 2;
            p.aim_point[(int)upper] = p.aim_point[(int)lower] = s.mantle_hand[side];
        } else if (s.holding[side] && hold_[side] > 0.5f) {
            // holding on: the whole arm reaching to the grip (stretchy, the way the climbing is)
            p.aim[(int)upper] = p.aim[(int)lower] = 2;
            p.aim_point[(int)upper] = p.aim_point[(int)lower] = s.hold_at[side];
        } else {
            p.aim[(int)upper] = p.aim[(int)lower] = 1;
            p.aim_dir[(int)upper] = up_dir;
            p.aim_dir[(int)lower] = low_dir;
        }
    }
    // ---- the arms' weight: a free arm's bones (hanging, swinging, out in the air, carrying, holding the gun) follow
    // where they're meant to point on springs (the forearm a little looser, so it follows through), feel the body's
    // speeding up and slowing down (swinging back, then forward), and keep pointing where they were as the body turns
    // under them, catching up after. Reaching for a point (a grip, the tablet) stays exact
    {
        const float dyaw = std::remainder(s.yaw - last_yaw_, 2.0f * kPi);
        last_yaw_ = s.yaw;
        // (the body's turning: the chest trails it a little, then catches up; stepped no longer than a 60th of a second at
        // a time, as the arms' springs are stepped finer: a quarter-second frame (an NPC posed every fourth frame at 16
        // a second, or a hitch) stepped it in one, and its spring ran away to no number at all (claude/life: a Hostile's
        // pistol then fired from nowhere, and the game fell over))
        const float twist_to = clampf(-dyaw / std::max(dt, 1e-4f) * 0.05f, -0.3f, 0.3f);
        const int twist_steps = std::max(1, (int)std::ceil(dt * 60.0f));
        const float th = dt / (float)twist_steps;
        for (int st = 0; st < twist_steps; st++) {
            twist_v_ += ((twist_to - twist_) * 60.0f - twist_v_ * 9.0f) * th;
            twist_ += twist_v_ * th;
        }
        const Quat unturn = rot_y(-dyaw);
        const Vec3 fwd = yaw_fwd(s.yaw), right = yaw_right(s.yaw);
        // (the push a hanging hand feels, in body space: against the body's acceleration; forward is -z)
        const Vec3 pseudo{-dot(acc_, right) * 0.07f, 0, dot(acc_, fwd) * 0.07f};
        for (int side = 0; side < 2; side++) {
            const B bones[2] = {side == 0 ? B::LeftUpperArm : B::RightUpperArm, side == 0 ? B::LeftLowerArm : B::RightLowerArm};
            if (p.aim[(int)bones[0]] != 1) {
                for (int k = 0; k < 2; k++) arm_dir_[side][k] = arm_v_[side][k] = Vec3{};  // (reaching: it starts again from there)
                continue;
            }
            const bool gun = s.gun_hand == side || s.spear_hand == side || (s.two_hands && s.gun_hand == 1 - side);
            const bool spear = s.spear_hand == side;
            for (int k = 0; k < 2; k++) {
                const Vec3 want = normalize(p.aim_dir[(int)bones[k]]);
                Vec3& d = arm_dir_[side][k];
                Vec3& v = arm_v_[side][k];
                if (!arms_ok_ || length(d) < 0.5f) {
                    d = want;
                    v = Vec3{};
                    continue;
                }
                d = rotate(unturn, d);  // (the body turned under it)
                v = rotate(unturn, v);
                // ✎ how quick: the gun steady on your aim; a carried thing's arms firm; a free arm loose, its forearm looser
                // (a spear's stab: quicker still, so it snaps out and back)
                // (a free arm: quick enough to keep the swing's beat, damped enough not to overshoot it; 2026-11-15)
                const float hz = spear ? 16.0f : gun ? 9.0f : s.carry > 0 ? 5.0f : (k == 0 ? kArmHz : 4.5f), zeta = gun ? 0.9f : k == 0 ? kArmDamp : 0.62f;
                const float wn = 2 * kPi * hz;
                const int steps = std::max(1, (int)std::ceil(dt * 240.0f));
                const float h = dt / steps;
                for (int st = 0; st < steps; st++) {
                    const Vec3 a = (want - d) * (wn * wn) - v * (2 * zeta * wn) + (gun ? Vec3{} : pseudo * (k == 0 ? 35.0f : 45.0f));
                    v += a * h;
                    d = normalize(d + v * h);
                    v = v - d * dot(v, d);  // (only around: it's a direction)
                }
                p.aim_dir[(int)bones[k]] = d;
            }
        }
        arms_ok_ = true;
    }
    p.feet_on_ground = grounded && !planted_legs;
    p.hips_offset = hips;
    pose_ = p;
}

void pose_model(const Model& m, const BodyPose& pose, float metres_per_unit, std::vector<Mat4>* node_world, Vec3* eye) {
    const size_t n = m.nodes.size();
    node_world->resize(n);
    // (scratch kept per thread: this runs per character per frame, from the jobs' threads too; no vectors made each time)
    static thread_local std::vector<Quat> acc;  // each node's turn so far, in body axes (its parents' and its own)
    static thread_local std::vector<int> human;
    acc.assign(n, Quat{});
    human.assign(n, -1);
    for (int b = 0; b < kHumanBones; b++)
        if (m.bones[b] >= 0) human[(size_t)m.bones[b]] = b;
    const float units_per_metre = metres_per_unit > 0 ? 1.0f / metres_per_unit : 1.0f;
    auto rest_at = [&](HumanBone hb) { return mat_origin(m.nodes[(size_t)m.bone(hb)].rest_world); };
    // a stretch along a direction, about a point (a reaching arm grows longer, not thicker)
    auto stretch_about = [](const Vec3& o, const Vec3& d, float f) {
        Mat4 s = Mat4::identity();
        for (int c = 0; c < 3; c++)
            for (int r = 0; r < 3; r++) s.m[c][r] += (f - 1) * d[c] * d[r];
        return mat_translate(o) * s * mat_translate(-o);
    };
    float arm_stretch[2] = {1, 1};
    Vec3 arm_dir[2];
    for (size_t i = 0; i < n; i++) {
        const ModelNode& nd = m.nodes[i];
        const Mat4 parent = nd.parent >= 0 ? (*node_world)[(size_t)nd.parent] : Mat4::identity();
        const Quat pa = nd.parent >= 0 ? acc[(size_t)nd.parent] : Quat{};
        Quat q{};
        const int b = human[i];
        if (b >= 0 && pose.aim[b] == 3) {
            q = conj(pa) * pose.turn[b];  // (its turn in body space, whatever its parents did)
        } else if (b >= 0) {
            const int c = child_of((HumanBone)b);
            const int cn = c >= 0 ? m.bones[c] : -1;
            if (pose.aim[b] && cn >= 0) {
                Vec3 rest_dir = mat_origin(m.nodes[(size_t)cn].rest_world) - mat_origin(nd.rest_world);
                Vec3 want = pose.aim_dir[b];
                const bool arm = b == (int)HumanBone::LeftUpperArm || b == (int)HumanBone::RightUpperArm ||
                                 b == (int)HumanBone::LeftLowerArm || b == (int)HumanBone::RightLowerArm;
                if (pose.aim[b] == 1 && arm) {
                    // (hanging clear of the hips and thighs: the animator aims them so already, when it knows the body;
                    // this keeps it so whatever the springs did, and for a pose made without it)
                    const bool left = b == (int)HumanBone::LeftUpperArm || b == (int)HumanBone::LeftLowerArm;
                    want = clear_of_body(m, want, left ? -1.0f : 1.0f);
                }
                if (pose.aim[b] == 2) {
                    Vec3 at = mat_origin(parent * nd.rest);  // (where the bone starts: its parents decide that)
                    want = pose.aim_point[b] * units_per_metre - at;
                    const bool left_arm = b == (int)HumanBone::LeftUpperArm, right_arm = b == (int)HumanBone::RightUpperArm;
                    const HumanBone lower = left_arm ? HumanBone::LeftLowerArm : HumanBone::RightLowerArm;
                    const HumanBone hand = left_arm ? HumanBone::LeftHand : HumanBone::RightHand;
                    const bool left_leg = b == (int)HumanBone::LeftUpperLeg, right_leg = b == (int)HumanBone::RightUpperLeg;
                    if (left_leg || right_leg) {
                        // a leg reaching its foot: the knee bends toward aim_dir (forward); out of reach, straight at it
                        const HumanBone shin = left_leg ? HumanBone::LeftLowerLeg : HumanBone::RightLowerLeg;
                        const HumanBone foot = left_leg ? HumanBone::LeftFoot : HumanBone::RightFoot;
                        if (pose.aim[(int)shin] == 2 && m.bone(foot) >= 0) {
                            const float a = length(rest_at(shin) - rest_at((HumanBone)b)), bl = length(rest_at(foot) - rest_at(shin));
                            float d = length(want);
                            if (d > 1e-5f && a > 1e-5f && bl > 1e-5f && d < (a + bl) * 0.999f) {
                                const Vec3 dir = want / d;
                                d = std::max(d, std::fabs(a - bl) + 1e-4f);
                                Vec3 pole = length(pose.aim_dir[b]) > 1e-4f ? pose.aim_dir[b] : Vec3{0, 0, -1};
                                Vec3 perp = pole - dir * dot(pole, dir);
                                if (length(perp) < 1e-4f) perp = Vec3{0, 0, -1} - dir * dir.z;
                                perp = normalize(perp);
                                const float ca = clampf((a * a + d * d - bl * bl) / (2 * a * d), -1.0f, 1.0f);
                                want = dir * (a * ca) + perp * (a * std::sqrt(std::max(0.0f, 1 - ca * ca)));
                            }
                        }
                    }
                    if ((left_arm || right_arm) && pose.aim[(int)lower] == 2 && m.bone(hand) >= 0) {
                        // a whole arm reaching a point: in reach, the elbow bends (down, out and back); out of reach,
                        // the arm stretches to it
                        const float a = length(rest_at(lower) - rest_at(left_arm ? HumanBone::LeftUpperArm : HumanBone::RightUpperArm));
                        const float bl = length(rest_at(hand) - rest_at(lower));
                        const float d = length(want);
                        const int side = left_arm ? 0 : 1;
                        if (d > 1e-5f && a > 1e-5f && bl > 1e-5f) {
                            const Vec3 dir = want / d;
                            if (d < (a + bl) * 0.999f && d > std::fabs(a - bl)) {
                                Vec3 pole{left_arm ? -0.45f : 0.45f, -1.0f, 0.35f};
                                Vec3 perp = pole - dir * dot(pole, dir);
                                if (length(perp) < 1e-4f) perp = Vec3{0, 0, 1} - dir * dir.z;
                                perp = normalize(perp);
                                const float ca = clampf((a * a + d * d - bl * bl) / (2 * a * d), -1.0f, 1.0f);
                                want = dir * (a * ca) + perp * (a * std::sqrt(std::max(0.0f, 1 - ca * ca)));
                            } else if (pose.stretch_arms && d >= a + bl) {
                                arm_stretch[side] = std::min(3.0f, d / (a + bl));
                                arm_dir[side] = dir;
                            }
                        }
                    }
                }
                if (length(want) > 1e-6f && length(rest_dir) > 1e-6f) q = from_to(rest_dir, rotate(conj(pa), want));
            } else {
                q = pose.turn[b];
            }
        }
        const Quat rw = nd.rest_world_rot;
        Mat4 local = nd.rest * mat_from_quat(conj(rw) * q * rw);
        (*node_world)[i] = parent * local;
        acc[i] = pa * q;
        for (int side = 0; side < 2; side++) {
            if (arm_stretch[side] <= 1.0f) continue;
            // the upper arm stretched (and with it, the forearm); the hand back to its own size
            if (b == (int)(side == 0 ? HumanBone::LeftUpperArm : HumanBone::RightUpperArm))
                (*node_world)[i] = stretch_about(mat_origin((*node_world)[i]), arm_dir[side], arm_stretch[side]) * (*node_world)[i];
            if (b == (int)(side == 0 ? HumanBone::LeftHand : HumanBone::RightHand))
                (*node_world)[i] = stretch_about(mat_origin((*node_world)[i]), arm_dir[side], 1.0f / arm_stretch[side]) * (*node_world)[i];
        }
        if (b == (int)HumanBone::Hips) {
            Vec3 off = pose.hips_offset * units_per_metre;
            (*node_world)[i].m[3][0] += off.x;
            (*node_world)[i].m[3][1] += off.y;
            (*node_world)[i].m[3][2] += off.z;
        }
    }
    // where the eyes are, posed: carried by the head as they sit on it at rest
    const int head = m.bone(HumanBone::Head);
    if (eye) {
        if (head >= 0) {
            Vec3 local = mat_point(mat_inverse_affine(m.nodes[(size_t)head].rest_world), m.eye);
            *eye = mat_point((*node_world)[(size_t)head], local);
        } else {
            *eye = m.eye;
        }
    }
    if (pose.hide_head) {
        // seeing out of it: the head shrunk away at the neck (and with it whatever hangs from it: hair, ears, a hat)
        shrink_from(m, m.bone(HumanBone::Neck) >= 0 ? m.bone(HumanBone::Neck) : head, node_world);
    }
    if (pose.hide_arm == 0 || pose.hide_arm == 1) shrink_from(m, m.bone(pose.hide_arm == 0 ? HumanBone::LeftUpperArm : HumanBone::RightUpperArm), node_world);
    if (pose.feet_on_ground) {
        // the lower foot back down to where the feet stand at rest (so a stride, a crouch or a slide stays grounded)
        float rest_low = 1e30f, now_low = 1e30f;
        for (HumanBone f : {B::LeftFoot, B::RightFoot, B::LeftToes, B::RightToes}) {
            int fn = m.bone(f);
            if (fn < 0) continue;
            rest_low = std::min(rest_low, mat_origin(m.nodes[(size_t)fn].rest_world).y);
            now_low = std::min(now_low, mat_origin((*node_world)[(size_t)fn]).y);
        }
        if (rest_low < 1e29f) {
            float dy = rest_low - now_low;
            for (Mat4& wm : *node_world) wm.m[3][1] += dy;
            if (eye) eye->y += dy;
        }
    }
}

void shrink_from(const Model& m, int top, std::vector<Mat4>* node_world) {
    if (top < 0 || top >= (int)node_world->size()) return;
    const Vec3 o = mat_origin((*node_world)[(size_t)top]);
    const Mat4 shrink = mat_translate(o) * mat_scale(0.001f) * mat_translate(-o);
    for (size_t i = 0; i < node_world->size() && i < m.nodes.size(); i++)
        for (int p = (int)i; p >= 0; p = m.nodes[(size_t)p].parent)
            if (p == top) {
                (*node_world)[i] = shrink * (*node_world)[i];
                break;
            }
}

void joint_matrices(const Model& m, const std::vector<Mat4>& node_world, std::vector<Mat4>* out) {
    out->resize(m.joints.size());
    for (size_t j = 0; j < m.joints.size(); j++) (*out)[j] = node_world[(size_t)m.joints[j].node] * m.joints[j].inverse_bind;
}

}  // namespace rz
