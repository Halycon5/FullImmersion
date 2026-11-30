// RZ Engine: the parts of a body a marking runs along (asset/body_parts.h; P24 Sh1; Milk, 2026-11-11: "a fade on the leg
// between to colors, or the arms"): a `part` line read, a humanoid's own parts, and every vertex's part and how far along
#include "body_parts.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <sstream>
#include <utility>

#include "../core/text.h"
#include "avatar_choices.h"

namespace rz {

namespace {

// (a name as loosely as it's written: "Upper Leg L", "upperleg_L", "upper-leg.l" all one)
std::string loose(const std::string& s) {
    std::string out;
    for (char c : s)
        if (c != ' ' && c != '_' && c != '-' && c != '.') out += (char)std::tolower((unsigned char)c);
    return out;
}

// (a humanoid bone as a `part` line may write it: VRM's name, or its side last or first: "upper leg l", "l upper leg")
bool names_bone(const std::string& word, HumanBone b) {
    const std::string vrm = loose(human_bone_name(b));
    if (word == vrm) return true;
    for (const char* side : {"left", "right"}) {
        if (vrm.rfind(side, 0) != 0) continue;
        const std::string rest = vrm.substr(std::string(side).size()), s1(1, side[0]);
        if (word == rest + s1 || word == s1 + rest || word == rest + side) return true;
    }
    return false;
}

// the node a `part` line's bone names: a node by its name, a humanoid bone, then either written loosely (-1: none)
int find_bone(const Model& m, const std::string& name) {
    for (int i = 0; i < (int)m.nodes.size(); i++)
        if (m.nodes[(size_t)i].name == name) return i;
    const int vrm = human_bone_from_name(name);
    if (vrm >= 0 && m.bones[vrm] >= 0) return m.bones[vrm];
    const std::string word = loose(name);
    if (word.empty()) return -1;
    for (int i = 0; i < (int)m.nodes.size(); i++)
        if (loose(m.nodes[(size_t)i].name) == word) return i;
    for (int b = 0; b < kHumanBones; b++)
        if (m.bones[b] >= 0 && names_bone(word, (HumanBone)b)) return m.bones[b];
    return -1;
}

// a chain of bones at rest: where each starts, which way it runs and how long, and how far along the chain it starts
struct Chain {
    int part = 0;
    std::vector<int> nodes;
    std::vector<Vec3> at, way;
    std::vector<float> len, before;
    float total = 0;
};

}  // namespace

bool body_part_parse(const std::string& rest_in, ModelPartRule* out) {
    const std::string rest = trim(rest_in);
    // (its name, then "along" and bones with > between, or "on" and materials with commas)
    for (const char* word : {" along ", " on "}) {
        const size_t at = rest.find(word);
        if (at == std::string::npos) continue;
        ModelPartRule rule;
        rule.name = trim(rest.substr(0, at));
        const bool along = word[1] == 'a';
        std::stringstream list(rest.substr(at + std::string(word).size()));
        std::string one;
        while (std::getline(list, one, along ? '>' : ','))
            if (!trim(one).empty()) (along ? rule.bones : rule.materials).push_back(trim(one));
        if (rule.name.empty() || rule.name.find(' ') != std::string::npos || (rule.bones.empty() && rule.materials.empty())) return false;
        *out = rule;
        return true;
    }
    return false;
}

std::vector<ModelPartRule> body_parts_default(const Model& m, const std::vector<ModelPartRule>& file) {
    using B = HumanBone;
    struct Own {
        const char* name;
        std::vector<B> bones;
    };
    const Own own[] = {{"leg_l", {B::LeftUpperLeg, B::LeftLowerLeg, B::LeftFoot, B::LeftToes}},
                       {"leg_r", {B::RightUpperLeg, B::RightLowerLeg, B::RightFoot, B::RightToes}},
                       {"arm_l", {B::LeftUpperArm, B::LeftLowerArm, B::LeftHand}},
                       {"arm_r", {B::RightUpperArm, B::RightLowerArm, B::RightHand}},
                       {"torso", {B::Hips, B::Spine, B::Chest, B::UpperChest}},
                       {"head", {B::Neck, B::Head}}};
    std::vector<ModelPartRule> out = file;
    const auto named = [&](const std::string& name) {
        for (const ModelPartRule& r : file)
            if (r.name == name) return true;
        return false;
    };
    for (const Own& o : own) {
        ModelPartRule rule;
        rule.name = o.name;
        for (B b : o.bones)
            if (m.bone(b) >= 0) rule.bones.push_back(human_bone_name(b));
        if (!rule.bones.empty() && !named(rule.name)) out.push_back(rule);
    }
    // ---- its tails and its ears, by their bones' names ✎ (tools/avatar's kit names them so: "tailfoxc1" off the hips,
    // "earfox1_L" off the head): every chain that starts one, down its first children, each kind it can wear the one part
    if (m.bone(B::Hips) < 0) return out;
    const auto starts = [&](int node, const char* word) { return node >= 0 && loose(m.nodes[(size_t)node].name).rfind(word, 0) == 0; };
    for (int i = 0; i < (int)m.nodes.size(); i++) {
        const std::string& name = m.nodes[(size_t)i].name;
        const int parent = m.nodes[(size_t)i].parent;
        ModelPartRule rule;
        if (starts(i, "tail") && !starts(parent, "tail")) rule.name = "tail";
        else if (starts(i, "ear") && !starts(parent, "ear")) {
            const char side = name.size() > 2 && std::string("_.- ").find(name[name.size() - 2]) != std::string::npos ? (char)std::tolower((unsigned char)name.back()) : ' ';
            if (side != 'l' && side != 'r') continue;
            rule.name = side == 'l' ? "ear_l" : "ear_r";
        } else continue;
        if (named(rule.name)) continue;
        rule.bones = {name, "*"};
        out.push_back(rule);
    }
    return out;
}

void body_parts_mark(Model* mp, const std::vector<ModelPartRule>& rules) {
    Model& m = *mp;
    m.part_names.clear();
    if (rules.empty()) {
        for (ModelVertex& v : m.vertices) v.mark[0] = v.mark[1] = 0;
        return;
    }
    const auto id_of = [&](const std::string& name) {
        for (size_t i = 0; i < m.part_names.size(); i++)
            if (m.part_names[i] == name) return (int)i + 1;
        m.part_names.push_back(name);
        return (int)m.part_names.size();
    };
    // ---- the rules: a material's part, and the chains (a bone in two: the first that names it)
    std::vector<int> material_part(m.materials.size(), 0);
    std::vector<Chain> chains;
    std::vector<std::pair<int, int>> in_chain(m.nodes.size(), {-1, -1});  // (a node: its chain, and its place in it)
    for (const ModelPartRule& rule : rules) {
        const int id = id_of(rule.name);
        for (size_t mi = 0; mi < m.materials.size(); mi++)
            for (const std::string& named : rule.materials)
                if (avatar_material_is(m.materials[mi].name, named)) material_part[mi] = id;
        Chain ch;
        ch.part = id;
        for (size_t bi = 0; bi < rule.bones.size(); bi++) {
            if (rule.bones[bi] == "*" && bi + 1 == rule.bones.size() && !ch.nodes.empty()) {
                // (on down its first children to the tip)
                for (int cur = ch.nodes.back(), steps = 0; steps < (int)m.nodes.size(); steps++) {
                    int child = -1;
                    for (int i = cur + 1; i < (int)m.nodes.size() && child < 0; i++)
                        if (m.nodes[(size_t)i].parent == cur) child = i;
                    if (child < 0 || in_chain[(size_t)child].first >= 0) break;
                    ch.nodes.push_back(child), cur = child;
                }
                break;
            }
            const int n = find_bone(m, rule.bones[bi]);
            if (n >= 0 && in_chain[(size_t)n].first < 0 && std::find(ch.nodes.begin(), ch.nodes.end(), n) == ch.nodes.end()) ch.nodes.push_back(n);
        }
        if (ch.nodes.empty()) continue;
        for (size_t k = 0; k < ch.nodes.size(); k++) in_chain[(size_t)ch.nodes[k]] = {(int)chains.size(), (int)k};
        chains.push_back(ch);
    }
    // ---- whose a bone is: its own chain's, or its nearest parent's that's in one (parents come before their children)
    std::vector<std::pair<int, int>> owner(m.nodes.size(), {-1, -1});
    for (size_t i = 0; i < m.nodes.size(); i++) {
        const int p = m.nodes[i].parent;
        owner[i] = in_chain[i].first >= 0 ? in_chain[i] : p >= 0 && p < (int)i ? owner[(size_t)p] : std::pair<int, int>{-1, -1};
    }
    // ---- where every vertex is at rest, its material, and the bone that moves it most
    std::vector<Mat4> jm(m.joints.size());
    for (size_t j = 0; j < m.joints.size(); j++) jm[j] = m.nodes[(size_t)m.joints[j].node].rest_world * m.joints[j].inverse_bind;
    std::vector<int> material_of(m.vertices.size(), -1);
    for (const ModelPart& part : m.parts)
        for (size_t k = part.first_index; k < (size_t)part.first_index + part.index_count && k < m.indices.size(); k++)
            if (m.indices[k] < m.vertices.size()) material_of[m.indices[k]] = part.material;
    std::vector<Vec3> at(m.vertices.size());
    std::vector<int> bone(m.vertices.size(), -1);
    for (size_t i = 0; i < m.vertices.size(); i++) {
        const ModelVertex& v = m.vertices[i];
        Vec3 p{};
        int most = 0;
        for (int k = 0; k < 4; k++) {
            if (!(v.weights[k] > 0) || v.joints[k] >= jm.size()) continue;
            p += mat_point(jm[v.joints[k]], Vec3{v.pos[0], v.pos[1], v.pos[2]}) * v.weights[k];
            if (v.weights[k] > v.weights[most]) most = k;
        }
        at[i] = p;
        if (v.weights[most] > 0 && v.joints[most] < m.joints.size()) bone[i] = m.joints[v.joints[most]].node;
    }
    // ---- each chain at rest: bone to bone, and its last as far as what it holds reaches, toward the middle of its own
    for (Chain& ch : chains) {
        const size_t n = ch.nodes.size();
        ch.at.resize(n), ch.way.resize(n), ch.len.assign(n, 0.0f), ch.before.assign(n, 0.0f);
        for (size_t k = 0; k < n; k++) ch.at[k] = mat_origin(m.nodes[(size_t)ch.nodes[k]].rest_world);
        for (size_t k = 0; k + 1 < n; k++) {
            const Vec3 d = ch.at[k + 1] - ch.at[k];
            ch.len[k] = length(d);
            ch.way[k] = ch.len[k] > 1e-6f ? d * (1.0f / ch.len[k]) : Vec3{0, 1, 0};
        }
    }
    {
        std::vector<Vec3> own(chains.size()), all(chains.size());
        std::vector<int> own_n(chains.size(), 0), all_n(chains.size(), 0);
        const auto last_of = [&](size_t i) -> int {  // (the chain whose last bone holds this vertex: -1, none)
            if (bone[i] < 0) return -1;
            // (a vertex a material's part has, the hair's, isn't on the chain: it doesn't stretch its reach)
            if (material_of[i] >= 0 && material_of[i] < (int)material_part.size() && material_part[(size_t)material_of[i]] > 0) return -1;
            const std::pair<int, int> o = owner[(size_t)bone[i]];
            return o.first >= 0 && o.second + 1 == (int)chains[(size_t)o.first].nodes.size() ? o.first : -1;
        };
        for (size_t i = 0; i < m.vertices.size(); i++) {
            const int c = last_of(i);
            if (c < 0) continue;
            all[(size_t)c] += at[i], all_n[(size_t)c]++;
            if (bone[i] == chains[(size_t)c].nodes.back()) own[(size_t)c] += at[i], own_n[(size_t)c]++;
        }
        for (size_t c = 0; c < chains.size(); c++) {
            Chain& ch = chains[c];
            const size_t k = ch.nodes.size() - 1;
            Vec3 d = k > 0 ? ch.way[k - 1] : Vec3{0, 1, 0};
            const Vec3 mid = own_n[c] ? own[c] * (1.0f / (float)own_n[c]) : all_n[c] ? all[c] * (1.0f / (float)all_n[c]) : ch.at[k];
            // (toward the middle of its own, unless that's back the way the chain came: then on the way it was going)
            if (length(mid - ch.at[k]) > 1e-5f && (k == 0 || dot(normalize(mid - ch.at[k]), d) > -0.5f)) d = normalize(mid - ch.at[k]);
            ch.way[k] = d;
        }
        for (size_t i = 0; i < m.vertices.size(); i++) {
            const int c = last_of(i);
            if (c < 0) continue;
            Chain& ch = chains[(size_t)c];
            const size_t k = ch.nodes.size() - 1;
            ch.len[k] = std::max(ch.len[k], dot(at[i] - ch.at[k], ch.way[k]));
        }
        for (Chain& ch : chains) {
            ch.total = 0;
            for (size_t k = 0; k < ch.nodes.size(); k++) ch.before[k] = ch.total, ch.total += ch.len[k];
        }
    }
    // ---- every vertex: its material's part, with the along it came with; or its bone's chain, and its place along it
    for (size_t i = 0; i < m.vertices.size(); i++) {
        ModelVertex& v = m.vertices[i];
        const int by_material = material_of[i] >= 0 && material_of[i] < (int)material_part.size() ? material_part[(size_t)material_of[i]] : 0;
        if (by_material > 0) {
            v.mark[0] = (float)by_material;
            v.mark[1] = std::isfinite(v.mark[1]) ? std::clamp(v.mark[1], 0.0f, 1.0f) : 0.0f;
            continue;
        }
        v.mark[0] = v.mark[1] = 0;
        if (bone[i] < 0) continue;
        const std::pair<int, int> o = owner[(size_t)bone[i]];
        if (o.first < 0) continue;
        const Chain& ch = chains[(size_t)o.first];
        const size_t k = (size_t)o.second;
        const float t = std::clamp(dot(at[i] - ch.at[k], ch.way[k]), 0.0f, ch.len[k]);
        v.mark[0] = (float)ch.part;
        v.mark[1] = ch.total > 1e-6f ? std::clamp((ch.before[k] + t) / ch.total, 0.0f, 1.0f) : 0.0f;
    }
}

const char* body_part_area(const std::string& name) {
    auto has = [&](const char* w) { return name.find(w) != std::string::npos; };
    if (has("tail")) return "Tail";
    if (has("hair") || has("head") || has("ear") || has("face") || has("neck") || has("eye") || has("muzzle") || has("cheek")) return "Head";
    if (has("arm") || has("hand") || has("shoulder") || has("paw_f")) return "Arms";
    if (has("leg") || has("foot") || has("thigh") || has("shin") || has("hock")) return "Legs";
    return "Torso";
}

int body_part_id(const Model& m, const std::string& name) {
    for (size_t i = 0; i < m.part_names.size(); i++)
        if (m.part_names[i] == name) return (int)i + 1;
    return 0;
}

std::vector<int> body_part_counts(const Model& m) {
    std::vector<int> out(m.part_names.size() + 1, 0);
    for (const ModelVertex& v : m.vertices) {
        const int p = mark_part(v);
        if (p >= 0 && p < (int)out.size()) out[(size_t)p]++;
    }
    return out;
}

void body_part_reach(const Model& m, int part, float* least, float* most) {
    float lo = 1e30f, hi = -1e30f;
    for (const ModelVertex& v : m.vertices)
        if (mark_part(v) == part) lo = std::min(lo, v.mark[1]), hi = std::max(hi, v.mark[1]);
    if (lo > hi) lo = hi = 0;
    *least = lo, *most = hi;
}

}  // namespace rz
