// RZ Engine: player movement, the Source way.
//
// What makes Source movement feel like itself, kept here on purpose:
// - Ground: friction first, then acceleration toward where you want to go, capped at a top speed (a projection: only
//   speed in the wished direction counts against the cap).
// - Air: the same acceleration, but the cap on the wished direction is tiny (30 units/s). Turning while strafing keeps
//   the wished direction nearly perpendicular to your velocity, so the cap barely applies and each tick adds speed:
//   air strafing, and bunny hopping (jumping as you land skips friction).
// - Sliding along what you hit (the velocity loses only the part going into the surface), stepping up stairs, ducking
//   (and ducking in the air pulls your legs up, so a ledge just too high can be cleared).
// - Slopes: walkable up to about 45 degrees; steeper ones aren't ground, so you slide down them (and can surf them).
//
// The polish:
// - Walking is the default and stops almost at once when you let go. Hold Shift to run; letting go of a run slides
//   you to a stop the way Source does.
// - Crouch while going fast (running, or landing crouched out of a jump or a bunny hop) to slide: it starts with a
//   kick and keeps your momentum a while before friction builds; a slope pulls you along it, and down stairs every
//   step's drop turns into speed (the height you lose is energy you keep).
// - On the ground, speed is speed along the ground: walking up a slope isn't slower than across it.
//
// Climbing, in climb.cpp: each mouse button is a hand. Press it (or keep it held: a free hand held down catches the
// first hold that comes in reach, so a ledge below you can be caught as you drop past it) looking near something within
// reach to hold on: anywhere on a handhold (a grippable brush), or the edge of a climbable one's ledge (only what's
// tagged; core/brush.h). The aim is magnetic: it takes the nearest hold to the middle of the screen and the ring on
// screen sits where the hand will hold. Arms are stretchy springs a hand that takes hold at speed swings you around it
// rather than stopping you, the arm reels back to its length (W pulls you up, S lets you down), and letting go keeps
// whatever speed the swing gave you. Holding drains a hand's grip (one hand alone much faster than two); empty, it lets
// go. Space or pulling up (W) at a ledge hauls you over it; Space anywhere else kicks you off, adding to your speed.
//
// Three ways to move (picked in the inventory for now):
// - **Basic:** all of the above: running, sliding, bunny hopping.
// - **Skating** ("sorta like how the mechs in Zone of the Enders moves. Sorta floaty, like you have jets on your feet"):
//   walk, run and jump as usual, but no hopping by holding Space and no sliding. Space, then Space again in the air:
//   you skate, hovering at that height. Within five feet of the ground (the world's, not a prop's) it lasts as long as
//   you like; higher, its fuel runs out in about seven seconds and you drop (back near the ground, it's full again).
//   Skating, you steer at a little less than a run, but whatever speed you came in with you keep, with no friction.
//   Running on the ground, you skate along it: much quicker to speed up, much more slidey. Crouching in the air: a jet
//   forward and a long fall, gliding; crouching on the ground: down low, and no friction at all. (Space again while
//   skating: you drop ✎.)
// - **Triple jump and dash** ("Think the hunter triple jump from Destiny 2, with a little jet"): jump, then twice more
//   in the air, each a little jet toward where you're going; the jumps come back the moment you're on the ground (the
//   world's, not a prop's). Crouch: a dash where you're going, a moment of not being hurt, and a slide along the ground
//   (much faster than a slide, with much more friction); in the air it crosses a gap; up, it's weaker. Two charges,
//   each back after a short while.
// In interference areas sliding has more friction and a bunny hop keeps less speed; skating always burns fuel (seven
// seconds, even near the ground; faster away from it) and crouching on the ground is only a little slippery; triple
// jumping and dashing are much the same.
//
// Units are metres and seconds. Source's constants are in Source units (1 unit = 0.01905 m); the numbers marked ✎ are
// Claude's first guesses, to tune by feel.
#pragma once
#include <vector>

#include "../core/collide.h"

namespace rz {

constexpr float kUnit = 0.01905f;  // one Source unit, in metres

enum class MoveProfile { Basic, Skate, Triple };
const char* profile_name(MoveProfile p);

struct MoveTuning {
    float walk_speed = 150 * kUnit;       // ✎ 2.9 m/s
    float run_speed = 320 * kUnit;        // Shift (6.1 m/s, Source's top ground speed)
    float duck_speed = 85 * kUnit;        // ✎ crouch-walking (1.6 m/s)
    float accelerate = 10.0f;             // ground (sv_accelerate)
    float air_accelerate = 10.0f;         // air (sv_airaccelerate)
    float air_wish_cap = 30 * kUnit;      // the air cap on the wished direction: what makes strafing work
    // (at bunny-hop speeds, A stopped moving you while D still did. Source's cap is measured against
    // your own velocity: once your path runs even a degree or two to one side of where you look, your speed that way
    // is already past 30 units and that side's key adds nothing. Held anyway, it now bends your path that way, keeping
    // your speed, so no key is ever dead; the strafing that gains speed is untouched)
    float air_steer = 2.5f;               // ✎ that bend, as a sideways push (m/s squared)
    float friction = 4.0f;                // sv_friction (running, and letting go of a run)
    float stop_friction = 16.0f;          // ✎ letting go while walking: a stop in under a tenth of a second
    float stop_speed = 100 * kUnit;       // below this, friction acts as if at this speed (stops you cleanly)
    float gravity = 800 * kUnit;          // 15.24 m/s/s
    float jump_speed = 301.993f * kUnit;  // sqrt(2 * 800 * 57): a 57 unit (1.09 m) jump
    float step_height = 18 * kUnit;       // stairs you walk up without jumping
    Vec3 hull_half{16 * kUnit, 36 * kUnit, 16 * kUnit};       // standing: 32 x 72 x 32
    Vec3 duck_hull_half{16 * kUnit, 18 * kUnit, 16 * kUnit};  // ducked: 32 x 36 x 32
    float eye_height = 64 * kUnit;        // above the feet
    float duck_eye_height = 28 * kUnit;
    float walkable_normal_y = 0.7f;       // steeper than ~45.6 degrees isn't ground
    // sliding (friction as sliding friction: a deceleration of grip x gravity, whatever your speed, so a fast slide
    // stays fast for longer; the grip starts nearly nothing and builds after a moment)
    float slide_start_speed = 240 * kUnit;  // ✎ how fast you need to be going to start one (4.6 m/s)
    float slide_end_speed = 90 * kUnit;     // ✎ it ends below this (1.7 m/s, a crouch-walk)
    float slide_grip_start = 0.02f;         // ✎ friction coefficient as it starts (0.3 m/s lost a second)
    float slide_grip_end = 0.14f;           // ✎ once it's built up (2.1 m/s lost a second on the flat)
    float slide_grace = 0.8f;               // ✎ seconds of keeping your momentum before the grip builds
    float slide_grip_ramp = 1.2f;           // ✎ seconds for it to build
    float slide_boost = 1.5f;               // ✎ the kick as a slide starts (m/s)
    float slide_boost_cooldown = 2.0f;      // ✎ seconds before another slide gets one
    float slide_max_speed = 40.0f;          // ✎ slopes stop adding speed past this (m/s); momentum beyond it is kept
    float slide_stair_keep = 0.85f;         // ✎ how much of each step's drop becomes speed going down stairs
    // climbing (all ✎)
    float reach = 1.8f;              // how far from your eyes a hand can take hold
    float grab_assist = 0.22f;       // how far off its hand's aim point the aim finds a hold (radians: 12.6 deg)
    float hand_spread = 0.1f;        // each hand aims this far to its side of the middle (radians: 5.7 deg)
    float hands_apart = 0.35f;       // and the two don't pick holds closer together than this (m)
    float ledge_band = 0.45f;        // how near the top edge counts as holding the ledge
    float arm_rest = 0.45f;          // an arm's length, eyes to hand, hanging easy
    float hang_off = 0.45f;          // you hang this far out from the face you hold (not under a ledge's overhang)
    float arm_short = 0.15f;         // pulled up (W)
    float arm_long = 1.5f;           // let down (S)
    float arm_max = 2.7f;            // stretched past this, the hand lets go
    float arm_spring = 90.0f;        // how hard a stretched arm pulls back (per metre of stretch, per second squared)
    float arm_damping = 4.0f;        // along the arm only, so a swing keeps its speed across it (per second)
    float arm_reel = 1.3f;           // how fast an arm gets back to its length (and W and S reel it) (m/s)
    float swing_pump = 5.0f;         // A and D push you sideways while hanging (m/s squared)
    float hang_drag = 0.8f;          // a swing dies away slowly (per second)
    float grip_drain_one = 0.22f;    // grip used a second, holding with one hand (about four and a half seconds)
    float grip_drain_two = 0.07f;    // ... with both (about fourteen seconds)
    float grip_regen = 0.35f;        // grip back a second, a free hand in the air
    float grip_regen_ground = 0.9f;  // ... standing on the ground
    float grip_min = 0.05f;          // a hand this tired can't take hold
    float grip_catch_min = 0.3f;     // ... or catch a hold on its own (held down), once it has slipped
    float regrab_wait = 0.4f;        // after letting go (a kick, a hop), a held-down hand won't catch the same hold for this long (s)
    float mantle_time = 0.55f;       // hauling yourself over a ledge (seconds)
    float wall_jump_out = 1.5f;      // kicking off (added to your speed): away from the wall,
    float wall_jump_up = 5.5f;       // up,
    float wall_jump_look = 4.0f;     // and where you're looking (m/s)
    float ledge_hop = 7.0f;          // Space at a ledge too narrow to stand on: a hop straight up, to the next (m/s)
    float wall_jump_cost = 0.15f;    // grip it costs each hand
    // skating (all ✎)
    float skate_speed = 4.6f;        // steering speed while hovering (a little under a run)
    float skate_accel = 7.0f;        // ... how quickly you get to it
    float skate_drift = 1.2f;        // letting go while hovering, slower than steering: a gentle stop (m/s squared)
    float skate_near = 1.524f;       // the ground this close below (five feet): the fuel lasts
    float skate_fuel = 7.0f;         // seconds of it, higher up
    float skate_far_burn = 1.6f;     // in an interference area, how much faster it burns away from the ground
    float skate_run_accel = 30.0f;   // running on the ground, skating: much quicker to speed up,
    float skate_run_speed = 8.5f;    // faster,
    float skate_run_friction = 0.6f; // and much more slidey (friction)
    float skate_crouch_friction_iz = 2.0f;  // crouched on the ground in an interference area: only a little slippery (half a run's)
    float skate_jet = 14.0f;         // crouching in the air: a jet forward (m/s squared)
    float skate_jet_top = 17.0f;     // ... up to this fast (horizontally)
    float skate_glide = 1.0f;        // and gravity this much of itself while you fall (crouching
                                     // "should still be effected by gravity": all of it now, the jets only push)
    // crouched on the ground, skating: tucked down on your knees
    // no friction, the jets pushing where you steer, and gravity pulling
    // you down a slope (and slowing you up one) as a slide's does
    float skate_tuck_push = 8.0f;    // ✎ the jets' push (m/s squared)
    float skate_tuck_top = 13.0f;    // ✎ ... up to this fast (a slope can take you faster)
    // triple jump and dash (all ✎)
    int air_jumps = 2;               // after the jump from the ground
    float air_jump_speed = 4.6f;     // each air jump's upward speed (m/s)
    float air_jump_jet = 2.2f;       // ... and its push toward where you're going
    int dash_charges = 2;
    float dash_recharge = 1.8f;      // seconds for a charge to come back
    float dash_speed = 13.5f;        // m/s along where you're going
    float dash_up = 0.3f;            // how much of looking up it takes (weaker upward)
    float dash_safe = 0.3f;          // seconds you can't be hurt
    float dash_slide_decel = 22.0f;  // the slide after it: much more friction than a slide (m/s squared, down to a run)
    // interference areas (✎)
    float iz_slide_grip = 2.5f;      // sliding friction this many times over
    float iz_hop_keep = 0.85f;       // a bunny hop keeps this share of its speed over a walk
    // swimming (game/water.h; all ✎): deep enough, you swim where you look (Space up, crouch down), the water holding
    // you up with your head out at rest, slowing you
    float swim_depth = 0.62f;        // this much of you under (off the ground: 0.35): swimming
    float swim_speed = 3.0f;         // m/s
    float swim_fast = 4.6f;          // ... with Shift
    float swim_accel = 6.0f;
    float swim_drag = 1.6f;          // speed lost a second (a share of it)
    float swim_float = 0.8f;         // at rest, this much of you under
    float swim_buoy = 14.0f;         // how hard it holds you there (m/s squared per share off it)
    float swim_climb = 5.4f;         // Space at the edge: up out of it (m/s)
};

// Something a hand holds.
struct Grip {
    Vec3 point{};          // where
    Vec3 normal{};         // the surface's outward direction there (a ledge: its face)
    bool ledge = false;    // the edge of a top (can be hauled over)
    float top = 0;         // a ledge: the height of its top
    int brush = -1;
};

struct Hand {
    bool holding = false;
    Grip grip;
    Vec3 let_go{};         // the last hold it let go of, and how long until it can catch it again on its own
    float let_go_wait = 0;
    float rest = 0.45f;    // the arm's length right now (it reels toward arm_rest, or what W and S ask)
    float stamina = 1.0f;  // grip, 0..1
};

struct MoveInput {
    float forward = 0;   // -1..1
    float side = 0;      // -1..1 (right is +)
    bool jump = false;   // held
    bool duck = false;   // held
    bool run = false;    // held (Shift)
    bool grab[2] = {false, false};  // held: the left hand, the right (mouse buttons)
    float yaw = 0;       // where you're facing (radians; 0 looks down -Z)
    float pitch = 0;     // up is positive
    bool interference = false;  // in an interference area (game/areas.h)
    int world_brushes = -1;     // the world's brushes are the first this many (past them: props); -1: all of them
    float water = 0;            // how much of you is under water (0..1: game/water.h)
};

struct Player {
    Vec3 feet{};          // the bottom middle of the hull
    Vec3 vel{};           // on the ground: horizontal, and as fast as you're going along the ground
    bool on_ground = false;
    Vec3 ground_normal{0, 1, 0};
    int ground_brush = -1;   // which brush you stand on (the caller knows which are the world's, which are props)
    float impact = 0;        // the tick you land: how fast you hit the ground (your speed into it, m/s)
    bool ducked = false;
    bool sliding = false;
    float slide_time = 0;       // how long this slide has gone
    float boost_cooldown = 0;   // until the next slide gets a kick
    bool coasting = false;   // let go of a run: friction as running, all the way to a stop
    bool jump_held = false;  // (a jump needs the key pressed again, unless auto-hop is on)
    bool duck_held = false;
    bool landed = false;     // came down onto the ground last tick
    bool grab_held[2] = {false, false};
    Hand hands[2];
    bool mantling = false;   // being hauled over a ledge
    float mantle_t = 0;
    Vec3 mantle_from{}, mantle_to{};
    // (hauling over: where the hands are planted on the ledge, and which way is out from it; a
    // ledge-mount as Overgrowth's)
    Vec3 mantle_hand[2]{};
    Vec3 mantle_out{0, 0, 1};
    bool auto_hop = true;    // holding jump hops on landing (the "polish": no frame-perfect timing for bunny hops)
    MoveProfile profile = MoveProfile::Basic;
    bool skating = false;    // (skating) hovering
    float skate_y = 0;       // ... at this height (your feet)
    float fuel = 7.0f;       // ... seconds of it left
    bool jetting = false;    // (skating) crouched in the air: the jet on
    bool tucked = false;     // (skating) crouched on the ground: tucked, on your knees
    bool tuck_push = false;  // ... the jets pushing (you're steering)
    bool on_world = false;   // standing on the world (not a prop)
    int air_jumps = 0;       // (triple jump) left
    int dash_charges = 2;    // (dash) left
    float dash_recharge = 0; // ... until the next comes back
    float dash_slide = 0;    // > 0: sliding out of a dash
    float safe = 0;          // > 0: can't be hurt (a dash)
    bool swimming = false;   // (in water: game/water.h)
    Vec3 half(const MoveTuning& t) const { return ducked ? t.duck_hull_half : t.hull_half; }
    Vec3 center(const MoveTuning& t) const { return feet + Vec3{0, half(t).y, 0}; }
    float eye(const MoveTuning& t) const { return ducked ? t.duck_eye_height : t.eye_height; }
    float speed2d() const;
    bool climbing() const { return hands[0].holding || hands[1].holding || mantling; }
};

// One fixed tick of movement.
void move_player(Player& p, const MoveInput& in, float dt, const std::vector<Brush>& world, const MoveTuning& t = {});

// Climbing (climb.cpp).
// Which holds count: none lower than min_y, none on the brush `skip` (what you're standing on).
struct GripRule {
    float min_y = -1e30f;
    int skip = -1;
};
// What a hand would hold, looking from eye along dir (a unit vector): a grippable surface, or a climbable one's ledge.
bool find_grip(const std::vector<Brush>& world, const Vec3& eye, const Vec3& dir, const MoveTuning& t, Grip* out, const GripRule* rule = nullptr);
// Each hand's own magnetic aim the left hand aims a little left of where you look, the right a little right, and they
// don't pick the same hold if there's another. A holding hand's hold is the other's to avoid; what you stand on, and
// anything well below your middle, isn't a hold to take. ok[h]: hand h has a hold in reach.
void hand_aims(const Player& p, const MoveInput& in, const std::vector<Brush>& world, const MoveTuning& t, Grip out[2], bool ok[2]);
// The same, magnetic: if dir itself finds nothing, the nearest hold within grab_assist of it (not within `apart` of
// `avoid`, if given).
bool aim_grip(const std::vector<Brush>& world, const Vec3& eye, const Vec3& dir, const MoveTuning& t, Grip* out,
              const Vec3* avoid = nullptr, float apart = 0, const GripRule* rule = nullptr);
// Take hold, let go, and tire: once a tick, before moving.
void update_hands(Player& p, const MoveInput& in, float dt, const std::vector<Brush>& world, const MoveTuning& t);
// A tick of hanging on, climbing or hauling over (when climbing()).
// Hauling over a ledge (Overgrowth's): your feet's path, `u` of the way through (0..1). A moment
// gathering (a little dip, swinging in), the pull (up to the ledge's height, the body swinging out from the wall as
// the arms take it), then the step over (onto the top, a small hop as the knee comes up), easing in and out.
Vec3 mantle_feet(const Vec3& from, const Vec3& to, const Vec3& out, float u);
void climb_move(Player& p, const MoveInput& in, bool jump_pressed, float dt, const std::vector<Brush>& world, const MoveTuning& t);
// (look_dir, the way you're looking, is core/math.h's.)

// The pieces (exposed for the tests).
void apply_friction(Player& p, float friction, float dt, const MoveTuning& t);
void accelerate(Vec3& vel, const Vec3& wish_dir, float wish_speed, float accel, float dt);
// (→ the speed it added along wish_dir: 0 when the cap leaves nothing)
float air_accelerate(Vec3& vel, const Vec3& wish_dir, float wish_speed, float accel, float cap, float dt);
// A held key that air_accelerate left nothing for: the horizontal velocity turned toward wish_dir's side, its speed
// kept (`push`: as a sideways push of this many m/s squared; the faster you go, the gentler the bend).
void air_steer(Vec3& vel, const Vec3& wish_dir, float push, float dt);
// Move a box through the world for dt, sliding along what it hits. → whether it hit anything.
bool slide_move(Vec3& center, Vec3& vel, const Vec3& half, float dt, const std::vector<Brush>& world);
// Is there walkable ground just under this box? (its distance down to it, and the ground's normal)
bool ground_below(const Vec3& center, const Vec3& half, const std::vector<Brush>& world, float probe, const MoveTuning& t,
                  float* drop = nullptr, Vec3* normal = nullptr, int* brush = nullptr);

// Your body's size: the hull, your eyes, the step you walk up and how far you reach all scale with your
// height; speeds and the jump don't (✎: the same rules at every size). The defaults above are Source's
// player, 1.37 m tall.
constexpr float kMinHeight = 0.3048f, kMaxHeight = 2.4384f;  // 1 ft, 8 ft
MoveTuning tuning_for_height(float height, const MoveTuning& base = {});

}  // namespace rz
