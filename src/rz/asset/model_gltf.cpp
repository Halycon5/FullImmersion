// RZ Engine: glTF, GLB and VRM models, read by cgltf (asset/model.h): load_gltf (VRM's humanoid map and spring bones too)
#include "model.h"

#include "model_internal.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <functional>
#include <memory>

#include "../core/json.h"
#include "../core/text.h"
#include "cgltf.h"

namespace rz {

using namespace model_detail;  // (what the loaders share: model_internal.h)

namespace {
// An accessor whose data is really inside its buffer (a file from anywhere can say otherwise).
bool accessor_ok(const cgltf_accessor* a, size_t max_count) {
    if (!a || a->is_sparse || a->count > max_count) return false;
    const cgltf_buffer_view* v = a->buffer_view;
    if (!v || !v->buffer || !v->buffer->data || v->has_meshopt_compression) return false;
    uint64_t elem = cgltf_calc_size(a->type, a->component_type);
    if (elem == 0) return false;
    uint64_t stride = a->stride ? a->stride : elem;
    if ((uint64_t)v->offset + v->size > v->buffer->size) return false;
    uint64_t need = a->count ? (uint64_t)a->offset + stride * (a->count - 1) + elem : 0;
    return need <= v->size;
}
}  // namespace

namespace model_detail {
bool load_gltf(const std::string& path, const ModelOptions& opts, Model* m, std::string* error) {
    cgltf_options o = {};
    cgltf_data* d = nullptr;
    if (cgltf_parse_file(&o, path.c_str(), &d) != cgltf_result_success) return *error = "it isn't a glTF or VRM file (or it's broken)", false;
    std::unique_ptr<cgltf_data, void (*)(cgltf_data*)> keep(d, cgltf_free);
    for (size_t i = 0; i < d->buffers_count; i++) {
        const char* uri = d->buffers[i].uri;
        if (uri && std::strncmp(uri, "data:", 5) != 0 && (!opts.trusted || !safe_relative(uri)))
            return *error = "the model reads data from outside itself", false;
    }
    if (cgltf_load_buffers(&o, d, path.c_str()) != cgltf_result_success) return *error = "couldn't read the model's data", false;
    if (d->nodes_count > kMaxNodes) return *error = "too many nodes", false;
    m->format = "gltf";
    const std::string dir = dir_of(path);

    // the node tree, parents first (a node met twice, or a loop, is only taken once)
    std::vector<int> index_of(d->nodes_count, -1);
    std::function<void(cgltf_node*, int, int)> add = [&](cgltf_node* n, int parent, int depth) {
        size_t ni = (size_t)(n - d->nodes);
        if (ni >= d->nodes_count || index_of[ni] >= 0 || depth > 256) return;
        ModelNode nd;
        nd.name = n->name ? n->name : "";
        nd.parent = parent;
        if (n->extras.data) nd.extras = n->extras.data;
        float mm[16];
        cgltf_node_transform_local(n, mm);
        std::memcpy(&nd.rest.m[0][0], mm, sizeof mm);
        int me = (int)m->nodes.size();
        index_of[ni] = me;
        m->nodes.push_back(nd);
        for (size_t c = 0; c < n->children_count; c++) add(n->children[c], me, depth + 1);
    };
    if (d->scene) {
        for (size_t i = 0; i < d->scene->nodes_count; i++) add(d->scene->nodes[i], -1, 0);
    } else {
        for (size_t i = 0; i < d->nodes_count; i++)
            if (!d->nodes[i].parent) add(&d->nodes[i], -1, 0);
    }

    // materials
    std::vector<int> material_of(d->materials_count + 1, -1);
    auto material_index = [&](const cgltf_material* mat) {
        size_t key = mat ? (size_t)(mat - d->materials) : d->materials_count;
        if (material_of[key] >= 0) return material_of[key];
        ModelMaterial mm;
        mm.name = mat && mat->name ? mat->name : "(none)";
        if (mat && mat->has_pbr_metallic_roughness) {
            for (int k = 0; k < 4; k++) mm.color[k] = mat->pbr_metallic_roughness.base_color_factor[k];
            mm.roughness = mat->pbr_metallic_roughness.roughness_factor, mm.metallic = mat->pbr_metallic_roughness.metallic_factor;
            const cgltf_texture* t = mat->pbr_metallic_roughness.base_color_texture.texture;
            const cgltf_image* img = t ? t->image : nullptr;
            if (img && img->buffer_view) {
                const cgltf_buffer_view* v = img->buffer_view;
                if (v->buffer && v->buffer->data && (uint64_t)v->offset + v->size <= v->buffer->size && v->size < (64u << 20)) {
                    const uint8_t* b = (const uint8_t*)v->buffer->data + v->offset;
                    mm.texture_data.assign(b, b + v->size);
                }
            } else if (img && img->uri && std::strncmp(img->uri, "data:", 5) != 0 && opts.trusted && safe_relative(img->uri)) {
                std::string uri = img->uri;
                std::vector<char> buf(uri.begin(), uri.end());
                buf.push_back(0);
                cgltf_decode_uri(buf.data());
                find_texture(dir, opts, mm.name, buf.data(), &mm);
            }
        }
        if (mat) {
            const float strength = mat->has_emissive_strength ? mat->emissive_strength.emissive_strength : 1.0f;
            for (int k = 0; k < 3; k++) mm.emissive[k] = std::max(0.0f, mat->emissive_factor[k] * strength);
        }
        if (mat && mat->alpha_mode == cgltf_alpha_mode_mask) mm.cutout = true, mm.cutoff = mat->alpha_cutoff;
        if (mat && mat->alpha_mode == cgltf_alpha_mode_blend) mm.cutout = true, mm.cutoff = 0.3f, mm.blend = true;  // (no see-through yet)
        if (mm.texture_data.empty() && mm.texture_file.empty() && !opts.texture_pattern.empty()) find_texture(dir, opts, mm.name, "", &mm);
        material_of[key] = (int)m->materials.size();
        m->materials.push_back(mm);
        return material_of[key];
    };

    auto add_joint = [&](int node_index, const Mat4& ib) {
        for (size_t j = 0; j < m->joints.size(); j++)
            if (m->joints[j].node == node_index && near_same(m->joints[j].inverse_bind, ib)) return (uint32_t)j;
        m->joints.push_back({node_index, ib});
        return (uint32_t)(m->joints.size() - 1);
    };

    for (size_t ni = 0; ni < d->nodes_count; ni++) {
        const cgltf_node* n = &d->nodes[ni];
        if (!n->mesh || index_of[ni] < 0) continue;
        std::vector<uint32_t> joint_of;
        if (n->skin) {
            const cgltf_skin* skin = n->skin;
            if (skin->joints_count == 0 || skin->joints_count > kMaxJoints) return *error = "a skin with too many (or no) joints", false;
            const cgltf_accessor* ib = skin->inverse_bind_matrices;
            if (ib && (!accessor_ok(ib, kMaxJoints) || ib->type != cgltf_type_mat4 || ib->count < skin->joints_count)) return *error = "a skin's bind matrices are broken", false;
            for (size_t j = 0; j < skin->joints_count; j++) {
                size_t jn = (size_t)(skin->joints[j] - d->nodes);
                if (jn >= d->nodes_count || index_of[jn] < 0) return *error = "a skin's joint isn't in the scene", false;
                Mat4 inv = Mat4::identity();
                if (ib) cgltf_accessor_read_float(ib, j, &inv.m[0][0], 16);
                joint_of.push_back(add_joint(index_of[jn], inv));
            }
        } else {
            joint_of.push_back(add_joint(index_of[ni], Mat4::identity()));
        }
        if (m->joints.size() > kMaxJoints) return *error = "too many joints", false;
        // (its part: known by its name whether it's read or not; read only if it's kept: ModelOptions::keep. Its joints
        // above taken all the same, so a model read for one look has the skeleton it has for another)
        const std::string pname = n->name ? n->name : (n->mesh->name ? n->mesh->name : "");
        if (std::find(m->file_parts.begin(), m->file_parts.end(), pname) == m->file_parts.end()) m->file_parts.push_back(pname);
        if (opts.keep && !opts.keep(pname)) continue;

        for (size_t pi = 0; pi < n->mesh->primitives_count; pi++) {
            const cgltf_primitive* prim = &n->mesh->primitives[pi];
            if (prim->type != cgltf_primitive_type_triangles) continue;
            if (prim->has_draco_mesh_compression) return *error = "Draco-compressed meshes aren't read yet", false;
            const cgltf_accessor* pos = cgltf_find_accessor(prim, cgltf_attribute_type_position, 0);
            if (!accessor_ok(pos, kMaxVertices)) return *error = "a mesh's positions are broken", false;
            const size_t count = pos->count;
            auto optional = [&](cgltf_attribute_type type) -> const cgltf_accessor* {
                const cgltf_accessor* a = cgltf_find_accessor(prim, type, 0);
                return a && accessor_ok(a, kMaxVertices) && a->count == count ? a : nullptr;
            };
            const cgltf_accessor* nrm = optional(cgltf_attribute_type_normal);
            const cgltf_accessor* uv = optional(cgltf_attribute_type_texcoord);
            // (a second UV: how far along its lock a hair's or a fur's point is, x, root 0 to tip 1, as the lock
            // generator writes it: asset/body_parts.h keeps it where a `part ... on` line names its material; P24 Sh1)
            const cgltf_accessor* uv1 = cgltf_find_accessor(prim, cgltf_attribute_type_texcoord, 1);
            if (uv1 && !(accessor_ok(uv1, kMaxVertices) && uv1->count == count)) uv1 = nullptr;
            // (which piece of its part each point is on, as tools/avatar numbers them: asset/avatar_pieces.h)
            const cgltf_accessor* piece = nullptr;
            for (size_t a = 0; a < prim->attributes_count; a++)
                if (prim->attributes[a].name && std::strcmp(prim->attributes[a].name, "_PIECE") == 0) piece = prim->attributes[a].data;
            if (piece && !(accessor_ok(piece, kMaxVertices) && piece->count == count)) piece = nullptr;
            if (piece && m->vertex_piece.size() < m->vertices.size()) m->vertex_piece.resize(m->vertices.size(), 0);
            const cgltf_accessor* jnt = n->skin ? optional(cgltf_attribute_type_joints) : nullptr;
            const cgltf_accessor* wgt = n->skin ? optional(cgltf_attribute_type_weights) : nullptr;
            if (m->vertices.size() + count > kMaxVertices) return *error = "too many vertices", false;
            const uint32_t base = (uint32_t)m->vertices.size();
            for (size_t i = 0; i < count; i++) {
                ModelVertex v{};
                cgltf_accessor_read_float(pos, i, v.pos, 3);
                if (nrm) cgltf_accessor_read_float(nrm, i, v.normal, 3);
                if (uv) cgltf_accessor_read_float(uv, i, v.uv, 2);
                if (uv1) {
                    float along[2] = {0, 0};
                    cgltf_accessor_read_float(uv1, i, along, 2);
                    v.mark[1] = along[0];
                }
                float total = 0;
                if (jnt && wgt) {
                    cgltf_uint ji[4] = {0, 0, 0, 0};
                    cgltf_accessor_read_uint(jnt, i, ji, 4);
                    cgltf_accessor_read_float(wgt, i, v.weights, 4);
                    for (int k = 0; k < 4; k++) {
                        if (!(v.weights[k] > 0) || ji[k] >= joint_of.size()) {
                            v.weights[k] = 0;
                            continue;
                        }
                        v.joints[k] = joint_of[ji[k]];
                        total += v.weights[k];
                    }
                }
                if (total > 0) {
                    for (float& w : v.weights) w /= total;
                } else {
                    v.joints[0] = n->skin ? add_joint(index_of[ni], Mat4::identity()) : joint_of[0];
                    v.weights[0] = 1;
                    v.weights[1] = v.weights[2] = v.weights[3] = 0;
                }
                m->vertices.push_back(v);
                if (piece) {
                    float f = 0;
                    cgltf_accessor_read_float(piece, i, &f, 1);
                    m->vertex_piece.push_back((uint16_t)std::clamp(f, 0.0f, 65535.0f));
                } else if (!m->vertex_piece.empty()) {
                    m->vertex_piece.push_back(0);
                }
            }
            ModelPart part;
            part.name = n->name ? n->name : (n->mesh->name ? n->mesh->name : "");
            part.material = material_index(prim->material);
            part.first_index = (uint32_t)m->indices.size();
            if (prim->indices) {
                if (!accessor_ok(prim->indices, kMaxIndices) || m->indices.size() + prim->indices->count > kMaxIndices) return *error = "a mesh's triangles are broken", false;
                const size_t whole = prim->indices->count - prim->indices->count % 3;
                for (size_t i = 0; i < whole; i++) {
                    size_t ix = cgltf_accessor_read_index(prim->indices, i);
                    if (ix >= count) return *error = "a triangle names a vertex that isn't there", false;
                    m->indices.push_back(base + (uint32_t)ix);
                }
            } else {
                for (size_t i = 0; i < count - count % 3; i++) m->indices.push_back(base + (uint32_t)i);
            }
            part.index_count = (uint32_t)(m->indices.size() - part.first_index);
            if (!nrm) {
                // no normals in the file: smooth ones from the faces
                for (size_t i = part.first_index; i + 2 < m->indices.size(); i += 3) {
                    ModelVertex* t[3] = {&m->vertices[m->indices[i]], &m->vertices[m->indices[i + 1]], &m->vertices[m->indices[i + 2]]};
                    Vec3 a{t[0]->pos[0], t[0]->pos[1], t[0]->pos[2]}, b{t[1]->pos[0], t[1]->pos[1], t[1]->pos[2]}, c{t[2]->pos[0], t[2]->pos[1], t[2]->pos[2]};
                    Vec3 fn = cross(b - a, c - a);
                    for (ModelVertex* v : t) v->normal[0] += fn.x, v->normal[1] += fn.y, v->normal[2] += fn.z;
                }
                for (size_t i = base; i < m->vertices.size(); i++) {
                    Vec3 nn = normalize(Vec3{m->vertices[i].normal[0], m->vertices[i].normal[1], m->vertices[i].normal[2]});
                    m->vertices[i].normal[0] = nn.x, m->vertices[i].normal[1] = nn.y, m->vertices[i].normal[2] = nn.z;
                }
            }
            if (part.index_count) m->parts.push_back(part);
        }
    }
    for (const ModelVertex& v : m->vertices)
        for (int k = 0; k < 4; k++)
            if (v.weights[k] > 0) m->nodes[m->joints[v.joints[k]].node].weighted = true;

    // a VRM's humanoid map and who made it
    const char* front = "+z";
    // (its springy bones: a JSON number, an {x, y, z} or an [x, y, z])
    auto num = [](const Json* o, const char* k, float fallback) {
        const Json* v = o ? o->get(k) : nullptr;
        return v && v->type == Json::Number ? (float)v->number : fallback;
    };
    auto vec = [&](const Json* v, Vec3 fallback) {
        if (!v) return fallback;
        if (v->type == Json::Array && v->items.size() >= 3)
            return Vec3{(float)v->items[0].number, (float)v->items[1].number, (float)v->items[2].number};
        if (v->type == Json::Object) return Vec3{num(v, "x", fallback.x), num(v, "y", fallback.y), num(v, "z", fallback.z)};
        return fallback;
    };
    auto node_of = [&](const Json* v) {
        const int n = v ? v->as_int(-1) : -1;
        return n >= 0 && (size_t)n < d->nodes_count ? index_of[(size_t)n] : -1;
    };
    std::vector<bool> springy(m->nodes.size(), false);
    auto add_spring = [&](ModelSpringJoint j) {
        // (as many as a skin may have: only those a drawn part hangs from swing, game/spring_bones.h; Design, 2026-11-08:
        // the RZ core's every option has 1,184, and past 1,024 its newest hair styles were left stiff)
        if (j.node < 0 || springy[(size_t)j.node] || m->spring_joints.size() >= kMaxJoints) return;
        springy[(size_t)j.node] = true;
        m->spring_joints.push_back(j);
    };
    for (size_t i = 0; i < d->data_extensions_count; i++) {
        const cgltf_extension& e = d->data_extensions[i];
        if (!e.name || !e.data) continue;
        if (std::strcmp(e.name, "VRMC_springBone") == 0) {
            // VRM 1.0: chains of joints, each with its own settings; the last in a chain is only its tail
            Json j;
            if (!parse_json(e.data, std::strlen(e.data), &j)) continue;
            std::vector<int> first_collider;
            if (const Json* cs = j.get("colliders"); cs && cs->type == Json::Array)
                for (const Json& c : cs->items) {
                    ModelSpringCollider mc;
                    mc.node = node_of(c.get("node"));
                    const Json* shape = c.get("shape");
                    const Json* sphere = shape ? shape->get("sphere") : nullptr;
                    const Json* capsule = shape ? shape->get("capsule") : nullptr;
                    const Json* sh = sphere ? sphere : capsule;
                    mc.offset = vec(sh ? sh->get("offset") : nullptr, Vec3{});
                    mc.radius = num(sh, "radius", 0);
                    mc.capsule = capsule != nullptr;
                    mc.tail = vec(capsule ? capsule->get("tail") : nullptr, mc.offset);
                    first_collider.push_back(mc.node >= 0 ? (int)m->spring_colliders.size() : -1);
                    if (mc.node >= 0) m->spring_colliders.push_back(mc);
                }
            std::vector<std::vector<int>> groups;
            if (const Json* gs = j.get("colliderGroups"); gs && gs->type == Json::Array)
                for (const Json& g : gs->items) {
                    groups.emplace_back();
                    if (const Json* cs = g.get("colliders"); cs && cs->type == Json::Array)
                        for (const Json& c : cs->items) {
                            const int k = c.as_int(-1);
                            if (k >= 0 && (size_t)k < first_collider.size() && first_collider[(size_t)k] >= 0) groups.back().push_back(first_collider[(size_t)k]);
                        }
                }
            if (const Json* ss = j.get("springs"); ss && ss->type == Json::Array)
                for (const Json& sp : ss->items) {
                    ModelSpringGroup g;
                    if (const Json* cg = sp.get("colliderGroups"); cg && cg->type == Json::Array)
                        for (const Json& c : cg->items) {
                            const int k = c.as_int(-1);
                            if (k >= 0 && (size_t)k < groups.size()) g.colliders.insert(g.colliders.end(), groups[(size_t)k].begin(), groups[(size_t)k].end());
                        }
                    const int group = (int)m->spring_groups.size();
                    m->spring_groups.push_back(g);
                    const Json* js = sp.get("joints");
                    if (!js || js->type != Json::Array) continue;
                    for (size_t k = 0; k < js->items.size(); k++) {
                        const Json& jt = js->items[k];
                        ModelSpringJoint mj;
                        mj.node = node_of(jt.get("node"));
                        if (k + 1 < js->items.size()) mj.tail = node_of(js->items[k + 1].get("node"));
                        else if (js->items.size() > 1) break;  // (the last: only the one before's tail)
                        mj.stiffness = num(&jt, "stiffness", 1.0f);
                        mj.gravity = num(&jt, "gravityPower", 0.0f);
                        mj.gravity_dir = vec(jt.get("gravityDir"), Vec3{0, -1, 0});
                        mj.drag = num(&jt, "dragForce", 0.5f);
                        mj.radius = num(&jt, "hitRadius", 0.0f);
                        mj.group = group;
                        if (mj.tail < 0 && mj.node >= 0) {
                            const cgltf_node& gn = d->nodes[(size_t)(std::find(index_of.begin(), index_of.end(), mj.node) - index_of.begin())];
                            if (gn.children_count) mj.tail = index_of[(size_t)(gn.children[0] - d->nodes)];
                        }
                        add_spring(mj);
                    }
                }
            continue;
        }
        const bool v1 = std::strcmp(e.name, "VRMC_vrm") == 0, v0 = std::strcmp(e.name, "VRM") == 0;
        if (!v1 && !v0) continue;
        Json j;
        if (!parse_json(e.data, std::strlen(e.data), &j)) continue;
        m->format = v1 ? "vrm 1.0" : "vrm 0.x";
        if (v0) front = "-z";  // (VRM 0.x models face -Z; 1.0 ones face +Z)
        const Json* humanoid = j.get("humanoid");
        const Json* bones = humanoid ? humanoid->get("humanBones") : nullptr;
        auto take = [&](const std::string& name, int node) {
            int b = human_bone_from_name(name);
            if (b >= 0 && node >= 0 && (size_t)node < d->nodes_count && index_of[(size_t)node] >= 0) m->bones[b] = index_of[(size_t)node];
        };
        if (bones && bones->type == Json::Object)
            for (const auto& [name, val] : bones->fields) take(name, val.get("node") ? val.get("node")->as_int(-1) : -1);
        if (bones && bones->type == Json::Array)
            for (const Json& item : bones->items)
                if (item.get("bone") && item.get("node")) take(item.get("bone")->as_string(), item.get("node")->as_int(-1));
        if (const Json* sa = v0 ? j.get("secondaryAnimation") : nullptr) {
            // VRM 0.x: groups of bones, each bone and everything under it swinging with the group's settings, its tail
            // its first child. (Its numbers are Unity's way round: z flipped.)
            std::vector<std::vector<int>> groups;
            if (const Json* cgs = sa->get("colliderGroups"); cgs && cgs->type == Json::Array)
                for (const Json& cg : cgs->items) {
                    groups.emplace_back();
                    const int node = node_of(cg.get("node"));
                    if (const Json* cs = cg.get("colliders"); node >= 0 && cs && cs->type == Json::Array)
                        for (const Json& c : cs->items) {
                            ModelSpringCollider mc;
                            mc.node = node;
                            mc.offset = vec(c.get("offset"), Vec3{});
                            mc.offset.z = -mc.offset.z;
                            mc.radius = num(&c, "radius", 0);
                            groups.back().push_back((int)m->spring_colliders.size());
                            m->spring_colliders.push_back(mc);
                        }
                }
            if (const Json* bgs = sa->get("boneGroups"); bgs && bgs->type == Json::Array)
                for (const Json& bg : bgs->items) {
                    ModelSpringGroup g;
                    if (const Json* cg = bg.get("colliderGroups"); cg && cg->type == Json::Array)
                        for (const Json& c : cg->items) {
                            const int k = c.as_int(-1);
                            if (k >= 0 && (size_t)k < groups.size()) g.colliders.insert(g.colliders.end(), groups[(size_t)k].begin(), groups[(size_t)k].end());
                        }
                    const int group = (int)m->spring_groups.size();
                    m->spring_groups.push_back(g);
                    ModelSpringJoint base;
                    base.stiffness = num(&bg, "stiffiness", 1.0f);
                    base.gravity = num(&bg, "gravityPower", 0.0f);
                    base.gravity_dir = vec(bg.get("gravityDir"), Vec3{0, -1, 0});
                    base.gravity_dir.z = -base.gravity_dir.z;
                    base.drag = num(&bg, "dragForce", 0.4f);
                    base.radius = num(&bg, "hitRadius", 0.02f);
                    base.group = group;
                    std::function<void(size_t, int)> walk = [&](size_t gi, int depth) {
                        if (depth > 64) return;
                        const cgltf_node& gn = d->nodes[gi];
                        ModelSpringJoint mj = base;
                        mj.node = index_of[gi];
                        mj.tail = gn.children_count ? index_of[(size_t)(gn.children[0] - d->nodes)] : -1;
                        add_spring(mj);
                        for (size_t c = 0; c < gn.children_count; c++) walk((size_t)(gn.children[c] - d->nodes), depth + 1);
                    };
                    if (const Json* group_bones = bg.get("bones"); group_bones && group_bones->type == Json::Array)
                        for (const Json& b : group_bones->items) {
                            const int n = b.as_int(-1);
                            if (n >= 0 && (size_t)n < d->nodes_count && index_of[(size_t)n] >= 0) walk((size_t)n, 0);
                        }
                }
        }
        if (const Json* meta = j.get("meta")) {
            if (const Json* t = meta->get(v1 ? "name" : "title")) m->title = t->as_string();
            if (v1) {
                const Json* authors = meta->get("authors");
                if (authors && authors->type == Json::Array && !authors->items.empty()) m->author = authors->items[0].as_string();
            } else if (const Json* a = meta->get("author")) {
                m->author = a->as_string();
            }
        }
    }
    return finish(*m, opts, front, error);
}
}  // namespace model_detail

bool model_part_names(const std::string& path, std::vector<std::string>* names) {
    std::string ext = path.substr(path.find_last_of('.') == std::string::npos ? path.size() : path.find_last_of('.'));
    for (char& c : ext) c = (char)std::tolower((unsigned char)c);
    if (ext != ".vrm" && ext != ".glb" && ext != ".gltf") return false;
    cgltf_options o = {};
    cgltf_data* d = nullptr;
    if (cgltf_parse_file(&o, path.c_str(), &d) != cgltf_result_success) return false;
    std::unique_ptr<cgltf_data, void (*)(cgltf_data*)> keep(d, cgltf_free);
    names->clear();
    for (size_t ni = 0; ni < d->nodes_count; ni++) {
        const cgltf_node* n = &d->nodes[ni];
        if (!n->mesh) continue;
        bool tris = false;
        for (size_t pi = 0; pi < n->mesh->primitives_count; pi++) tris = tris || n->mesh->primitives[pi].type == cgltf_primitive_type_triangles;
        const std::string pname = n->name ? n->name : (n->mesh->name ? n->mesh->name : "");
        if (tris && std::find(names->begin(), names->end(), pname) == names->end()) names->push_back(pname);
    }
    return true;
}

}  // namespace rz
