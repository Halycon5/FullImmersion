// RZ Engine: an avatar's choices (the Design agent's): which option of each is worn, and which of the model's parts
// that shows. One place for what the player's body, the NPCs', and the other players' each did on their own.
//
// As many as an avatar has, made in the model (Milk, 2026-10-24: "We'll have to overhaul that system to include all
// your variants. Likely it'd be a good idea to make it dynamic as well to future-proof it and make it possible to keep
// adding more without manually coding each one in."):
// - A part can name its own choices, in its name (its node's, or its mesh's): "hair bob [Hair = Bob]" is an option, Bob,
//   of the choice Hair, so a new part made in the model is a new option, with nothing more to write anywhere. (Or the
//   name alone: "Hair = Bob".) One part for several options of one choice: "|" ("tufts [Arms = Classic | Bulky]"). One
//   part for two choices at once (hair made to fit one head): "&" ("hair bob long [Hair = Bob & Head shape = Long]").
// - avatar.txt's choice lines work as they did, and come first: part-named options of the same choice come after theirs.
// - Which parts show: a part no choice names, always; else only if, of every choice that names it, the option worn names
//   it ("hair bob long" shows with Hair Bob on the Long head, and not on any other). With each part named by one choice
//   (the old placeholder bot's), that's as it always was.
// - More lines an avatar.txt can have (the pack reader passes over them):
//     none Hair, Tail             those choices have a None too (last): nothing of theirs worn
//     npc Irises = Bean           what the NPC Bots may wear of a choice: one option, or several (|) at random (* any; one
//     npc Hair = None | None | Bob   named twice, twice as likely); a choice with no npc line: any of its options
//     group Face = Eyes, Irises   the customize screen's pages: a group's choices together (one in none: not offered)
//     pattern Plate pattern on plate, plate seam = Spots body-spots | Faded body-faded 1.5
//                                 a choice of patterns from the texture suite (textures\<name>.txt), worn by those of the
//                                 model's materials, over their own colour, as big as the number says (1 if it's left
//                                 out); its None first, nothing worn (Milk, 2026-10-26: "Using the procedural textures to
//                                 allow for spots, faded textures, etc."; "Procedural texture 100%"). A material named
//                                 for one also takes her own colours of it ("plate c0392b")
//     paint Dipstick on plate tip, chassis tip = White body-dip-white | Black body-dip-black
//                                 the same, but each texture laid on in its own colour, in place of theirs: the body's
//                                 ends dipped in another (Milk, 2026-10-26: "Dipstick would also be a good one"). Where two
//                                 name one material, the later line's is worn
//     colour Core colour on chassis, chassis tip = Default | Ash 0.42 0.42 0.43 | Rust @rust
//                                 a choice of colours for those materials (her colour zones: Milk, 2026-10-26, "Color
//                                 zoning and dying"), each a name and its colour (linear red, green and blue, or one of
//                                 the game's named ones, textures\palette.txt's: @rust); one with none (Default), the
//                                 model's own. A material can be followed by how much of the colour it takes ("hair mid
//                                 0.82": a darker layer stays darker). A pattern's worn over the colour picked
//     spot chest 0 1.28 0.14 0 0 1 0.15
//                                 a spot on the body for a decal: where it is (the model's own space, as its parts are),
//                                 the way out of the body there, how big a decal on it is across, and which way is up on
//                                 it (three more numbers; left out, up the body)
//     decal Chest decal at chest = Fox fox | Hazard hazard 1 0.8 0.3
//                                 a choice of decals on those spots (one, or more: "at shoulder_l, shoulder_r"), each a
//                                 name and its picture (items\decals\<picture>.png), tinted by three more numbers if
//                                 they're there (linear); its None first (Milk's list for the player model: "decal"). A
//                                 `colour` line on "decals" tints every one (the Colours page's Decal colour)
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

#include "model.h"

namespace rz {

// one clause of a part's name: a choice, and its options that wear the part
struct AvatarSpecClause {
    std::string choice;
    std::vector<std::string> options;
};
// → the clauses a part's name gives (none: it's named for no choice)
std::vector<AvatarSpecClause> avatar_part_spec(const std::string& part_name);
// the part's name without them ("hair bob"; "" for a name that's all choice: "Hair = Bob")
std::string avatar_part_base(const std::string& part_name);

struct AvatarGroup {
    std::string name;
    std::vector<std::string> choices;
};
// a choice of patterns: which of the model's materials wear the one picked, and each option's texture and size
struct AvatarPatternOption {
    std::string label, texture;
    float scale = 1;
};
struct AvatarPattern {
    std::string choice;
    std::vector<std::string> materials;
    std::vector<AvatarPatternOption> options;
    bool paint = false;  // (a `paint` line's: the texture's own colour, in place of the material's)
};
// a choice of colours: which of the model's materials take the one picked (and how much of it), each option's colour
struct AvatarColourOption {
    std::string label;
    bool own = true;    // (none: the model's own colours)
    Vec3 rgb{1, 1, 1};  // (linear)
    std::string named;  // (one of the palette's, by its name: "rust" for @rust)
};
struct AvatarColour {
    std::string choice;
    std::vector<std::pair<std::string, float>> materials;  // (each, and how much of the colour it takes)
    std::vector<AvatarColourOption> options;
};
// a spot on the body a decal goes on, and a choice of decals: its spots, and each option's picture and tint
struct AvatarSpot {
    std::string name;
    Vec3 at{}, out{0, 0, 1}, up{0, 1, 0};
    float size = 0.1f;
};
struct AvatarDecalOption {
    std::string label, image;
    Vec3 tint{1, 1, 1};
};
struct AvatarDecal {
    std::string choice;
    std::vector<std::string> spots;
    std::vector<AvatarDecalOption> options;
};
struct AvatarRules {
    std::vector<std::string> none;                                       // choices with a None (last)
    std::vector<std::pair<std::string, std::vector<std::string>>> npc;  // a choice, and the options the NPCs may wear
    std::vector<AvatarGroup> groups;                                     // the customize screen's pages
    std::vector<AvatarPattern> patterns;                                 // choices of patterns, on materials
    std::vector<AvatarColour> colours;                                   // choices of colours, on materials
    std::vector<AvatarSpot> spots;                                       // spots on the body for decals
    std::vector<AvatarDecal> decals;                                     // choices of decals, on spots
    float gibs = 0;  // `gibs <blow>`: its body comes apart at its joints from a killing blow this many healths or more (game/gibs.h); 0: never
};
AvatarRules avatar_rules_parse(const std::string& avatar_txt);
const AvatarRules& avatar_rules(const AvatarPack& pack);  // (its avatar.txt's: read once a folder)

// the choices the model's parts name, added to the pack's own, and the Nones its rules give, and its patterns' and
// decals' (None first, then their options) and colours' (their options, in order) (again: no change)
void avatar_choices_extend(const Model& m, AvatarPack* pack, const AvatarRules& rules);
void avatar_choices_extend(const Model& m, AvatarPack* pack);  // (with avatar_rules(*pack))

// which option of each of the pack's choices: the ones worn (by the choice's name; a choice not there, its first)
std::vector<int> avatar_picks(const AvatarPack& pack, const std::vector<std::pair<std::string, int>>& worn);
// an NPC's: of each choice, one its npc line allows (with none, any), at random (rand01: 0 to 1); without rand01, the
// first it allows
std::vector<int> avatar_npc_picks(const AvatarPack& pack, const AvatarRules& rules, const std::function<float()>& rand01 = {});
// one of an npc line's options that isn't a choice's (`npc pattern = ...`, `npc seam = ...`: Milk, 2026-11-20, "Make it so
// npcs can have hairs, patterns and seams"), at random (named twice, twice as likely); "" with no such line, or "none"
std::string avatar_npc_roll(const AvatarRules& rules, const std::string& name, const std::function<float()>& rand01);
// a new player's look (Milk, 2026-11-10: "players should spawn as a randomly generated sophont like all the others"): with
// nothing worn yet (`worn` empty: no saved or customized look), each choice rolled as an NPC's is (avatar_npc_picks), from
// `seed` (its own: core/rng.h), into `worn` → whether it rolled one
bool avatar_new_look(const AvatarPack& pack, const AvatarRules& rules, uint32_t seed, std::vector<std::pair<std::string, int>>* worn);
// → each of the model's parts, shown or not, for those picks
std::vector<bool> avatar_parts_shown(const Model& m, const AvatarPack& pack, const std::vector<int>& picks);
// the eyes' part, of those shown (the old placeholder bot's "eys", or the first part, or part's material, named for eyes): -1, none
// a body's glass parts (its material's name says glass: the lenses over its eyes, Milk 2026-11-16: "Put a glass layer
// over the eyes"): never drawn solid (avatar_parts_shown leaves them out), drawn as glass after everything solid
std::vector<bool> avatar_glass_parts(const Model& m);
// ---- only the pieces worn read (Milk, 2026-11-19: "avatars don't load every single possible piece, but only the selected
// pieces on the avatar"): what may be worn is, for each of the pack's choices, the options that may be (one: a body's
// look; several: the NPCs' (avatar_npc_allowed), or several looks on one model)
// - the NPCs': of each choice, the options its npc line allows (with none, every one)
std::vector<std::vector<int>> avatar_npc_allowed(const AvatarPack& pack, const AvatarRules& rules);
// - the model's parts to read, by their names in its file, for what may be worn: those shown (a part no choice names,
//   always), and of a part cut by a cutter (avatar_cuts.h), the part and the cutter
std::unordered_set<std::string> avatar_parts_to_read(const std::vector<std::string>& file_parts, const AvatarPack& pack,
                                                     const std::vector<std::vector<int>>& allowed);
// - whether a look shows a part the model hasn't read (Model::unread_parts): it's to be read again for it
bool avatar_look_unread(const Model& m, const AvatarPack& pack, const std::vector<int>& picks);
// ... of those, the ones the picks wear (a face plate's glass, filling the sockets worn: tools/avatar/core_face.py's
// socket_glass, one for each face plate and each socket shape; Milk, 2026-11-17: "The glass ought to take up the space
// that's in front of the eye cutout")
std::vector<bool> avatar_glass_parts(const Model& m, const AvatarPack& pack, const std::vector<int>& picks);
int avatar_eye_part(const Model& m, const std::vector<bool>& shown);
// what the model's materials wear of the patterns picked: a material, the texture's name and how much bigger, and
// whether it's painted on (its own colour), for each one wearing a pattern (a pattern's None, or a choice not picked:
// nothing); each material once (the last line naming it)
struct AvatarWear {
    int material = -1;
    std::string texture;
    float scale = 1;
    bool paint = false;
};
std::vector<AvatarWear> avatar_wears(const Model& m, const AvatarPack& pack, const AvatarRules& rules, const std::vector<int>& picks);
// (P24 D2: `zone`, given a `colour` line's choice, the colour of the palette slot its zone is on: null, none, and the
// option picked stands, so a look not on the palette changes nothing)
using AvatarZoneColour = std::function<const Vec3*(const std::string& choice)>;
// a material's name is one a pattern names, or her own colour of it ("plate" and "plate c0392b"; not "plate seam")
bool avatar_material_is(const std::string& material, const std::string& named);
// the colours the model's materials take for the picks: a material and its colour (linear, times how much of it the
// material takes), each material once (the last line naming it); a colour named from the palette through `named` (none
// by that name, or no `named`: not coloured)
struct AvatarTint {
    int material = -1;
    Vec3 rgb{1, 1, 1};
};
std::vector<AvatarTint> avatar_colours(const Model& m, const AvatarPack& pack, const AvatarRules& rules, const std::vector<int>& picks,
                                       const std::function<const Vec3*(const std::string&)>& named = {}, const AvatarZoneColour& zone = {});
// (P24 D2 step 3) each `colour` line's choice and the option worn of it (null: nothing picked, or a label it has no
// option for), in the lines' order: what a look is carried onto the palette from
std::vector<std::pair<std::string, const AvatarColourOption*>> avatar_colours_worn(const AvatarPack& pack, const AvatarRules& rules, const std::vector<int>& picks);

// the decals worn for the picks: each a picture at a spot (where, the ways across it, up it and out of the body, how big
// across), tinted (its option's, times a `colour` line's on "decals"; a colour named from the palette through `named`)
struct AvatarDecalOn {
    std::string image;
    Vec3 at{}, across{1, 0, 0}, up{0, 1, 0}, out{0, 0, 1};
    float size = 0.1f;
    Vec3 tint{1, 1, 1};
};
std::vector<AvatarDecalOn> avatar_decals(const AvatarPack& pack, const AvatarRules& rules, const std::vector<int>& picks,
                                         const std::function<const Vec3*(const std::string&)>& named = {}, const AvatarZoneColour& zone = {});

// the customize screen's pages: each group's choices (indices into pack.choices), then one for the rest ("More"; with
// no groups, one page, unnamed, of them all)
struct AvatarPage {
    std::string name;
    std::vector<int> choices;
};
std::vector<AvatarPage> avatar_pages(const AvatarPack& pack, const AvatarRules& rules);

}  // namespace rz
