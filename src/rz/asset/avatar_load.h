// RZ Engine: an avatar's model read with only the pieces that may be worn. The RZ core's file has every face plate,
// socket, hair, ear, tail and plate in it, 1.25 million triangles cut and made whole; a body wears a few of them. Its
// parts' names are read first (model_part_names: no points), the pack's choices made from them as the whole model would
// make them (avatar_choices_extend), and only the parts what may be worn shows are read (ModelOptions::keep); the rest are
// named in the model's unread_parts, so the choices still offer them, and a look that shows one has the model read again
// for it (avatar_look_unread).
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "avatar_choices.h"
#include "model.h"

namespace rz {

// `allowed_for`: what may be worn, of the pack's choices as the whole model would make them (asset/avatar_choices.h);
// `also`: any other part to read, by its name in the file (an armour's core). A model its parts can't be named in
// without reading (an FBX's): read whole.
bool load_avatar_model(const AvatarPack& pack, const std::function<std::vector<std::vector<int>>(const AvatarPack&)>& allowed_for,
                       const std::function<bool(const std::string&)>& also, Model* out, std::string* error);

}  // namespace rz
