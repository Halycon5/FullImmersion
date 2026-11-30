// RZ Engine: models loaded for the engine (asset/model.h): load_model picks a loader by the file's extension (model_fbx.cpp,
// model_gltf.cpp; the bones and the finish in model_bones.cpp), avatar packs (avatar.txt), a model's measured reach
#define _CRT_SECURE_NO_WARNINGS  // (fopen: plain C files are fine here)
#include "model.h"

#include "avatar_cuts.h"
#include "avatar_pieces.h"
#include "body_parts.h"
#include "model_internal.h"

#include <algorithm>
#include <cstdio>
#include <sstream>
#include <utility>

#include "../core/text.h"

namespace rz {

using namespace model_detail;  // (what the loaders share: model_internal.h)

namespace {
// (only the parts `keep` keeps, by name, and only the points they use: what a loader that reads every part read)
void drop_parts(Model* m, const std::function<bool(const std::string&)>& keep) {
    bool all = true;
    for (const ModelPart& p : m->parts) all = all && keep(p.name);
    if (all) return;
    std::vector<uint32_t> to(m->vertices.size(), UINT32_MAX);
    std::vector<ModelVertex> verts;
    std::vector<uint16_t> pieces;
    std::vector<uint32_t> idx;
    std::vector<ModelPart> parts;
    for (const ModelPart& p : m->parts) {
        if (!keep(p.name)) continue;
        ModelPart q = p;
        q.first_index = (uint32_t)idx.size();
        for (uint32_t i = 0; i < p.index_count; i++) {
            const uint32_t v = m->indices[p.first_index + i];
            if (to[v] == UINT32_MAX) {
                to[v] = (uint32_t)verts.size();
                verts.push_back(m->vertices[v]);
                if (!m->vertex_piece.empty()) pieces.push_back(m->vertex_piece[v]);
            }
            idx.push_back(to[v]);
        }
        parts.push_back(q);
    }
    m->vertices = std::move(verts), m->indices = std::move(idx), m->parts = std::move(parts), m->vertex_piece = std::move(pieces);
}
}  // namespace

bool load_model(const std::string& path, const ModelOptions& opts, Model* out, std::string* error) {
    std::string err;
    Model m;
    std::string ext = lower(path.substr(path.find_last_of('.') == std::string::npos ? path.size() : path.find_last_of('.')));
    bool ok = false;
    if (ext == ".fbx") ok = load_fbx(path, opts, &m, &err);
    else if (ext == ".vrm" || ext == ".glb" || ext == ".gltf") ok = load_gltf(path, opts, &m, &err);
    else err = "the engine reads .vrm, .glb, .gltf and .fbx models";
    if (!ok) {
        if (error) *error = err;
        return false;
    }
    for (const ModelPart& p : m.parts)  // (a loader that doesn't say its file's parts: those it read)
        if (std::find(m.file_parts.begin(), m.file_parts.end(), p.name) == m.file_parts.end()) m.file_parts.push_back(p.name);
    if (opts.keep) drop_parts(&m, opts.keep);  // (a loader that reads every part: those not kept let go here)
    if (!opts.as_is) body_parts_mark(&m, body_parts_default(m, opts.parts));  // (asset/body_parts.h)
    if (!opts.as_is) avatar_cut_parts(&m);  // (each face plate cut by each eye socket shape: asset/avatar_cuts.h)
    if (!opts.as_is) avatar_pieces(&m);  // (its pieces, each coloured on its own: asset/avatar_pieces.h)
    if (opts.keep) {
        // (what it would have had, read whole and cut, that it hasn't: their names, for the choices that offer them)
        const std::vector<std::string> whole = opts.as_is ? m.file_parts : avatar_names_once_cut(m.file_parts);
        for (const std::string& n : whole) {
            bool have = false;
            for (const ModelPart& p : m.parts) have = have || p.name == n;
            if (!have) m.unread_parts.push_back(n);
        }
    }
    *out = std::move(m);
    return true;
}

// ---- avatar.txt: lines of "key value"; # starts a note
//   name RZ Core
//   credit RZ Core: Milk's
//   model model.vrm
//   textures textures/t_{material}_BaseColor.png
//   bone leftLowerLeg lowerleg_L
//   choice Ears = Dog: Dog ears | Bunny: Bunny ears 2       (each option: "label: part + part"; the first is worn)
//   part leg_l along upperleg_L > lowerleg_L > foot_L > toes_L   (what a marking runs along: asset/body_parts.h)
bool load_avatar_pack(const std::string& dir_in, AvatarPack* out, std::string* error) {
    std::string dir = dir_in;
    if (!dir.empty() && dir.back() != '/' && dir.back() != '\\') dir += '/';
    std::FILE* f = std::fopen((dir + "avatar.txt").c_str(), "r");
    if (!f) {
        if (error) *error = "no avatar.txt in " + dir;
        return false;
    }
    AvatarPack pack;
    pack.dir = dir;
    char line[1024];
    while (std::fgets(line, sizeof line, f)) {
        std::string l = trim(line);
        if (l.empty() || l[0] == '#') continue;
        size_t sp = l.find(' ');
        std::string key = l.substr(0, sp), rest = sp == std::string::npos ? std::string() : trim(l.substr(sp + 1));
        if (key == "name") pack.name = rest;
        else if (key == "credit") pack.credit = rest;
        else if (key == "model") pack.model_file = rest;
        else if (key == "textures") pack.options.texture_pattern = rest;
        else if (key == "bone") {
            size_t s2 = rest.find(' ');
            if (s2 != std::string::npos) pack.options.bones.emplace_back(rest.substr(0, s2), trim(rest.substr(s2 + 1)));
        } else if (key == "part") {
            ModelPartRule rule;
            if (body_part_parse(rest, &rule)) pack.options.parts.push_back(rule);
        } else if (key == "choice") {
            size_t eq = rest.find('=');
            if (eq == std::string::npos) continue;
            AvatarChoice c;
            c.name = trim(rest.substr(0, eq));
            std::stringstream opts(rest.substr(eq + 1));
            std::string opt;
            while (std::getline(opts, opt, '|')) {
                opt = trim(opt);
                std::string label = opt, parts = opt;
                size_t colon = opt.find(':');
                if (colon != std::string::npos) label = trim(opt.substr(0, colon)), parts = trim(opt.substr(colon + 1));
                std::vector<std::string> names;
                std::stringstream ps(parts);
                std::string pn;
                while (std::getline(ps, pn, '+'))
                    if (!trim(pn).empty()) names.push_back(trim(pn));
                c.labels.push_back(label);
                c.parts.push_back(names);
            }
            if (!c.labels.empty()) pack.choices.push_back(c);
        }
    }
    std::fclose(f);
    if (pack.model_file.empty() || !safe_relative(pack.model_file)) {
        if (error) *error = "avatar.txt needs a model line (a file in its folder)";
        return false;
    }
    if (!pack.options.texture_pattern.empty() && !safe_relative(pack.options.texture_pattern)) pack.options.texture_pattern.clear();
    pack.options.texture_base = dir;  // (avatar.txt's paths are all from its own folder)
    *out = pack;
    return true;
}

float Model::arm_out_at(float swing) const {
    if (arm_out.empty() || arm_swing_step <= 0) return 0;
    const float f = std::clamp((swing - arm_swing0) / arm_swing_step, 0.0f, (float)(arm_out.size() - 1));
    const size_t i = std::min((size_t)f, arm_out.size() - 2);
    const float k = f - (float)i;
    return arm_out[i] + (arm_out[i + 1] - arm_out[i]) * k;
}

}  // namespace rz
