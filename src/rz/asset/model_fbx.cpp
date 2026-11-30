// RZ Engine: FBX models, read by ufbx (asset/model.h): load_fbx, and a material's picture found beside the model
#define _CRT_SECURE_NO_WARNINGS  // (fopen: plain C files are fine here)
#include "model.h"

#include "model_internal.h"

#include <algorithm>
#include <cstdio>
#include <functional>
#include <memory>
#include <utility>

#include "../core/text.h"
#include "ufbx.h"

namespace rz {

using namespace model_detail;  // (what the loaders share: model_internal.h)

namespace {
bool file_exists(const std::string& path) {
    if (path.empty()) return false;
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::fclose(f);
    return true;
}

Mat4 to_mat4(const ufbx_matrix& u) {
    Mat4 r = Mat4::identity();
    for (int c = 0; c < 4; c++) {
        r.m[c][0] = (float)u.cols[c].x;
        r.m[c][1] = (float)u.cols[c].y;
        r.m[c][2] = (float)u.cols[c].z;
    }
    return r;
}
}  // namespace

namespace model_detail {
// A material's picture: the file it names (beside the model, or as the file says), else the avatar's pattern.
void find_texture(const std::string& model_dir, const ModelOptions& opts, const std::string& material, const std::string& named,
                  ModelMaterial* out) {
    std::vector<std::string> tries;
    if (!named.empty()) {
        std::string base = file_part(named);
        tries.push_back(model_dir + base);
        tries.push_back(model_dir + "textures/" + base);
        if (opts.trusted && safe_relative(named)) tries.push_back(model_dir + named);
    }
    if (!opts.texture_pattern.empty()) {
        std::string p = opts.texture_pattern;
        size_t at = p.find("{material}");
        if (at != std::string::npos) p.replace(at, 10, material);
        if (safe_relative(p)) tries.push_back((opts.texture_base.empty() ? model_dir : opts.texture_base) + p);
    }
    for (const std::string& t : tries)
        if (file_exists(t)) {
            out->texture_file = t;
            return;
        }
}

bool load_fbx(const std::string& path, const ModelOptions& opts, Model* m, std::string* error) {
    ufbx_load_opts o = {};
    o.target_axes = ufbx_axes_right_handed_y_up;
    o.target_unit_meters = 1.0f;
    o.inherit_mode_handling = UFBX_INHERIT_MODE_HANDLING_COMPENSATE;
    o.generate_missing_normals = true;
    o.ignore_animation = true;
    o.load_external_files = false;
    ufbx_error err;
    ufbx_scene* scene = ufbx_load_file(path.c_str(), &o, &err);
    if (!scene) {
        char buf[512];
        ufbx_format_error(buf, sizeof buf, &err);
        *error = buf;
        return false;
    }
    std::unique_ptr<ufbx_scene, void (*)(ufbx_scene*)> keep(scene, ufbx_free_scene);
    m->format = "fbx";
    if (scene->nodes.count > kMaxNodes) return *error = "too many nodes", false;

    // the node tree, parents first
    std::vector<int> index_of(scene->nodes.count, -1);
    std::function<void(ufbx_node*, int)> add = [&](ufbx_node* n, int parent) {
        ModelNode nd;
        nd.name = n->name.data;
        nd.parent = parent;
        nd.rest = to_mat4(n->node_to_parent);
        nd.is_bone = n->bone != nullptr;
        int me = (int)m->nodes.size();
        index_of[n->typed_id] = me;
        m->nodes.push_back(nd);
        for (size_t i = 0; i < n->children.count; i++) add(n->children.data[i], me);
    };
    add(scene->root_node, -1);

    // materials, as the meshes use them
    std::vector<int> material_of(scene->materials.count, -1);
    const std::string dir = dir_of(path);
    int none_index = -1;
    auto material_index = [&](ufbx_material* mat) {
        if (!mat) {
            if (none_index < 0) {
                ModelMaterial none;
                none.name = "(none)";
                none_index = (int)m->materials.size();
                m->materials.push_back(none);
            }
            return none_index;
        }
        int& slot = material_of[mat->typed_id];
        if (slot >= 0) return slot;
        ModelMaterial mm;
        mm.name = mat->name.data;
        ufbx_vec4 c = mat->pbr.base_color.has_value ? mat->pbr.base_color.value_vec4 : ufbx_vec4{0.8, 0.8, 0.8, 1};
        float f = mat->pbr.base_factor.has_value ? (float)mat->pbr.base_factor.value_real : 1.0f;
        mm.color[0] = (float)c.x * f;
        mm.color[1] = (float)c.y * f;
        mm.color[2] = (float)c.z * f;
        mm.color[3] = 1;
        ufbx_texture* t = mat->pbr.base_color.texture ? mat->pbr.base_color.texture : mat->fbx.diffuse_color.texture;
        if (t && t->content.size > 0 && t->content.size < (64u << 20)) {
            const uint8_t* b = (const uint8_t*)t->content.data;
            mm.texture_data.assign(b, b + t->content.size);
        } else {
            find_texture(dir, opts, mm.name, t ? std::string(t->relative_filename.data) : std::string(), &mm);
        }
        if (!mm.texture_data.empty() || !mm.texture_file.empty())
            for (int k = 0; k < 3; k++) mm.color[k] = 1;  // (the picture is the colour; FBX's 0.8 "diffuse" isn't meant)
        slot = (int)m->materials.size();
        m->materials.push_back(mm);
        return slot;
    };

    std::vector<uint32_t> tri(64);
    for (size_t ni = 0; ni < scene->nodes.count; ni++) {
        ufbx_node* node = scene->nodes.data[ni];
        ufbx_mesh* mesh = node->mesh;
        if (!mesh || mesh->num_triangles == 0) continue;
        // its joints: the skin's clusters, or the node itself
        std::vector<uint32_t> joint_of;
        ufbx_skin_deformer* skin = mesh->skin_deformers.count ? mesh->skin_deformers.data[0] : nullptr;
        auto add_joint = [&](int node_index, const Mat4& ib) {
            for (size_t j = 0; j < m->joints.size(); j++)
                if (m->joints[j].node == node_index && near_same(m->joints[j].inverse_bind, ib)) return (uint32_t)j;
            m->joints.push_back({node_index, ib});
            return (uint32_t)(m->joints.size() - 1);
        };
        if (skin) {
            for (size_t c = 0; c < skin->clusters.count; c++) {
                ufbx_skin_cluster* cl = skin->clusters.data[c];
                int bn = cl->bone_node ? index_of[cl->bone_node->typed_id] : index_of[node->typed_id];
                joint_of.push_back(add_joint(bn, cl->bone_node ? to_mat4(cl->geometry_to_bone) : to_mat4(node->geometry_to_node)));
                if (cl->bone_node && cl->num_weights > 0) m->nodes[bn].weighted = true;
            }
        } else {
            joint_of.push_back(add_joint(index_of[node->typed_id], to_mat4(node->geometry_to_node)));
            m->nodes[index_of[node->typed_id]].weighted = true;
        }
        if (m->joints.size() > kMaxJoints) return *error = "too many joints", false;
        if (tri.size() < mesh->max_face_triangles * 3) tri.resize(mesh->max_face_triangles * 3);

        for (size_t pi = 0; pi < mesh->material_parts.count; pi++) {
            const ufbx_mesh_part& part = mesh->material_parts.data[pi];
            if (part.num_triangles == 0) continue;
            ufbx_material* mat = part.index < mesh->materials.count ? mesh->materials.data[part.index] : nullptr;
            int mi = material_index(mat);
            std::vector<ModelVertex> verts;
            verts.reserve(part.num_triangles * 3);
            for (size_t fi = 0; fi < part.face_indices.count; fi++) {
                ufbx_face face = mesh->faces.data[part.face_indices.data[fi]];
                uint32_t nt = ufbx_triangulate_face(tri.data(), tri.size(), mesh, face);
                for (uint32_t k = 0; k < nt * 3; k++) {
                    uint32_t ix = tri[k];
                    ModelVertex v{};
                    ufbx_vec3 p = mesh->vertex_position.values.data[mesh->vertex_position.indices.data[ix]];
                    v.pos[0] = (float)p.x, v.pos[1] = (float)p.y, v.pos[2] = (float)p.z;
                    if (mesh->vertex_normal.exists) {
                        ufbx_vec3 nn = mesh->vertex_normal.values.data[mesh->vertex_normal.indices.data[ix]];
                        v.normal[0] = (float)nn.x, v.normal[1] = (float)nn.y, v.normal[2] = (float)nn.z;
                    }
                    if (mesh->vertex_uv.exists) {
                        ufbx_vec2 uv = mesh->vertex_uv.values.data[mesh->vertex_uv.indices.data[ix]];
                        v.uv[0] = (float)uv.x;
                        v.uv[1] = 1.0f - (float)uv.y;  // (FBX's origin is the bottom left)
                    }
                    if (skin) {
                        uint32_t vi = mesh->vertex_indices.data[ix];
                        const ufbx_skin_vertex& sv = skin->vertices.data[vi];
                        float total = 0;
                        int got = 0;
                        for (uint32_t w = 0; w < sv.num_weights && got < 4; w++) {
                            const ufbx_skin_weight& sw = skin->weights.data[sv.weight_begin + w];
                            if (sw.weight <= 0 || sw.cluster_index >= joint_of.size()) continue;
                            v.joints[got] = joint_of[sw.cluster_index];
                            v.weights[got] = (float)sw.weight;
                            total += (float)sw.weight;
                            got++;
                        }
                        if (total > 0) {
                            for (int w = 0; w < got; w++) v.weights[w] /= total;
                        } else {
                            v.joints[0] = add_joint(index_of[node->typed_id], to_mat4(node->geometry_to_node));
                            v.weights[0] = 1;
                        }
                    } else {
                        v.joints[0] = joint_of[0];
                        v.weights[0] = 1;
                    }
                    verts.push_back(v);
                }
            }
            if (verts.empty()) continue;
            if (m->vertices.size() + verts.size() > kMaxVertices || m->indices.size() + verts.size() > kMaxIndices) return *error = "too many vertices", false;
            // shared corners made one vertex again
            std::vector<uint32_t> idx(verts.size());
            ufbx_vertex_stream stream = {verts.data(), verts.size(), sizeof(ModelVertex)};
            ufbx_error gerr;
            size_t unique = ufbx_generate_indices(&stream, 1, idx.data(), idx.size(), nullptr, &gerr);
            if (unique == 0) return *error = "couldn't index a mesh", false;
            ModelPart mp;
            mp.name = node->name.data;
            mp.material = mi;
            mp.first_index = (uint32_t)m->indices.size();
            mp.index_count = (uint32_t)idx.size();
            uint32_t base = (uint32_t)m->vertices.size();
            m->vertices.insert(m->vertices.end(), verts.begin(), verts.begin() + (long)unique);
            for (uint32_t i : idx) m->indices.push_back(base + i);
            if (mesh->reversed_winding)
                for (size_t i = mp.first_index; i + 2 < m->indices.size(); i += 3) std::swap(m->indices[i + 1], m->indices[i + 2]);
            m->parts.push_back(mp);
        }
    }
    return finish(*m, opts, "+z", error);
}
}  // namespace model_detail

}  // namespace rz
