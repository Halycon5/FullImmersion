// RZ Engine: a model (an avatar, for now), read from FBX (ufbx) or from glTF / VRM (cgltf) into one form the engine
// draws and poses: skinned vertices, parts (a mesh and a material each), materials, the node tree at rest, the joints
// that move vertices, and the humanoid bones (VRM's names) the engine animates.
//
// After loading, every model is the same way round: facing -Z with +X its right and +Y up, its lowest point on y = 0
// and its hips over x = z = 0, in the file's own units (`eye_height` says how big it is; the engine sizes it to you).
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "../core/csg.h"
#include "../core/math.h"

namespace rz {

enum class HumanBone : int {
    Hips, Spine, Chest, UpperChest, Neck, Head, LeftEye, RightEye,
    LeftShoulder, LeftUpperArm, LeftLowerArm, LeftHand,
    RightShoulder, RightUpperArm, RightLowerArm, RightHand,
    LeftUpperLeg, LeftLowerLeg, LeftFoot, LeftToes,
    RightUpperLeg, RightLowerLeg, RightFoot, RightToes,
    Count
};
constexpr int kHumanBones = (int)HumanBone::Count;
const char* human_bone_name(HumanBone b);            // VRM's names: "hips", "leftUpperArm", ...
int human_bone_from_name(const std::string& name);   // (-1 if it isn't one the engine uses)

struct ModelVertex {
    float pos[3];
    float normal[3];
    float uv[2];        // (0, 0) is the picture's top left
    uint32_t joints[4];
    float weights[4];   // (summing to 1)
    // which part of a body it's on (0: none; else 1 + its place in Model::part_names) and how far along it, 0 at its
    // root to 1 at its tip: what a marking fades along (asset/body_parts.h; P24 Sh1)
    float mark[2];
};

struct ModelMaterial {
    std::string name;
    float color[4] = {1, 1, 1, 1};
    std::string texture_file;           // a picture file, or
    std::vector<uint8_t> texture_data;  // a picture's bytes (PNG) from inside the model
    bool cutout = false;                // texels with alpha under `cutoff` aren't drawn
    float cutoff = 0.5f;
    bool blend = false;                 // meant to be seen through (glTF's BLEND: a pane of glass); drawn as a cutout for now
    // the light it gives off itself (glTF's emissive colour, times its strength; linear): a lamp's face, a lit sign. Black:
    // none (Milk's Terminal Train kit: TT_Light, TT_LightOrange, TT_WarnLamp, the tail lamps)
    float emissive[3] = {0, 0, 0};
    // how rough and how metallic (glTF's factors; 1, 0 when it says none): what shines (render/skin_renderer.h's reflections)
    float roughness = 1.0f, metallic = 0.0f;
};

struct ModelPart {
    std::string name;  // its mesh's (or mesh node's) name in the file: what an avatar's toggles name
    uint32_t first_index = 0, index_count = 0;
    int material = -1;
};

struct ModelNode {
    std::string name;
    int parent = -1;        // (parents come before their children)
    Mat4 rest;              // relative to its parent, at rest
    Mat4 rest_world;        // in the model, at rest
    Quat rest_world_rot;    // the rotation alone
    bool weighted = false;  // some vertex moves with it
    bool is_bone = false;   // a bone (or a skin's joint), not a mesh or an empty
    std::string extras;     // the file's own notes on it (glTF's extras, as JSON; empty: none): a kit piece's port size, a
                            // door leaf's slide (world/kit.h)
};

struct ModelJoint {
    int node = -1;
    Mat4 inverse_bind;  // a vertex's place in the model at rest -> the node's own space
};

// ---- springy bones, as the model's own VRM sets them (hair, a tail, ears, a skirt...: VRM 0.x's secondaryAnimation,
// VRM 1.0's VRMC_springBone). Each is a node that swings on a spring, its tail lagging behind as the body moves and
// pulled back to where it hangs at rest; only these move this way (game/spring_bones.h moves them).
struct ModelSpringJoint {
    int node = -1;
    int tail = -1;            // the node at its tail (its first child, or the next in a VRM 1.0 chain); -1: none, so
    Vec3 tail_at{};           //   a little way on past its end, as VRM does (in the node's own space, at rest)
    float stiffness = 1;      // how hard it's pulled back to how it hangs (VRM's "stiffiness")
    float gravity = 0;        // how hard it's pulled down (along gravity_dir, in the model)
    Vec3 gravity_dir{0, -1, 0};
    float drag = 0.4f;        // 0..1: how much of its swing it loses each step
    float radius = 0.02f;     // how big it is, for bumping colliders (model units)
    int group = -1;           // which colliders it bumps (an index into Model::spring_groups)
};
struct ModelSpringCollider {
    int node = -1;
    Vec3 offset{};            // in the node's own space
    float radius = 0;
    bool capsule = false;     // (VRM 1.0: from offset to tail)
    Vec3 tail{};
};
struct ModelSpringGroup {
    std::vector<int> colliders;  // indices into Model::spring_colliders
};

// ---- a part of a body a marking can run along (avatar.txt's `part` lines; asset/body_parts.h; P24 Sh1): a chain of
// bones, root first (a leg, an arm, an ear, a tail), or the materials it's made of (its hair, its fur: how far along
// comes with the model, written by the lock generator)
struct ModelPartRule {
    std::string name;
    std::vector<std::string> bones;      // (a node's name, or a humanoid bone's; a last "*": on down its first children)
    std::vector<std::string> materials;  // (... or these, named as a `pattern` line names them)
};

// a piece of a body: what's modelled apart (a core, a plate, a ring of a segmented plate), a side each
struct ModelPiece {
    std::string key;    // (its part's name before any cut's ", ...", its number in the file, its side: kept in a look)
    std::string label;  // (as a player reads it: "thigh plate segmented 2 (left)")
    int side = 0;       // (0 neither, 1 left, 2 right)
    int mirror = -1;    // (its other side's place in Model::pieces, -1 none)
    Vec3 mid{};         // (the middle of its points, at rest)
};

struct Model {
    std::string format;  // "fbx", "vrm 1.0", "vrm 0.x" or "gltf"
    std::vector<ModelVertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<ModelPart> parts;
    std::vector<ModelMaterial> materials;
    std::vector<ModelNode> nodes;
    std::vector<ModelJoint> joints;
    int bones[kHumanBones];  // node per humanoid bone, or -1
    float eye_height = 0;    // the eyes' height (from the eye bones, or else near the top of the head)
    Vec3 eye{};              // where the eyes are, at rest
    float side_clear = 0;    // how far out (|x|) the body reaches where hanging arms pass it: the hips, thighs, belly
    float arm_radius = 0;    // about how thick an arm is (its forearm's half-width)
    // How far out a hanging arm has to be to miss the body (the hips, thighs, belly), by how far it's swung forward or
    // back: the least angle out from straight down (radians), at swings from arm_swing0 in steps of arm_swing_step
    // (forward positive). A wide-hipped body's arms can hang closer swung a little forward, past the front of the thighs.
    std::vector<float> arm_out;
    float arm_swing0 = 0, arm_swing_step = 0;
    float arm_out_at(float swing) const;  // (interpolated; 0 if not measured)
    Vec3 min{}, max{};       // bounds, at rest
    std::string title, author;
    // springy bones (parents before their children), and what they bump
    std::vector<ModelSpringJoint> spring_joints;
    std::vector<ModelSpringCollider> spring_colliders;
    std::vector<ModelSpringGroup> spring_groups;
    // the parts of it a marking can run along, by name (a vertex's mark[0] is 1 + its place here): asset/body_parts.h
    std::vector<std::string> part_names;
    // its pieces, each coloured on its own (asset/avatar_pieces.h; Milk, 2026-11-15: "click onto parts and color them
    // individually"): a vertex's piece is in its mark[0] too (body_parts.h's mark_piece: 1 + its place here, 0 none);
    // and, as it's read, each vertex's piece of its part as the file numbers it (cleared once the pieces are made)
    std::vector<ModelPiece> pieces;
    std::vector<uint16_t> vertex_piece;
    // its cutters' closed pieces, kept as it was read (by their own names: "oval sockets"), for what's cut after them: a
    // face plate's seams' hardware (asset/avatar_cuts.h, asset/plate_seams.h)
    std::vector<std::pair<std::string, std::vector<std::vector<CsgPoly>>>> cutters;
    // its parts as the file has them, each name once (read or not); and those it has once read and cut
    // (avatar_cut_names) that weren't read, ModelOptions::keep's left out (Milk, 2026-11-19: avatars load only the pieces
    // worn): their names, for the choices that offer them (asset/avatar_choices.h)
    std::vector<std::string> file_parts;
    std::vector<std::string> unread_parts;

    Model() { for (int& b : bones) b = -1; }
    int bone(HumanBone b) const { return bones[(int)b]; }
};

struct ModelOptions {
    // where the model's materials don't name a picture that can be found: "{material}" is the material's name; in
    // texture_base (a folder, ending in a slash), or else beside the model
    std::string texture_pattern;
    std::string texture_base;
    // humanoid bones named outright (VRM name, node name), over the ones guessed from names
    std::vector<std::pair<std::string, std::string>> bones;
    // false for a model from someone else (from the hub): nothing is read from outside the file itself
    bool trusted = true;
    // a piece of a level (Milk's Terminal Train kit, world/kit.h): kept just where the file puts it, not turned to face -Z
    // nor stood on y = 0 nor centred, since its origin means something (the rail line, a station's dock) and its snaps and
    // ports are where it joins the next piece
    bool as_is = false;
    // the body's parts a marking can run along (avatar.txt's `part` lines; a humanoid's own besides, asset/body_parts.h)
    std::vector<ModelPartRule> parts;
    // only the parts this says to keep (by their names in the file, before any cut) read; none: every one (Milk,
    // 2026-11-19: "avatars don't load every single possible piece, but only the selected pieces on the avatar")
    std::function<bool(const std::string&)> keep;
};

bool load_model(const std::string& path, const ModelOptions& opts, Model* out, std::string* error);
// The parts a model's file has, by name, each once, without reading their points (a glTF's or a VRM's; false for one it
// can't, an FBX's)
bool model_part_names(const std::string& path, std::vector<std::string>* names);

// ---- an avatar: a model and what goes with it, from a folder with an avatar.txt in it
struct AvatarChoice {
    std::string name;                               // "Ears"
    std::vector<std::string> labels;                // "Dog", "Bunny"
    std::vector<std::vector<std::string>> parts;    // per option: the parts it shows (the others' are hidden)
};

struct AvatarPack {
    std::string dir, name, credit, model_file;
    ModelOptions options;
    std::vector<AvatarChoice> choices;
};

bool load_avatar_pack(const std::string& dir, AvatarPack* out, std::string* error);

}  // namespace rz
