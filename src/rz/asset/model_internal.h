// RZ Engine: what the model loaders share (asset/model.h is their face): the limits on a model from anywhere, a path's and
// a matrix's checks, the finish every loader ends with (model_bones.cpp), a material's picture (model_fbx.cpp), and the
// loaders themselves (model_fbx.cpp, model_gltf.cpp), which load_model (model.cpp) picks between. Not for the game.
#pragma once
#include <algorithm>
#include <cmath>
#include <sstream>
#include <string>

#include "model.h"

namespace rz::model_detail {

// limits on a model from anywhere (a 4 GB file of nonsense shouldn't take the engine down)
constexpr size_t kMaxVertices = 4'000'000;
constexpr size_t kMaxIndices = 12'000'000;
constexpr size_t kMaxNodes = 20'000;
constexpr size_t kMaxJoints = 4'096;

// A relative path inside a folder: no climbing out of it, no drive or root.
inline bool safe_relative(const std::string& rel) {
    if (rel.empty() || rel[0] == '/' || rel[0] == '\\' || rel.find(':') != std::string::npos) return false;
    std::string s = rel;
    std::replace(s.begin(), s.end(), '\\', '/');
    std::stringstream in(s);
    std::string piece;
    while (std::getline(in, piece, '/'))
        if (piece == "..") return false;
    return true;
}

inline bool near_same(const Mat4& a, const Mat4& b) {
    float scale = 0, diff = 0;
    for (int c = 0; c < 4; c++)
        for (int r = 0; r < 4; r++) {
            scale = std::max(scale, std::fabs(a.m[c][r]));
            diff = std::max(diff, std::fabs(a.m[c][r] - b.m[c][r]));
        }
    return diff <= 1e-5f * std::max(1.0f, scale);
}

// After loading: the bones, then turned to face -Z, stood on y = 0 with the hips over the middle, and measured.
bool finish(Model& m, const ModelOptions& opts, const char* default_front_z, std::string* error);
// A material's picture: the file it names (beside the model, or as the file says), else the avatar's pattern.
void find_texture(const std::string& model_dir, const ModelOptions& opts, const std::string& material, const std::string& named,
                  ModelMaterial* out);
bool load_fbx(const std::string& path, const ModelOptions& opts, Model* m, std::string* error);
bool load_gltf(const std::string& path, const ModelOptions& opts, Model* m, std::string* error);

}  // namespace rz::model_detail
