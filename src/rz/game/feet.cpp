#include "feet.h"

#include <algorithm>
#include <cmath>

namespace rz {

namespace {

float lerp_angle(float a, float b, float t) { return a + wrap_angle(b - a) * t; }


constexpr float kBackToes = 0.6f;  // (walking backwards: how far up on its toes a foot lands)
constexpr float kPivot = 0.6f;     // ✎ (radians: how far a foot that's down may be turned from you before it pivots with you)

}  // namespace

LegRig leg_rig(const Model& m, float mpu) {
    LegRig r;
    const int ul[2] = {m.bone(HumanBone::LeftUpperLeg), m.bone(HumanBone::RightUpperLeg)};
    const int ll[2] = {m.bone(HumanBone::LeftLowerLeg), m.bone(HumanBone::RightLowerLeg)};
    const int ft[2] = {m.bone(HumanBone::LeftFoot), m.bone(HumanBone::RightFoot)};
    for (int s = 0; s < 2; s++)
        if (ul[s] < 0 || ll[s] < 0 || ft[s] < 0) return r;
    auto at = [&](int n) { return mat_origin(m.nodes[(size_t)n].rest_world) * mpu; };
    const int toe[2] = {m.bone(HumanBone::LeftToes), m.bone(HumanBone::RightToes)};
    float thigh = 0, shin = 0, ankle = 0, foot = 0;
    for (int s = 0; s < 2; s++) {
        r.hip[s] = at(ul[s]);
        thigh += 0.5f * length(at(ll[s]) - at(ul[s]));
        shin += 0.5f * length(at(ft[s]) - at(ll[s]));
        ankle += 0.5f * at(ft[s]).y;
        // (the ball of the foot: where its toes bend)
        const Vec3 d = toe[s] >= 0 ? at(toe[s]) - at(ft[s]) : Vec3{};
        foot += 0.5f * (toe[s] >= 0 ? std::sqrt(d.x * d.x + d.z * d.z) : 0.0f);
    }
    // (the model's left leg, whichever side it's on: the left is the one at -x)
    if (r.hip[0].x > r.hip[1].x) std::swap(r.hip[0], r.hip[1]);
    r.thigh = thigh;
    r.shin = shin;
    r.ankle = std::max(0.0f, ankle);
    r.foot = std::max(foot, 0.12f * (thigh + shin));  // (a short one, or none, as with digitigrade or odd rigs: a usual one)
    r.ok = thigh > 1e-3f && shin > 1e-3f;
    return r;
}

void Feet::settle(Foot& ft, float top_speed, float dt) {
    if (!ft.shown_ok || dt <= 0) {
        ft.shown_ok = true;
        ft.shown = ft.raw_prev = ft.cur;
        ft.off = ft.off_v = Vec3{};
        return;
    }
    // whatever's faster than its top speed is left behind...
    const Vec3 d = ft.cur - ft.raw_prev;
    const float most = top_speed * dt, dl = length(d);
    if (dl > most) ft.off -= d * (1 - most / dl);
    if (length(ft.off) > 1.5f) ft.off = ft.off * (1.5f / length(ft.off));
    // ... and caught up on a spring (critically damped: quick, no overshoot; a small jump's mostly gone in a tenth of
    // a second), no faster than its top speed either
    const float w = 26.0f;
    const int n = std::max(1, (int)std::ceil(dt * 240.0f));
    const float h = dt / n;
    for (int i = 0; i < n; i++) {
        ft.off_v += (ft.off * (-w * w) - ft.off_v * (2 * w)) * h;
        const float sp = length(ft.off_v);
        if (sp > top_speed) ft.off_v = ft.off_v * (top_speed / sp);
        ft.off += ft.off_v * h;
    }
    ft.raw_prev = ft.cur;
    ft.shown = ft.cur + ft.off;
}

void Feet::update(const LegRig& rig, const FeetInput& in, const GroundFn& ground) {
    const float L = rig.leg();
    const Quat qy = axis_angle(Vec3{0, 1, 0}, in.yaw);
    // where a foot stands under its hip (a little narrower than the hips, as people stand), on the ground
    auto home = [&](int f, const Vec3& pos) {
        Vec3 h = pos + rotate(qy, Vec3{rig.hip[f].x * in.width, 0, rig.hip[f].z});
        h.y = ground(h.x, h.z, pos.y);
        return h;
    };
    // a foot kept within its leg's reach of its hip (a stride up stairs, a long one: it lands nearer, swings tucked)
    auto in_reach = [&](int f, const Vec3& hip_base, Vec3 p) {
        // (the hips can come down a little to reach: legs are nearly straight standing)
        const Vec3 hip = hip_base + rotate(qy, Vec3{rig.hip[f].x * in.width, rig.hip[f].y - in.hip_low - 0.2f * L, rig.hip[f].z});
        const Vec3 v = p + Vec3{0, rig.ankle, 0} - hip;
        const float most = L;
        if (length(v) > most) p = hip + v * (most / length(v)) - Vec3{0, rig.ankle, 0};
        return p;
    };
    planted_[0] = planted_[1] = shuffled_[0] = shuffled_[1] = false;
    if (!in.grounded) {
        // (in the air: nothing to stand on; it'll find its feet when it lands)
        for (Foot& f : foot_) f.valid = false;
        return;
    }
    for (int f = 0; f < 2; f++) {
        Foot& ft = foot_[f];
        // a foot with nowhere to be yet (just landed, or come back), or left far behind (moved, not walked): under you
        if (!ft.valid || length(flat(ft.cur - in.pos)) > 1.6f * L || std::fabs(ft.cur.y - in.pos.y) > 1.2f * L) {
            ft = Foot{};  // (shown there at once: a teleport of yours, not a step)
            ft.valid = true;
            ft.plant = ft.cur = home(f, in.pos);
            ft.plant_yaw = ft.cur_yaw = in.yaw;
        }
    }
    const float speed = length(flat(in.vel));
    const float top_speed = 2.4f * speed + 3.0f;  // (a foot's: a swinging one goes about twice as fast as you)
    if (!(in.moving && speed > 0.05f)) have_way_ = false, way_rate_ = 0;  // (standing: no curve to run on)
    if (in.moving && speed > 0.05f) {
        // ---- a stride: each foot down for `stance` of it (standing still where it landed, rolling up onto its toes at
        // the end), then swung to its next landing: where its hip will be when it lands, half a stance ahead of it,
        // the way you're going
        const Vec3 way = flat(in.vel) / speed;
        const float back = dot(way, yaw_fwd(in.yaw)) < -0.3f ? -1.0f : 1.0f;
        const float sf = clampf(in.stance, 0.1f, 0.9f);
        const float rn = clampf(in.run, 0.0f, 1.0f);
        // (as it lands: toes up, heel first; running, flatter. Walking backwards, toes down: reaching back onto them)
        const float heel = back > 0 ? 0.22f * (1 - 0.6f * rn) : -kBackToes;
        const float land_share = back > 0 ? 0.38f - 0.03f * rn : 0.6f;  // (of its time down: ahead of the hip as it lands)
        // (a walk's 0.38: from 0.42, which left the hips a long way to fall to the foot ahead each step, a 7-8 cm bob once
        // the legs were straightened. Naka, 2026-11-16, the gait study's G5)
        hurry_ = 0;
        // (how fast the way you're going turns, eased: on a bend, a swinging foot lands a little to its outside, braced
        // against it, so that a run's long steps don't land across each other weaving or turning hard (on the straight
        // ahead they crossed for up to a second of a weave; on the bend's true line, worse, the feet set for hips that
        // haven't turned yet). Naka, 2026-11-16, the gait study's G1 ✎)
        {
            const float wy = std::atan2(-way.x, -way.z);
            const float rate = have_way_ ? std::remainder(wy - way_yaw_, 2 * kPi) / std::max(in.dt, 1e-4f) : 0.0f;
            way_rate_ += (clampf(rate, -8.0f, 8.0f) - way_rate_) * clampf(8 * in.dt, 0.0f, 1.0f);
            way_yaw_ = wy, have_way_ = true;
        }
        for (int f = 0; f < 2; f++) {
            Foot& ft = foot_[f];
            float u = in.phase / (2 * kPi) + (f == 1 ? 0.5f : 0.0f);
            u -= std::floor(u);
            if (u >= sf) {
                // in the air: how far through its swing (walking backwards, the stride runs the other way)
                const float q = back > 0 ? (u - sf) / (1 - sf) : (1 - u) / (1 - sf);
                if (!ft.phased || ft.back != back) {
                    // (lifting; or, mid-swing, turned round to walk the other way: it carries on from where it is)
                    ft.q0 = ft.phased ? q : 0.0f;
                    ft.phased = true;
                    ft.step = false;
                    ft.from = ft.cur;
                    ft.from_yaw = ft.cur_yaw;
                    ft.from_toe = ft.cur_toe;
                }
                ft.back = back;
                const float t_left = (1 - q) * (1 - sf) * in.cycle / std::max(speed, 0.1f);
                // (the way turned back by half what it'll turn by then: the chord of the bend, mirrored to its outside)
                const Vec3 then = in.pos + rotate(axis_angle(Vec3{0, 1, 0}, clampf(-0.5f * way_rate_ * t_left, -0.6f, 0.6f)), flat(in.vel) * t_left);
                const Vec3 side = rotate(qy, Vec3{rig.hip[f].x * in.width, 0, rig.hip[f].z});
                // where it lands; or, if that's too far to reach (up a stair), nearer, under the hip
                // (a little less than half its time down ahead of the hip, the rest behind, rolling up onto its toes: a
                // run's nearer still under you. Backwards, the other way round: further back, up on its toes)
                Vec3 far = then + side + way * (sf * in.cycle * land_share);
                far.y = ground(far.x, far.z, in.pos.y + 0.3f * L);
                Vec3 land = far;
                const float over = length(far - in_reach(f, then, far));
                if (over > 1e-4f) {
                    Vec3 nearer = then + side + way * (sf * in.cycle * 0.25f);
                    land = lerp(far, nearer, clampf(over / (0.08f * L), 0.0f, 1.0f));
                    land.y = ground(land.x, land.z, in.pos.y + 0.3f * L);
                }
                {
                    // (its toes against a step up ahead of it: onto that step instead, if it can reach, or back off it)
                    const Vec3 toes = land + rotate(qy, Vec3{0, 0, -rig.foot});
                    if (ground(toes.x, toes.z, in.pos.y + 0.3f * L) > land.y + 0.03f) {
                        Vec3 on = land + way * (1.1f * rig.foot);
                        on.y = ground(on.x, on.z, in.pos.y + 0.3f * L);
                        if (length(on - in_reach(f, then, on)) < 1e-4f) {
                            land = on;
                        } else {
                            land -= way * (1.1f * rig.foot);
                            land.y = ground(land.x, land.z, in.pos.y + 0.3f * L);
                        }
                    }
                }
                ft.to = land;
                ft.land_rel = land - then;
                // along: eased in and out as the hip sees it, not the world (Milk, 2026-11-15: the run "even derpier"):
                // the body goes on at its pace under a swinging foot, so the foot keeps up with it from the moment it
                // lifts and comes through ahead of it, rather than hanging back while the body runs on from it (the leg
                // trailed out behind, nearly level). The body's share of the way, the rest the foot's own, eased
                const float body_way = (1 - sf) * in.cycle;
                const float own_way = std::max(0.05f * L, length(flat(land - ft.from)) - body_way);
                auto along_at = [&](float x) { return (body_way * x + own_way * smooth01(x)) / (body_way + own_way); };
                const float e0 = ft.q0 > 0 && ft.q0 < 0.98f ? along_at(ft.q0) : 0.0f;
                const float e = clampf((along_at(q) - e0) / (1 - e0), 0.0f, 1.0f);
                Vec3 c = lerp(ft.from, land, e);
                c -= way * (0.04f * L * rn * std::sin(kPi * clampf(q / 0.45f, 0.0f, 1.0f)));  // (a run's heel up behind, folding under the hip ✎)
                // up: from where it lifted to where it lands, on an arc that's highest early in the swing (lifted, then
                // reaching out to land), high enough to clear whatever's in between (a stair's edge)
                float top = std::max(ft.from.y, land.y);
                for (int i = 1; i < 6; i++) {
                    const Vec3 p = lerp(ft.from, land, i / 6.0f);
                    top = std::max(top, ground(p.x, p.z, in.pos.y + 0.3f * L));
                }
                auto arc_at = [&](float x) { return std::sin(kPi * std::pow(clampf(x, 0.0f, 1.0f), 0.95f - 0.35f * rn)); };
                const float arc = arc_at(q) - arc_at(ft.q0) * (1 - e);  // (a swing picked up partway: from where it is)
                const float up = ft.q0 > 0 ? e : smooth01(q * 1.25f);
                c.y = ft.from.y + (land.y - ft.from.y) * up + (in.lift + (top - std::max(ft.from.y, land.y))) * arc;
                const Vec3 toes = c + rotate(qy, Vec3{0, 0, -rig.foot});
                c.y = std::max({c.y, ground(c.x, c.z, in.pos.y + 0.3f * L), ground(toes.x, toes.z, in.pos.y + 0.3f * L)});
                if (back < 0) {
                    // (walking backwards, it reaches back onto its toes: the ankle up off them as it lands)
                    const Vec3 ahead = rotate(qy, Vec3{0, 0, -1});
                    c += (ahead * (rig.foot * (1 - std::cos(kBackToes))) + Vec3{0, rig.foot * std::sin(kBackToes), 0}) * smooth01((q - 0.5f) / 0.5f);
                }
                ft.cur = c;
                ft.cur_yaw = lerp_angle(ft.from_yaw, in.yaw, smooth01(q));
                // its toes: still down from pushing off, coming level, then up to land on the heel
                ft.cur_toe = ft.from_toe * (1 - smooth01(q / 0.4f)) + heel * smooth01((q - 0.6f) / 0.4f);
                ft.air = std::min(smooth01(q / 0.15f), smooth01((1 - q) / 0.15f));
                ft.q = q;
                ft.may_roll = ft.rolled = 0;
            } else {
                ft.air = 0;
                if (ft.phased) {
                    // it's landed: there it stays
                    ft.phased = false;
                    ft.q0 = 0;
                    ft.plant = ft.to;
                    ft.plant_yaw = in.yaw;
                    planted_[f] = true;
                } else if (ft.step) {
                    ft.step = false;
                    ft.plant = Vec3{ft.cur.x, ground(ft.cur.x, ft.cur.z, in.pos.y + 0.3f * L), ft.cur.z};
                    ft.plant_yaw = ft.cur_yaw;
                    planted_[f] = shuffled_[f] = true;
                }
                // (down while you turn hard: it pivots with you, on its ball, never turned more than kPivot from the way you
                // face, nor left on the other side of you: Milk, 2026-11-16, quick turns "make the procedural legs go crazy")
                {
                    const float off_yaw = wrap_angle(ft.plant_yaw - in.yaw);
                    if (std::fabs(off_yaw) > kPivot) {
                        const float by = -(off_yaw - (off_yaw > 0 ? kPivot : -kPivot));
                        const Quat turn = axis_angle(Vec3{0, 1, 0}, by);
                        const Vec3 rel = ft.plant - in.pos;
                        ft.plant = in.pos + rotate(turn, Vec3{rel.x, 0, rel.z}) + Vec3{0, rel.y, 0};
                        ft.plant_yaw += by;
                    }
                }
                // (down, but left too far behind or ahead to reach, as when speeding up hard: it's dragged along)
                const Vec3 hip = in.pos + rotate(qy, Vec3{rig.hip[f].x * in.width, 0, rig.hip[f].z});
                Vec3 off = flat(ft.plant - hip);
                const float most = 0.62f * L;
                if (length(off) > most) {
                    off = off * (most / length(off));
                    ft.plant = Vec3{hip.x + off.x, ft.plant.y, hip.z + off.z};
                    // (on the ground where it's dragged to: a stair's edge passed, it'd be in the stair or over it)
                    ft.plant.y = ground(ft.plant.x, ft.plant.z, in.pos.y + 0.3f * L);
                }
                // how far through its time down: just landed, the toes come down onto the ground (heel first); late, the
                // heel peels up and it rolls onto the ball of the foot, pushing off
                const float sp = back > 0 ? u / sf : 1 - u / sf;
                // (further behind than this far through a stride leaves a foot: hurry)
                const float D = sf * in.cycle;
                const float lag = D * (land_share - sp) - dot(flat(ft.plant - hip), way);
                hurry_ = std::max(hurry_, clampf(lag / (0.35f * D), 0.0f, 1.0f));
                // (... or left a stair or two below or above you, out of the leg's reach: hurry too, so it steps up to you)
                const Vec3 hip3 = hip + Vec3{0, rig.hip[f].y - in.hip_low, 0};
                const float reach = length(ft.plant + Vec3{0, rig.ankle, 0} - hip3);
                // (only a foot left above or below you: on the flat, a leg's nearly straight at every toe-off, walking or
                // running, and that's no reason to hurry. It hurried every run's step and most of a slow walk's, a stride
                // quicker by up to 1.4 times. Naka, 2026-11-16, the gait study's G1)
                const float off_level = std::max(smooth01((std::fabs(ft.plant.y - in.pos.y) - 0.03f * L) / (0.08f * L)), smooth01(in.steep / 0.3f));
                hurry_ = std::max(hurry_, off_level * clampf((reach - 0.9f * L) / (0.12f * L), 0.0f, 1.0f));
                // (walking backwards, the other way round: down on its toes, then the heel)
                const float lift_toes = back > 0 ? (0.8f + 0.2f * rn) * smooth01((sp - 0.55f) / 0.45f) : kBackToes * (1 - smooth01(sp / 0.45f));
                const Vec3 ahead = rotate(axis_angle(Vec3{0, 1, 0}, ft.plant_yaw), Vec3{0, 0, -1});
                ft.cur = ft.plant + Vec3{0, rig.foot * std::sin(lift_toes), 0} + ahead * (rig.foot * (1 - std::cos(lift_toes)));
                ft.ball = ft.plant + ahead * rig.foot;
                ft.rolled = lift_toes;
                ft.may_roll = back > 0 ? smooth01((sp - 0.35f) / 0.45f) : 1 - smooth01(sp / 0.5f);
                ft.cur_yaw = ft.plant_yaw;
                ft.cur_toe = -lift_toes + (back > 0 ? heel * (1 - smooth01(sp / 0.18f)) : 0.0f);
            }
            settle(ft, top_speed, in.dt);
        }
        return;
    }
    // ---- standing: the feet stay where they are. One that was mid-stride finishes, under you; one too far from where
    // it'd stand (you've turned, or been moved) steps there; one at a time
    for (int f = 0; f < 2; f++) {
        Foot& ft = foot_[f];
        if (ft.phased) {
            ft.phased = false;
            ft.step = true;
            ft.from = ft.cur;
            ft.from_yaw = ft.cur_yaw;
            ft.from_toe = ft.cur_toe;
            ft.from_air = ft.air;  // (already off the ground)
            ft.t = 0;
            ft.dur = 0.16f;
        }
    }
    if (!foot_[0].step && !foot_[1].step) {
        int worst = -1;
        float worst_e = 1.0f - 0.85f * clampf(in.tidy, 0.0f, 1.0f);  // (at the ready: squared up, a foot a few centimetres off steps)
        for (int f = 0; f < 2; f++) {
            const Foot& ft = foot_[f];
            const float e = length(flat(ft.plant - home(f, in.pos))) / (0.28f * L) + std::fabs(wrap_angle(ft.plant_yaw - in.yaw)) / 0.7f;
            if (e > worst_e) worst_e = e, worst = f;
        }
        if (worst >= 0) {
            Foot& ft = foot_[worst];
            ft.step = true;
            ft.from = ft.cur;
            ft.from_yaw = ft.cur_yaw;
            ft.from_toe = ft.cur_toe;
            ft.from_air = 0;
            ft.t = 0;
            ft.dur = 0.22f;
        }
    }
    for (int f = 0; f < 2; f++) {
        Foot& ft = foot_[f];
        if (ft.step) {
            ft.t += in.dt;
            const float q = clampf(ft.t / ft.dur, 0.0f, 1.0f);
            ft.to = home(f, in.pos);
            const float e = smooth01(q);
            ft.cur = lerp(ft.from, ft.to, e);
            ft.cur.y += in.lift * 0.8f * std::sin(kPi * std::pow(q, 0.8f));
            ft.cur_yaw = lerp_angle(ft.from_yaw, in.yaw, e);
            ft.cur_toe = ft.from_toe * (1 - smooth01(q / 0.4f)) - 0.25f * std::sin(kPi * q);
            ft.air = std::min(std::max(ft.from_air, smooth01(q / 0.15f)), smooth01((1 - q) / 0.15f));
            if (q >= 1) {
                ft.step = false;
                ft.plant = ft.to;
                ft.plant_yaw = in.yaw;
                planted_[f] = shuffled_[f] = true;
            }
        } else {
            ft.cur = ft.plant;
            ft.cur_yaw = ft.plant_yaw;
            ft.cur_toe = 0;
            ft.air = 0;
        }
        ft.may_roll = ft.rolled = 0;
        settle(ft, top_speed, in.dt);
    }
}

}  // namespace rz
