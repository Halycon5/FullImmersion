#include "movement.h"

#include <algorithm>
#include <cmath>

namespace rz {

namespace {
// Remove the part of vel going into the plane, and a hair more (Quake's overclip: so the next trace leaves the
// surface rather than grazing it).
Vec3 clip_velocity(const Vec3& vel, const Vec3& n) {
    float into = dot(vel, n);
    if (into >= 0) return vel;
    Vec3 out = vel - n * (into * 1.001f);
    // tiny leftovers into the plane are rounding: drop them
    for (int a = 0; a < 3; a++)
        if (std::fabs(out[a]) < 1e-6f) out[a] = 0;
    return out;
}

// A horizontal velocity laid onto the ground's plane (lifted straight up or down onto it, so its heading over the
// ground is the same), the same size: speed along the ground.
Vec3 onto_ground(const Vec3& vh, const Vec3& n) {
    if (n.y < 1e-3f) return vh;
    Vec3 v{vh.x, -(n.x * vh.x + n.z * vh.z) / n.y, vh.z};
    float l = length(v);
    return l > 1e-6f ? v * (length(vh) / l) : Vec3{};
}
// And back: its part along the ground, as a horizontal velocity of that size. (One that's already horizontal is
// already that: speed along the ground.)
Vec3 off_ground(const Vec3& v, const Vec3& n) {
    if (std::fabs(v.y) < 1e-6f) return v;
    Vec3 along = v - n * dot(v, n);
    Vec3 h{along.x, 0, along.z};
    float l = length(h);
    return l > 1e-6f ? h * (length(along) / l) : Vec3{};
}

void set_speed2d(Vec3& vel, float speed) {
    float s = std::sqrt(vel.x * vel.x + vel.z * vel.z);
    if (s < 1e-6f) return;
    vel.x *= speed / s;
    vel.z *= speed / s;
}
}  // namespace

float Player::speed2d() const { return std::sqrt(vel.x * vel.x + vel.z * vel.z); }

const char* profile_name(MoveProfile p) {
    switch (p) {
        case MoveProfile::Basic: return "Basic";
        case MoveProfile::Skate: return "Skating";
        case MoveProfile::Triple: return "Triple jump and dash";
    }
    return "";
}

namespace {
// How far the world's ground is straight below the feet (not a prop's: the first `n` brushes are the world's), up to
// `most` (more: nothing that near).
float world_ground_below(const Vec3& feet, const std::vector<Brush>& world, int n, float most) {
    const int count = n < 0 ? (int)world.size() : std::min(n, (int)world.size());
    const Vec3 c = feet + Vec3{0, 0.05f, 0}, h{0.05f, 0.04f, 0.05f};
    float best = most;
    for (int i = 0; i < count; i++) {
        const Brush& b = world[(size_t)i];
        if (b.bounds.max.y < feet.y - most - 0.1f || b.bounds.min.y > feet.y + 0.2f) continue;
        if (c.x + h.x < b.bounds.min.x || c.x - h.x > b.bounds.max.x || c.z + h.z < b.bounds.min.z || c.z - h.z > b.bounds.max.z) continue;
        const SweepHit hit = sweep_brush(c, h, Vec3{0, -(most + 0.05f), 0}, b);
        if (hit.hit) best = std::fmin(best, hit.t * (most + 0.05f) - 0.01f);
    }
    return std::fmax(best, 0.0f);
}
}  // namespace

namespace {
void start_slide(Player& p, const MoveTuning& t) {
    p.sliding = true;
    p.slide_time = 0;
    if (p.boost_cooldown <= 0) {
        set_speed2d(p.vel, p.speed2d() + t.slide_boost);
        p.boost_cooldown = t.slide_boost_cooldown;
    }
}
}  // namespace

void apply_friction(Player& p, float friction, float dt, const MoveTuning& t) {
    float speed = p.speed2d();
    if (speed < 1e-4f) {
        p.vel.x = p.vel.z = 0;
        return;
    }
    float control = speed < t.stop_speed ? t.stop_speed : speed;
    float drop = control * friction * dt;
    float scale = (speed - drop) / speed;
    if (scale < 0) scale = 0;
    p.vel.x *= scale;
    p.vel.z *= scale;
}

void accelerate(Vec3& vel, const Vec3& wish_dir, float wish_speed, float accel, float dt) {
    float current = dot(vel, wish_dir);  // only speed along where you want to go counts
    float add = wish_speed - current;
    if (add <= 0) return;
    float a = accel * wish_speed * dt;
    if (a > add) a = add;
    vel += wish_dir * a;
}

float air_accelerate(Vec3& vel, const Vec3& wish_dir, float wish_speed, float accel, float cap, float dt) {
    float capped = wish_speed > cap ? cap : wish_speed;
    float current = dot(vel, wish_dir);
    float add = capped - current;
    if (add <= 0) return 0;
    float a = accel * wish_speed * dt;  // (the uncapped wish speed sets the rate: Source's quirk, and the point)
    if (a > add) a = add;
    vel += wish_dir * a;
    return a;
}

void air_steer(Vec3& vel, const Vec3& wish_dir, float push, float dt) {
    const Vec3 h{vel.x, 0, vel.z};
    const float s = length(h);
    if (s < 1e-3f || push <= 0) return;
    const Vec3 along = h / s;
    const Vec3 w{wish_dir.x, 0, wish_dir.z};
    const Vec3 side = w - along * dot(w, along);  // (the wish's part across your path)
    const float sl = length(side);
    if (sl < 1e-3f) return;  // (straight ahead, or straight back: nothing to bend toward)
    Vec3 n = h + side / sl * (push * sl * dt);
    n = normalize(n) * s;
    vel.x = n.x;
    vel.z = n.z;
}

bool slide_move(Vec3& center, Vec3& vel, const Vec3& half, float dt, const std::vector<Brush>& world) {
    float time_left = dt;
    bool hit_any = false;
    Vec3 planes[5];
    int num_planes = 0;
    for (int bump = 0; bump < 4 && time_left > 0; bump++) {
        Vec3 motion = vel * time_left;
        if (dot(motion, motion) < 1e-12f) break;
        SweepHit h = sweep_world(center, half, motion, world);
        center += motion * h.t;  // (a hit stops kClipEpsilon short of the surface)
        if (!h.hit) break;
        hit_any = true;
        time_left *= (1.0f - h.t);
        if (num_planes < 5) planes[num_planes++] = h.normal;
        // slide: along the new plane, and along every plane met this tick (a corner: along their crease)
        Vec3 v = clip_velocity(vel, h.normal);
        for (int i = 0; i < num_planes; i++) {
            if (dot(v, planes[i]) < 0) {
                bool resolved = false;
                for (int j = 0; j < num_planes; j++) {
                    if (j == i) continue;
                    Vec3 crease = cross(planes[i], planes[j]);
                    if (dot(crease, crease) < 1e-8f) continue;
                    crease = normalize(crease);
                    v = crease * dot(crease, vel);
                    resolved = true;
                    break;
                }
                if (!resolved) v = clip_velocity(v, planes[i]);
            }
        }
        vel = v;
    }
    return hit_any;
}

bool ground_below(const Vec3& center, const Vec3& half, const std::vector<Brush>& world, float probe, const MoveTuning& t, float* drop, Vec3* normal,
                  int* brush) {
    SweepHit h = sweep_world(center, half, Vec3{0, -probe, 0}, world);
    if (!h.hit || h.normal.y < t.walkable_normal_y) return false;
    if (drop) *drop = probe * h.t;
    if (normal) *normal = h.normal;
    if (brush) *brush = h.brush;
    return true;
}

MoveTuning tuning_for_height(float height, const MoveTuning& base) {
    MoveTuning t = base;
    const float h = clampf(height, kMinHeight, kMaxHeight);
    const float half_w = std::fmax(0.06f, 0.13f * h);  // shoulders about a quarter of your height across
    t.hull_half = Vec3{half_w, h * 0.5f, half_w};
    t.duck_hull_half = Vec3{half_w, h * 0.25f, half_w};
    t.eye_height = h * 0.93f;
    t.duck_eye_height = h * 0.42f;
    t.step_height = clampf(h * 0.25f, 0.08f, 0.6f);
    const float k = h / 1.75f;  // (the climbing numbers were set for a 1.75 m body)
    t.reach = 1.8f * k;
    t.arm_rest = 0.45f * k;
    t.arm_short = 0.15f * k;
    t.arm_long = 1.5f * k;
    t.arm_max = 2.7f * k;
    t.hang_off = 0.45f * k;
    t.ledge_band = std::fmax(0.12f, 0.45f * k);
    t.hands_apart = 0.35f * k;
    return t;
}

void move_player(Player& p, const MoveInput& in, float dt, const std::vector<Brush>& world, const MoveTuning& t) {
    const bool duck_pressed = in.duck && !p.duck_held;
    p.duck_held = in.duck;
    const bool landed = p.landed;
    p.landed = false;
    const bool skate = p.profile == MoveProfile::Skate, triple = p.profile == MoveProfile::Triple;
    p.auto_hop = p.profile == MoveProfile::Basic;  // (skating: no hopping by holding Space; triple: each jump a press)
    if (!skate) p.skating = p.jetting = false;
    p.tucked = p.tuck_push = false;
    if (p.safe > 0) p.safe -= dt;
    // (the dash's charges come back one at a time)
    if (p.dash_charges < t.dash_charges) {
        p.dash_recharge -= dt;
        if (p.dash_recharge <= 0) {
            p.dash_charges++;
            p.dash_recharge = p.dash_charges < t.dash_charges ? t.dash_recharge : 0;
        }
    }

    // ---- hands: holding on, they carry you (climb.cpp)
    const bool jump_pressed = in.jump && !p.jump_held;
    update_hands(p, in, dt, world, t);
    if (p.climbing()) {
        p.skating = p.jetting = false;
        p.dash_slide = 0;
        climb_move(p, in, jump_pressed, dt, world, t);
        p.jump_held = in.jump;
        p.swimming = false;
        return;
    }

    // ---- swimming (game/water.h): deep enough, you swim where you look; Space up, crouch down; the water holds you up
    // (your head out, at rest) and slows you; Space at the edge, near the top, takes you up out of it
    if (in.water >= t.swim_depth || (in.water > 0.35f && !p.on_ground) || (p.swimming && in.water > 0.3f)) {
        p.swimming = true;
        p.skating = p.jetting = p.sliding = p.tucked = false;
        p.dash_slide = 0;
        p.on_ground = false;
        p.ground_brush = -1;
        p.impact = 0;
        if (p.ducked && !box_in_world(p.feet + Vec3{0, t.hull_half.y, 0}, t.hull_half, world)) p.ducked = false;  // (no crouching: diving)
        const float sy = std::sin(in.yaw), cy = std::cos(in.yaw), sp = std::sin(in.pitch), cp = std::cos(in.pitch);
        const Vec3 look{-sy * cp, sp, -cy * cp}, right{cy, 0, -sy};
        const Vec3 wish = look * in.forward + right * in.side + Vec3{0, (in.jump ? 1.0f : 0.0f) - (in.duck ? 1.0f : 0.0f), 0};
        const float wl = length(wish);
        p.vel = p.vel * std::exp(-t.swim_drag * dt);
        const float fast = length(p.vel);  // (going in fast: the water stops you hard)
        if (fast > t.swim_fast) p.vel = p.vel * std::max(0.0f, 1.0f - 0.8f * (fast - t.swim_fast) * dt);
        if (wl > 1e-4f) accelerate(p.vel, wish / wl, (in.run ? t.swim_fast : t.swim_speed) * std::min(1.0f, wl), t.swim_accel, dt);
        // held up: toward floating with your head out (less hard the deeper you are kicking down)
        p.vel.y += (in.water - t.swim_float) * t.swim_buoy * dt;
        if (in.water < t.swim_float) p.vel.y -= t.gravity * 0.5f * (t.swim_float - in.water) * dt;  // (out of it: your weight back)
        const Vec3 half = p.half(t);
        Vec3 c = p.center(t);
        // at the edge: Space near the top, something in front (the side), clear above it: up and over
        if (in.jump && in.water < 0.9f && wl > 0) {
            const Vec3 fwd{-sy, 0, -cy};
            const bool wall = sweep_world(c, half, fwd * 0.45f, world).hit;
            const bool over = !box_in_world(c + Vec3{0, 1.1f, 0} + fwd * 0.45f, half, world);
            if (wall && over) p.vel = Vec3{fwd.x * 1.5f, std::max(p.vel.y, t.swim_climb), fwd.z * 1.5f};
        }
        slide_move(c, p.vel, half, dt, world);
        p.feet = c - Vec3{0, half.y, 0};
        p.jump_held = in.jump;
        return;
    }
    p.swimming = false;

    // ---- the profile's own: where you are and what Space and crouching do
    const Vec3 fwd0 = yaw_fwd(in.yaw), right0 = yaw_right(in.yaw);
    Vec3 wish0 = fwd0 * in.forward + right0 * in.side;
    const Vec3 wish0_dir = unit_or(wish0, Vec3{}, 1e-5f);
    if (skate) {
        // the fuel: full near the world's ground (out of an interference area); burning higher up, or always in one
        const float below = world_ground_below(p.feet, world, in.world_brushes, t.skate_near + 0.01f);
        const bool near = below <= t.skate_near;
        const bool burning = p.skating || p.jetting;
        if (in.interference) {
            if (burning) p.fuel -= dt * (near ? 1.0f : t.skate_far_burn);
            else if (p.on_ground) p.fuel = std::fmin(t.skate_fuel, p.fuel + dt * 2.0f);  // (standing, it comes back)
        } else if (near) {
            p.fuel = t.skate_fuel;
        } else if (burning) {
            p.fuel -= dt;
        }
        if (p.fuel <= 0) {
            p.fuel = 0;
            p.skating = p.jetting = false;  // (out of fuel: you drop)
        }
        // Space in the air: hover here (or, hovering, drop)
        if (jump_pressed && !p.on_ground) {
            if (p.skating) {
                p.skating = false;
            } else if (p.fuel > 0.05f) {
                p.skating = true;
                p.skate_y = p.feet.y;
                p.vel.y = 0;
                p.jetting = false;
                p.ducked = false;
            }
            p.jump_held = in.jump;
        }
        // crouching in the air: the jet (out of the hover), a long glide
        p.jetting = !p.on_ground && in.duck && p.fuel > 0;
        if (p.jetting) p.skating = false;
    }
    if (triple) {
        if (p.on_ground && p.on_world) p.air_jumps = t.air_jumps;
        // a jump in the air (each press): up, and a little jet toward where you're going
        if (jump_pressed && !p.on_ground && p.air_jumps > 0) {
            p.air_jumps--;
            p.vel.y = std::fmax(p.vel.y, t.air_jump_speed);
            if (length(wish0_dir) > 0.1f) {
                const float s = p.speed2d();
                Vec3 h{p.vel.x, 0, p.vel.z};
                h += wish0_dir * t.air_jump_jet;
                const float most = std::fmax(s, t.run_speed * 1.1f);
                if (length(h) > most) h = normalize(h) * most;
                p.vel.x = h.x, p.vel.z = h.z;
            }
            p.jump_held = true;
        }
        // crouch: the dash (two charges)
        if (duck_pressed && p.dash_charges > 0) {
            Vec3 dir = length(wish0_dir) > 0.1f ? wish0_dir : fwd0;
            float up = 0;
            if (!p.on_ground && in.pitch > 0) up = std::sin(in.pitch) * t.dash_up * t.dash_speed;  // (weaker upward)
            const float along = std::fmax(dot(flat(p.vel), dir), t.dash_speed);
            p.vel.x = dir.x * along;
            p.vel.z = dir.z * along;
            if (!p.on_ground) p.vel.y = std::fmax(p.vel.y, 0.0f) + up;  // (across a gap: not falling, for a moment)
            p.dash_charges--;
            if (p.dash_recharge <= 0) p.dash_recharge = t.dash_recharge;
            p.safe = t.dash_safe;
            p.dash_slide = 1.0f;
            p.sliding = false;
        }
    }

    // ---- ducking (in the air, ducking pulls the legs up: the hull shrinks from the bottom, the head stays put; skating's
    // jet keeps you as you are)
    const bool duck_now = in.duck && !(skate && !p.on_ground);
    if (duck_now && !p.ducked) {
        if (!p.on_ground) p.feet.y += t.hull_half.y - t.duck_hull_half.y;
        p.ducked = true;
    } else if (!duck_now && p.ducked) {
        Vec3 feet = p.feet;
        if (!p.on_ground) feet.y -= t.hull_half.y - t.duck_hull_half.y;
        if (!box_in_world(feet + Vec3{0, t.hull_half.y, 0}, t.hull_half, world)) {
            p.feet = feet;
            p.ducked = false;
        }
    }

    // ---- where you want to go (flat: looking up or down doesn't change it)
    float sy = std::sin(in.yaw), cy = std::cos(in.yaw);
    Vec3 fwd{-sy, 0, -cy}, right{cy, 0, -sy};
    Vec3 wish = fwd * in.forward + right * in.side;
    float wish_len = length(wish);
    Vec3 wish_dir = wish_len > 1e-5f ? wish / wish_len : Vec3{};
    const float amount = wish_len > 1.0f ? 1.0f : wish_len;
    float top = p.ducked ? t.duck_speed : in.run ? t.run_speed : t.walk_speed;
    float wish_speed = amount * top;

    // ---- sliding: crouching while going fast (landing crouched starts one too: see the end)
    const float speed = p.speed2d();
    if (p.boost_cooldown > 0) p.boost_cooldown -= dt;
    const bool can_slide = p.profile == MoveProfile::Basic;
    if (can_slide && !p.sliding && p.on_ground && in.duck && p.ducked && speed >= t.slide_start_speed && (duck_pressed || landed)) start_slide(p, t);
    if (p.sliding && (!in.duck || !p.on_ground)) p.sliding = false;

    // ---- jumping (as you land: no friction this tick, which is what lets a bunny hop keep its speed)
    bool want_jump = in.jump && (p.auto_hop || !p.jump_held);
    p.jump_held = in.jump;
    if (p.on_ground && want_jump) {
        // (a bunny hop in an interference area: blunted, keeping less of what's over a walk)
        if (in.interference && landed) {
            const float s = p.speed2d();
            if (s > t.walk_speed) set_speed2d(p.vel, t.walk_speed + (s - t.walk_speed) * t.iz_hop_keep);
        }
        p.vel.y = t.jump_speed;
        p.on_ground = false;
        p.sliding = false;
        if (triple) p.air_jumps = t.air_jumps;
    }

    if (p.dash_slide > 0 && p.on_ground) {
        // out of a dash, along the ground: fast, but the friction's strong, down to a run (crouched, it lasts)
        const float s = p.speed2d();
        if (s <= t.run_speed || (!in.duck && s <= t.run_speed * 1.3f)) {
            p.dash_slide = 0;
        } else {
            set_speed2d(p.vel, std::fmax(t.run_speed, s - t.dash_slide_decel * dt));
            air_accelerate(p.vel, wish_dir, amount * t.run_speed, t.air_accelerate, t.air_wish_cap, dt);
            p.vel.y = 0;
        }
    }
    if (p.dash_slide > 0 && p.on_ground) {
        // (done above)
    } else if (p.on_ground && skate && (in.run || (in.duck && p.ducked)) && !p.sliding) {
        // skating along the ground: running, much quicker to speed up and much more slidey; crouched, no friction at all
        // (in an interference area, only a little slippery)
        if (in.duck && p.ducked) {
            // tucked: no friction (a little in an interference area), the jets pushing where you steer
            p.tucked = true;
            if (in.interference) apply_friction(p, t.skate_crouch_friction_iz, dt, t);
            if (wish_len > 1e-3f) {
                p.tuck_push = true;
                const float along = p.vel.x * wish_dir.x + p.vel.z * wish_dir.z;
                if (along < t.skate_tuck_top) {
                    const float a = std::fmin(t.skate_tuck_push * amount * dt, t.skate_tuck_top - along);
                    p.vel.x += wish_dir.x * a;
                    p.vel.z += wish_dir.z * a;
                }
            }
        } else {
            apply_friction(p, t.skate_run_friction, dt, t);
            accelerate(p.vel, wish_dir, amount * t.skate_run_speed, t.skate_run_accel / std::fmax(t.skate_run_speed, 0.1f), dt);
        }
        p.vel.y = 0;
    } else if (p.on_ground) {
        if (p.sliding) {
            // sliding friction: nearly nothing at first (your momentum carries), then it builds (more of it in an
            // interference area)
            p.slide_time += dt;
            float k = clampf((p.slide_time - t.slide_grace) / t.slide_grip_ramp, 0.0f, 1.0f);
            float grip = (t.slide_grip_start + (t.slide_grip_end - t.slide_grip_start) * k) * (in.interference ? t.iz_slide_grip : 1.0f);
            float s = p.speed2d(), lose = grip * t.gravity * p.ground_normal.y * dt;
            set_speed2d(p.vel, s > lose ? s - lose : 0.0f);
            // you can lean a little (the air's tiny cap)
            air_accelerate(p.vel, wish_dir, amount * t.run_speed, t.air_accelerate, t.air_wish_cap, dt);
        } else {
            // letting go: walking stops at once; a run slides to a stop (coasting, until it has)
            const bool letting_go = wish_len < 1e-3f;
            if (!letting_go) p.coasting = false;
            else if (speed > t.walk_speed * 1.1f) p.coasting = true;
            apply_friction(p, letting_go && !p.coasting ? t.stop_friction : t.friction, dt, t);
            accelerate(p.vel, wish_dir, wish_speed, t.accelerate, dt);
            if (p.speed2d() < 1e-3f) p.coasting = false;
        }
        p.vel.y = 0;
    } else if (p.skating) {
        // hovering: held at its height; steering at a little under a run, and what's faster than that kept, with no
        // friction; letting go, a gentle drift to a stop
        p.vel.y = 0;
        const float s = p.speed2d();
        if (wish_len > 1e-3f) {
            if (s < t.skate_speed) accelerate(p.vel, wish_dir, amount * t.skate_speed, t.skate_accel, dt);
            else if (air_accelerate(p.vel, wish_dir, amount * t.skate_speed, t.air_accelerate, t.air_wish_cap * 3.0f, dt) <= 0)  // (turning, keeping it)
                air_steer(p.vel, wish_dir, t.air_steer, dt);
        } else if (s < t.skate_speed && s > 0) {
            set_speed2d(p.vel, std::fmax(0.0f, s - t.skate_drift * dt));
        }
    } else {
        // (in the air, the rate is the run's whatever you're holding: air control doesn't depend on Shift; a key the
        // cap leaves nothing for still bends your path)
        if (wish_len > 1e-3f && air_accelerate(p.vel, wish_dir, amount * t.run_speed, t.air_accelerate, t.air_wish_cap, dt) <= 0)
            air_steer(p.vel, wish_dir, t.air_steer * amount, dt);
        if (p.jetting) {
            // skating's jet: forward (where you face), up to its top speed, and a long glide down
            Vec3 h{p.vel.x, 0, p.vel.z};
            if (dot(h, fwd0) < t.skate_jet_top) h += fwd0 * (t.skate_jet * dt);
            p.vel.x = h.x, p.vel.z = h.z;
        }
        // (a dash in the air: hardly falling while it lasts, to cross a gap)
        const float g = p.jetting && p.vel.y < 0 ? t.gravity * t.skate_glide : (triple && p.safe > 0) ? t.gravity * 0.2f : t.gravity;
        p.vel.y -= g * dt * 0.5f;  // half the gravity before moving, half after (even over a tick)
    }

    // ---- move: on the ground, along it (and try stepping up too: keep whichever went further)
    Vec3 half = p.half(t);  // (ducked to go up a step under something low: the ducked hull's, from then on)
    Vec3 center = p.center(t);
    const Vec3 start = center;
    bool stepped = false;
    if (p.on_ground) {
        const Vec3 n = p.ground_normal;
        Vec3 v = onto_ground(p.vel, n);
        if (p.sliding || p.tucked) {
            // the slope pulls you along it (nothing on the flat), up to a top speed (past it, you keep what you have);
            // tucked on skates too
            const Vec3 g{0, -t.gravity, 0};
            Vec3 pull = (g - n * dot(n, g)) * dt;
            if (length(v) < t.slide_max_speed || dot(pull, v) < 0) v += pull;
        }
        Vec3 c1 = center, v1 = v;
        const bool blocked = slide_move(c1, v1, half, dt, world);
        center = c1;
        p.vel = v1;
        if (blocked) {
            // something in the way (a stair's riser?): try the step instead (up, across, back down onto something
            // walkable) and keep whichever went further
            Vec3 c2 = start, v2{v.x, 0, v.z};
            set_speed2d(v2, length(v));
            Vec3 up{0, t.step_height, 0};
            SweepHit hu = sweep_world(c2, half, up, world);
            c2 += up * hu.t;
            slide_move(c2, v2, half, dt, world);
            float drop = 0;
            bool landed_step = ground_below(c2, half, world, t.step_height + 0.05f, t, &drop);
            if (landed_step) c2.y -= drop;
            auto flat2 = [](const Vec3& a, const Vec3& b) { float dx = a.x - b.x, dz = a.z - b.z; return dx * dx + dz * dz; };
            if (landed_step && flat2(c2, start) > flat2(c1, start) + 1e-8f) {
                center = c2;
                p.vel = v2;
                stepped = true;
            }
            // (no ducking by itself to step up under a low top: taken out. It was
            // claude/cocytus's, for the playtest's note 22 (a head-bump on the train's steps):
            // there, duck yourself, or the steps' headroom is the level's to give)
        }
    }
    Vec3 fall_vel = p.vel;  // (before the move: hitting the floor mid-move clips it, and the landing needs it whole)
    if (!p.on_ground) slide_move(center, p.vel, half, dt, world);
    p.feet = center - Vec3{0, half.y, 0};

    if (p.skating) {
        // (held at its height: anything that pushed it off, it settles back to)
        p.feet.y += (p.skate_y - p.feet.y) * std::fmin(1.0f, dt * 10.0f);
        p.vel.y = 0;
    } else if (!p.on_ground) {
        const float g = p.jetting && p.vel.y < 0 ? t.gravity * t.skate_glide : (triple && p.safe > 0) ? t.gravity * 0.2f : t.gravity;
        p.vel.y -= g * dt * 0.5f;
    }

    // ---- on the ground now? (and stick to it going down slopes and steps: snap down a little)
    const bool was_on_ground = p.on_ground;
    float drop = 0;
    Vec3 gn{0, 1, 0};
    int gb = -1;
    p.impact = 0;
    bool ground = !p.skating && p.vel.y <= 1e-3f && ground_below(p.center(t), half, world, 0.06f, t, &drop, &gn, &gb);  // (rising, hovering: not yet)
    if (ground) {
        p.on_ground = true;
        p.feet.y -= drop;
    } else if (p.on_ground) {
        // went off something: down a step if there's ground within a step, otherwise falling
        if (ground_below(p.center(t), half, world, t.step_height, t, &drop, &gn, &gb)) {
            p.feet.y -= drop;
            ground = true;
            // sliding down stairs: the step's drop turns into speed (the height lost is energy kept)
            if (p.sliding && gn.y > 0.99f && drop > 0.02f) {
                float s = p.speed2d();
                set_speed2d(p.vel, std::sqrt(s * s + 2.0f * t.gravity * drop * t.slide_stair_keep));
            }
        } else {
            p.on_ground = false;
        }
    }
    if (ground) {
        p.on_world = in.world_brushes < 0 || gb < in.world_brushes;
        p.jetting = false;
        if (!was_on_ground) p.impact = std::fmax(0.0f, -dot(fall_vel, gn));  // (how hard you hit it: speed into it)
        p.vel = off_ground(p.vel, gn);  // (speed along the ground, kept as a horizontal velocity)
        p.ground_normal = gn;
        p.ground_brush = gb;
        if (!was_on_ground) {
            p.landed = true;
            // landing crouched and fast (out of a jump, a bunny hop, a fall onto a slope): straight into a slide, with
            // no tick of ground friction first
            if (can_slide && in.duck && p.ducked && !p.sliding && !(in.jump && p.auto_hop) && p.speed2d() >= t.slide_start_speed) start_slide(p, t);
        }
    }
    // a slide stepping up stairs pays for each step's height
    if (p.sliding && stepped) {
        float dh = (center.y - start.y);
        if (dh > 0.02f) {
            float s = p.speed2d(), s2 = s * s - 2.0f * t.gravity * dh;
            set_speed2d(p.vel, s2 > 0 ? std::sqrt(s2) : 0.0f);
        }
    }
    if (p.sliding && (!p.on_ground || p.speed2d() < t.slide_end_speed)) p.sliding = false;
}

}  // namespace rz
