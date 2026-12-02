// RZ Engine: climbing, after White Knuckle. See movement.h for how it plays.
#include <cmath>

#include "movement.h"

namespace rz {

namespace {
// The height of a plane above (x, z) (a plane that isn't flat on its side).
float plane_y(const Plane& p, float x, float z) { return (p.d - p.n.x * x - p.n.z * z) / p.n.y; }
}  // namespace

bool find_grip(const std::vector<Brush>& world, const Vec3& eye, const Vec3& dir, const MoveTuning& t, Grip* out, const GripRule* rule) {
    RayHit h = raycast(world, eye, dir, t.reach);
    if (!h.hit) return false;
    const Brush& b = world[h.brush];
    if (!b.climbable && !b.grippable) return false;  // (the ground, a plain wall, an untagged prop: nothing to hold)
    if (rule && h.brush == rule->skip) return false;
    Grip g;
    g.point = h.point;
    g.normal = h.normal;
    g.brush = h.brush;
    if (std::fabs(h.normal.y) < 0.5f) {
        // a wall face: is the brush's top just above? (the lowest top face over this spot) The hold is on the edge.
        float top = 1e30f;
        for (int f = 0; f < b.faces; f++)
            if (b.planes[f].n.y > 0.7f) top = std::fmin(top, plane_y(b.planes[f], h.point.x, h.point.z));
        if (top < 1e29f && top - h.point.y <= t.ledge_band && top >= h.point.y - 0.01f) {
            g.ledge = true;
            g.top = top;
            g.point.y = top;
        }
    } else if (h.normal.y > 0.7f) {
        // a top: near enough one of its side edges? The hold is on that edge.
        float best = t.ledge_band;
        for (int f = 0; f < b.faces; f++) {
            const Plane& s = b.planes[f];
            if (std::fabs(s.n.y) >= 0.5f) continue;
            float in = s.d - dot(s.n, h.point);  // how far in from that side
            if (in <= best) {
                best = in;
                g.ledge = true;
                g.top = h.point.y;
                g.normal = s.n;
                g.point = h.point + s.n * in;  // (out to the edge)
            }
        }
    }
    if (!g.ledge && !b.grippable) return false;
    if (rule && g.point.y < rule->min_y) return false;
    if (out) *out = g;
    return true;
}

bool aim_grip(const std::vector<Brush>& world, const Vec3& eye, const Vec3& dir, const MoveTuning& t, Grip* out, const Vec3* avoid, float apart,
              const GripRule* rule) {
    auto clear = [&](const Grip& g) { return !avoid || length(g.point - *avoid) >= apart; };
    {
        Grip g;
        if (find_grip(world, eye, dir, t, &g, rule) && clear(g)) {
            if (out) *out = g;
            return true;
        }
    }
    // rings of rays around where you look, nearest first: the first ring with a hold wins (its hold nearest the middle)
    const Vec3 side = normalize(std::fabs(dir.y) < 0.99f ? cross(dir, Vec3{0, 1, 0}) : cross(dir, Vec3{1, 0, 0}));
    const Vec3 up = cross(side, dir);
    const int rings = 5;
    for (int r = 1; r <= rings; r++) {
        const float a = t.grab_assist * r / rings;
        const int around = 6 + r * 4;
        bool found = false;
        float best = 1e30f;
        Grip g;
        for (int k = 0; k < around; k++) {
            float phi = kTau * k / around;
            Vec3 d = normalize(dir * std::cos(a) + (side * std::cos(phi) + up * std::sin(phi)) * std::sin(a));
            if (!find_grip(world, eye, d, t, &g, rule) || !clear(g)) continue;
            // nearest to the middle of the screen, by the hold's own direction (a ledge's edge can sit off the ray)
            float off = 1.0f - dot(normalize(g.point - eye), dir);
            if (off < best) {
                best = off;
                found = true;
                if (out) *out = g;
            }
        }
        if (found) return true;
    }
    return false;
}

void hand_aims(const Player& p, const MoveInput& in, const std::vector<Brush>& world, const MoveTuning& t, Grip out[2], bool ok[2]) {
    const Vec3 eye = p.feet + Vec3{0, p.eye(t), 0};
    const Vec3 dir = look_dir(in.yaw, in.pitch);
    const Vec3 side = normalize(std::fabs(dir.y) < 0.99f ? cross(dir, Vec3{0, 1, 0}) : cross(dir, Vec3{1, 0, 0}));
    const Vec3 aim[2] = {normalize(dir * std::cos(t.hand_spread) - side * std::sin(t.hand_spread)),
                         normalize(dir * std::cos(t.hand_spread) + side * std::sin(t.hand_spread))};
    // (nothing you're standing on, nor anything well below your middle)
    GripRule rule;
    rule.min_y = p.feet.y + t.hull_half.y * 0.8f;
    rule.skip = p.on_ground ? p.ground_brush : -1;
    // the left first (avoiding the right's hold, if it has one), then the right (avoiding the left's hold or aim)
    for (int h = 0; h < 2; h++) {
        const int o = 1 - h;
        const Vec3* avoid = nullptr;
        if (p.hands[o].holding) avoid = &p.hands[o].grip.point;
        else if (h == 1 && ok[0]) avoid = &out[0].point;
        ok[h] = aim_grip(world, eye, aim[h], t, &out[h], avoid, t.hands_apart, &rule);
        if (!ok[h] && avoid) ok[h] = aim_grip(world, eye, aim[h], t, &out[h], nullptr, 0, &rule);  // (nowhere else: the same hold, then)
    }
}

void update_hands(Player& p, const MoveInput& in, float dt, const std::vector<Brush>& world, const MoveTuning& t) {
    const Vec3 eye = p.feet + Vec3{0, p.eye(t), 0};
    Grip aims[2];
    bool aimed[2] = {false, false};
    // (where each hand would take hold: only looked for while a hand's button is held; an NPC's never are, and this was
    // most of an NPC's tick: a stress test)
    if (in.grab[0] || in.grab[1]) hand_aims(p, in, world, t, aims, aimed);
    int held = 0;
    for (int i = 0; i < 2; i++) {
        Hand& h = p.hands[i];
        const bool pressed = in.grab[i] && !p.grab_held[i];
        p.grab_held[i] = in.grab[i];
        if (h.let_go_wait > 0) h.let_go_wait -= dt;
        if (!in.grab[i] || p.mantling) h.holding = false;
        else if (!h.holding && h.stamina > (pressed ? t.grip_min : t.grip_catch_min)) {
            // a press takes the hold in reach; a hand kept held down catches the first one that comes in reach
            // (not the one it just let go of, for a moment)
            const Grip& g = aims[i];
            if (aimed[i] && (pressed || h.let_go_wait <= 0 || length(g.point - h.let_go) > 0.6f)) {
                h.holding = true;
                h.grip = g;
                // the arm starts as long as it is now (no yank: a hand caught at speed swings you), then reels in
                Vec3 face = flat_unit(g.normal, Vec3{}, 1e-3f);
                h.rest = clampf(length(g.point + face * t.hang_off - eye), t.arm_short, t.arm_max * 0.9f);
            }
        }
        // stretched past what an arm can take
        if (h.holding && length(h.grip.point - eye) > t.arm_max) h.holding = false;
        if (h.holding) held++;
    }
    for (Hand& h : p.hands) {
        if (h.holding) {
            h.stamina -= (held == 1 ? t.grip_drain_one : t.grip_drain_two) * dt;
            if (h.stamina <= 0) {
                h.stamina = 0;
                h.holding = false;  // (it slips)
                h.let_go = h.grip.point;
                h.let_go_wait = t.regrab_wait;
            }
        } else {
            h.stamina = std::fmin(1.0f, h.stamina + (p.on_ground ? t.grip_regen_ground : t.grip_regen) * dt);
        }
    }
}

Vec3 mantle_feet(const Vec3& from, const Vec3& to, const Vec3& out, float u) {
    u = clampf(u, 0.0f, 1.0f);
    const Vec3 flat_out = flat_unit(out, Vec3{});
    const Vec3 up{from.x, to.y, from.z};
    Vec3 p;
    if (u < 0.12f) {
        // gathering: a little dip, the knees taking it, and in toward the wall
        const float g = std::sin(u / 0.12f * 1.5707963f);
        p = from + Vec3{0, -0.04f * g, 0} - flat_out * (0.03f * g);
    } else if (u < 0.62f) {
        // the pull: up to the ledge (slow, then fast, then slowing as you come over it), swinging out from the wall a
        // little as the arms take your weight
        const float k = (u - 0.12f) / 0.5f;
        const float s = smooth01(k);
        p = lerp(from + Vec3{0, -0.04f, 0} - flat_out * 0.03f, up, s) + flat_out * (0.07f * std::sin(kPi * k));
    } else {
        // the step over: onto the top, the knee up (a small hop), easing out
        const float k = (u - 0.62f) / 0.38f;
        const float s = 1 - (1 - k) * (1 - k);
        p = lerp(up, to, s) + Vec3{0, 0.05f * std::sin(kPi * k), 0};
    }
    return p;
}

void climb_move(Player& p, const MoveInput& in, bool jump_pressed, float dt, const std::vector<Brush>& world, const MoveTuning& t) {
    p.sliding = false;
    if (p.mantling) {
        // up to the ledge's height first, then over onto it
        p.mantle_t += dt / t.mantle_time;
        p.feet = mantle_feet(p.mantle_from, p.mantle_to, p.mantle_out, clampf(p.mantle_t, 0.0f, 1.0f));
        p.vel = Vec3{};
        if (p.mantle_t >= 1.0f) {
            p.mantling = false;
            p.on_ground = true;
            p.ground_normal = Vec3{0, 1, 0};
        }
        return;
    }
    const Vec3 half = p.half(t);
    const float eye_h = p.eye(t);
    Vec3 eye = p.feet + Vec3{0, eye_h, 0};

    // the holds: which way the surface faces, and the highest ledge in hand
    Vec3 normal{};
    const Grip* ledge = nullptr;
    for (const Hand& h : p.hands)
        if (h.holding) {
            normal += h.grip.normal;
            if (h.grip.ledge && (!ledge || h.grip.top > ledge->top)) ledge = &h.grip;
        }
    Vec3 out = flat_unit(normal, Vec3{}, 1e-3f);

    // hauling over a ledge: Space, or pulling up (W) once your eyes are near its top
    if (ledge && (jump_pressed || (in.forward > 0.5f && eye.y > ledge->top - 0.25f))) {
        Vec3 ledge_out = flat_unit(ledge->normal, out, 1e-3f);
        Vec3 to{ledge->point.x, ledge->top + 0.002f, ledge->point.z};
        to -= ledge_out * (t.hull_half.x + 0.12f);  // onto the top, a step in from the edge
        Vec3 standing = to + Vec3{0, t.hull_half.y, 0};
        Vec3 ducked = to + Vec3{0, t.duck_hull_half.y, 0};
        bool stand = !box_in_world(standing, t.hull_half, world);
        if (stand || !box_in_world(ducked, t.duck_hull_half, world)) {
            if (!stand) p.ducked = true;  // (room only to crouch up there)
            p.mantling = true;
            p.mantle_t = 0;
            p.mantle_from = p.feet;
            p.mantle_to = to;
            p.mantle_out = ledge_out;
            // (the hands, planted on the ledge's top: where they held it; a hand that wasn't on it, beside the other)
            const Vec3 along = normalize(cross(Vec3{0, 1, 0}, ledge_out));
            for (int i = 0; i < 2; i++) {
                const Hand& h = p.hands[i];
                if (h.holding && h.grip.ledge) p.mantle_hand[i] = Vec3{h.grip.point.x, h.grip.top, h.grip.point.z};
                else p.mantle_hand[i] = Vec3{ledge->point.x, ledge->top, ledge->point.z} + along * (i == 0 ? -0.22f : 0.22f);
            }
            if (length(p.mantle_hand[0] - p.mantle_hand[1]) < 0.25f) {  // (both on one spot: spread to the shoulders)
                const Vec3 mid = (p.mantle_hand[0] + p.mantle_hand[1]) * 0.5f;
                p.mantle_hand[0] = mid - along * 0.2f;
                p.mantle_hand[1] = mid + along * 0.2f;
            }
            p.hands[0].holding = p.hands[1].holding = false;
            p.on_ground = false;
            return;
        }
    }
    // a ledge too narrow to stand on (or no room up there): Space hops you straight up, to reach the next one
    if (ledge && jump_pressed) {
        Vec3 look = look_dir(in.yaw, in.pitch);
        p.vel = Vec3{p.vel.x * 0.5f, std::fmax(p.vel.y, 0.0f) + t.ledge_hop, p.vel.z * 0.5f} + out * 0.8f + flat(look) * 1.5f;
        for (Hand& h : p.hands) {
            if (h.holding) {
                h.let_go = h.grip.point;
                h.let_go_wait = t.regrab_wait;
            }
            h.holding = false;
            h.stamina = std::fmax(0.0f, h.stamina - t.wall_jump_cost);
        }
        p.on_ground = false;
        return;
    }
    // kicking off: added to the speed you have (jump, grab, jump, let go)
    if (jump_pressed) {
        Vec3 look = look_dir(in.yaw, in.pitch);
        p.vel += out * t.wall_jump_out + Vec3{0, t.wall_jump_up, 0} + look * t.wall_jump_look;
        if (p.vel.y < t.wall_jump_up * 0.6f) p.vel.y = t.wall_jump_up * 0.6f;  // (always some lift, even falling)
        for (Hand& h : p.hands) {
            if (h.holding) {
                h.let_go = h.grip.point;
                h.let_go_wait = t.regrab_wait;
            }
            h.holding = false;
            h.stamina = std::fmax(0.0f, h.stamina - t.wall_jump_cost);
        }
        p.on_ground = false;
        return;
    }

    // hanging: gravity, and each arm a spring that only pulls (a rope that stretches), damped only along itself, so a
    // swing keeps its speed. Arms reel toward their length; W pulls up, S lets down; A and D pump sideways.
    Vec3 acc{0, -t.gravity, 0};
    const float want = in.forward > 0.5f ? t.arm_short : in.forward < -0.5f ? t.arm_long : t.arm_rest;
    for (Hand& h : p.hands) {
        if (!h.holding) continue;
        h.rest += clampf(want - h.rest, -t.arm_reel * dt, t.arm_reel * dt);
        // (the arm pulls you toward a spot out in front of the face you hold, so you hang off it, not under it)
        Vec3 face = flat_unit(h.grip.normal, Vec3{}, 1e-3f);
        Vec3 to = h.grip.point + face * t.hang_off - eye;
        float d = length(to);
        if (d < 1e-4f || d <= h.rest) continue;  // (slack)
        Vec3 dir = to / d;
        float stretch = d - h.rest;
        float k = t.arm_spring * (stretch > 0.6f ? 2.0f : 1.0f);  // (stiffer near its limit)
        acc += dir * (k * stretch - t.arm_damping * dot(p.vel, dir));
    }
    const Vec3 right = yaw_right(in.yaw);
    acc += right * (in.side * t.swing_pump);
    p.vel += acc * dt;
    p.vel *= 1.0f - t.hang_drag * dt;
    // feet on something: they scuff (no skating along the floor holding a crate's edge)
    if (ground_below(p.center(t), half, world, 0.05f, t)) {
        float s = p.speed2d(), lose = 8.0f * dt;
        if (s > 1e-4f) {
            float k = s > lose ? (s - lose) / s : 0.0f;
            p.vel.x *= k;
            p.vel.z *= k;
        }
    }
    Vec3 center = p.center(t);
    slide_move(center, p.vel, half, dt, world);
    p.feet = center - Vec3{0, half.y, 0};
    p.on_ground = false;
}

}  // namespace rz
