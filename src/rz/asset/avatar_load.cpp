// RZ Engine: an avatar's model read with only the pieces that may be worn (asset/avatar_load.h)
#include "avatar_load.h"

#include "avatar_cuts.h"

namespace rz {

bool load_avatar_model(const AvatarPack& pack, const std::function<std::vector<std::vector<int>>(const AvatarPack&)>& allowed_for,
                       const std::function<bool(const std::string&)>& also, Model* out, std::string* error) {
    const std::string path = pack.dir + pack.model_file;
    ModelOptions o = pack.options;
    std::vector<std::string> names;
    if (allowed_for && model_part_names(path, &names)) {
        // (the choices as the whole model would make them, from its parts' names once cut)
        Model named;
        for (const std::string& n : avatar_names_once_cut(names)) named.parts.push_back(ModelPart{n});
        AvatarPack full = pack;
        avatar_choices_extend(named, &full);
        const std::unordered_set<std::string> read = avatar_parts_to_read(names, full, allowed_for(full));
        o.keep = [read, also](const std::string& n) { return read.count(n) > 0 || (also && also(n)); };
    }
    return load_model(path, o, out, error);
}

}  // namespace rz
