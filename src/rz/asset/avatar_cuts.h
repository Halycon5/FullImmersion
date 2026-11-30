// RZ Engine: an avatar's parts cut into one another as its model's read (Milk, 2026-11-15: "i don't want you making a
// new faceplate variant for every single eyehole shape... the whole reason i introduced the boolean system was so that
// we'd only have one model for each faceplate, and one model for each eye hole, and they would just dynamically cut into
// whatever faceplate you were using"). The model carries each face plate once, uncut, and each eye socket shape once, as
// a cutter; this makes, as the model's read, each face plate with each shape cut out of it (core/csg.h), a part of its
// own that both choices name, so wearing any of either shows the one cut to fit.
// - A cutter is a part named "cut <what it cuts>: <its own name> [<its choices>]" ("cut face plate: oval sockets
//   [Eye sockets = Oval]"): it cuts every part whose name, its choices left off, starts with what it cuts ("face plate
//   retro [Face plate = Retro]"); each closed piece of it in turn (two eyes, or a rim and the shapes in it).
// - What it makes: "<the part>, <the cutter's own name> [<the part's choices> & <the cutter's>]" ("face plate retro, oval
//   sockets [Face plate = Retro & Eye sockets = Oval]"), the part's materials where it's the part, the cutter's on the
//   cut's walls; its new points only where it's cut (the rest the part's own). The cutters and the uncut parts are taken
//   out of the parts (never drawn); the cuts made over the job workers (core/jobs.h).
#pragma once
#include "model.h"

namespace rz {

// → how many parts it made (0: no cutters)
int avatar_cut_parts(Model* m);
// (a cutter's name → what it cuts and its own name; false if it isn't one)
bool avatar_cutter_name(const std::string& part_name, std::string* cuts, std::string* own);
// The parts avatar_cut_parts makes from parts of these names, in the order it makes them: each its name, and the part
// and the cutter it's made of (names alone: what a model will have once it's read, before it's read)
struct AvatarCutName {
    std::string name, part, cutter;
};
std::vector<AvatarCutName> avatar_cut_names(const std::vector<std::string>& names);
// ... and the names of the parts a model of parts of these names has once it's cut: its own, but its cutters and what
// they cut, then the parts made
std::vector<std::string> avatar_names_once_cut(const std::vector<std::string>& names);

}  // namespace rz
