// RZ Engine: springy bones (Milk, 2026-10-20: "would be nice and fluffy and affirming. But- it should only be the bones
// set to be springy in the VRM... If our engine could get the info of which bones those are, and use that in its own
// physics engine, that'd be awesome and make it so people don't have to make their own jiggle bones each time they
// upload a vrm"). A VRM says which of its bones swing (hair, a tail, ears, a scarf...) and how (Model::spring_joints);
// this swings them, the way VRM's own reference does (UniVRM's): each bone's tail is a weight that keeps going the way
// it was (less a little drag), is pulled back toward how the bone hangs in the pose, and down by its gravity, then
// put back at the bone's length and pushed out of the model's colliders (a sphere on the chest, say). The bone turns
// to point at it, carrying whatever hangs from it.
//
// It runs in the world, in metres, so running, turning and landing all swing them; it's scaled with the avatar, so a
// smaller one swings the way its maker set it up to at its own size. Only those something drawn hangs from swing, when
// it's told what's drawn (`only`: an avatar's hair styles, ears and tails are all in its model, one of each worn; Locus's
// plan P2, D2: her hair on chains of its own).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "../asset/model.h"
#include "../core/math.h"

namespace rz {

class SpringBones {
public:
    // after the pose (node_world: the model posed, in its own units) and before skinning. `place` puts the model in the
    // world (and sizes it: `metres_per_unit`). Only the model's springy bones, and what hangs from them, change.
    void update(const Model& m, const Mat4& place, float metres_per_unit, float dt, std::vector<Mat4>* node_world);
    void reset() { tails_.clear(); }  // (next update starts them hanging as posed: after a teleport, a new avatar)
    // which of its springy bones swing: those a drawn part's points move with, or something hanging from them does (the
    // rest stay as posed: no time spent on them). `shown`: each of the model's parts (asset/avatar_choices.h's
    // avatar_parts_shown); set again when they change. Never set: all of them swing
    void only(const Model& m, const std::vector<bool>& shown);
    // a steady push on every tail (as its gravity is: a pull a second, by its size; the wind, say): world ✎
    Vec3 force{};
    // a body gone limp (a corpse: Milk, 2026-11-07, the NPCs' tails stuck out stiff as poles from their ragdolls): 0, each
    // bone pulled back toward how it's posed as its VRM says; 1, not at all, only its gravity and `force`
    float limp = 0;
    // the ground under it (world y): no tail let below it, by its own radius (a corpse's tails lie on the floor, not in it)
    float floor_y = -1e30f;
    // a jolt (a hit): every tail given this much more of a step's going (metres, world)
    void push(const Vec3& d) {
        for (Tail& t : tails_) t.before -= d;
    }
    // a jolt to some chains only (Locus's P2 D4: one ear's twitch, `idle.txt`'s `ear` line): the tails whose bone's name
    // starts with `starts` and ends with `ends` ("ear", "_L": the left ear's, whichever ear is worn); how many it pushed
    int push_chains(const Model& m, const std::string& starts, const std::string& ends, const Vec3& d);

private:
    struct Tail {
        Vec3 now, before;  // where its tail is, and was a step ago (world)
    };
    std::vector<Tail> tails_;
    const Model* model_ = nullptr;
    Vec3 last_root_{};
    std::vector<Mat4> local_;
    std::vector<bool> moved_;
    std::vector<uint8_t> live_;  // (each of the model's springy bones: whether it swings, as only() found)
    const Model* live_for_ = nullptr;
};

}  // namespace rz
