// RZ Engine: a loaded model's humanoid bones (asset/model.h): their names, guessed from a model's names and its tree; and
// finish(): what every loader ends with (the bones, the model turned, stood and measured)
#include "model.h"

#include "model_internal.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <functional>
#include <initializer_list>

#include "../core/text.h"

namespace rz {

using namespace model_detail;  // (what the loaders share: model_internal.h)

namespace {
const char* kBoneNames[kHumanBones] = {
    "hips", "spine", "chest", "upperChest", "neck", "head", "leftEye", "rightEye",
    "leftShoulder", "leftUpperArm", "leftLowerArm", "leftHand",
    "rightShoulder", "rightUpperArm", "rightLowerArm", "rightHand",
    "leftUpperLeg", "leftLowerLeg", "leftFoot", "leftToes",
    "rightUpperLeg", "rightLowerLeg", "rightFoot", "rightToes",
};

// ---- the humanoid bones, guessed from names (FBX, and glTF without a VRM map). Names vary wildly ("Left arm",
// "LeftArm", "Arm_L", "J_Bip_L_UpperArm", "mixamorig:LeftArm"), so the guess also goes by the tree: legs hang under
// the hips, arms under the chest, and where a name could be either ("leg"), its place in the chain decides.
struct NameInfo {
    std::string base;  // lowercase, no side, no separators: "upperarm"
    int side = 0;      // 0: none; 1: left; 2: right
    bool numbered = false;  // ".001" on the end (Blender's copies)
};

NameInfo name_info(const std::string& raw) {
    NameInfo info;
    std::string s = lower(raw);
    size_t colon = s.find_last_of(":|");
    if (colon != std::string::npos) s = s.substr(colon + 1);
    for (const char* prefix : {"mixamorig", "valvebiped.bip01_", "bip01_", "bip01 ", "bip001 ", "bip001_", "def-", "def_", "j_bip_", "j_sec_", "j_adj_"})
        if (s.rfind(prefix, 0) == 0) s = s.substr(std::strlen(prefix));
    // ".001"
    size_t dot = s.find_last_of('.');
    if (dot != std::string::npos && dot + 1 < s.size() && std::all_of(s.begin() + (long)dot + 1, s.end(), [](char c) { return std::isdigit((unsigned char)c); })) {
        info.numbered = true;
        s = s.substr(0, dot);
    }
    // words
    std::vector<std::string> words;
    std::string w;
    for (char c : s) {
        if (c == ' ' || c == '_' || c == '.' || c == '-') {
            if (!w.empty()) words.push_back(w), w.clear();
        } else {
            w += c;
        }
    }
    if (!w.empty()) words.push_back(w);
    for (size_t i = 0; i < words.size(); i++) {
        std::string& x = words[i];
        if (x == "l" || x == "left") { info.side = 1; continue; }
        if (x == "r" || x == "right") { info.side = 2; continue; }
        if (x.rfind("left", 0) == 0 && x.size() > 4) { info.side = 1; x = x.substr(4); }
        else if (x.rfind("right", 0) == 0 && x.size() > 5) { info.side = 2; x = x.substr(5); }
        info.base += x;
    }
    return info;
}

bool has_any(const std::string& s, std::initializer_list<const char*> parts) {
    for (const char* p : parts)
        if (s.find(p) != std::string::npos) return true;
    return false;
}

void guess_bones(Model& m) {
    const int n = (int)m.nodes.size();
    std::vector<NameInfo> info(n);
    std::vector<int> depth(n, 0);
    for (int i = 0; i < n; i++) {
        info[i] = name_info(m.nodes[i].name);
        depth[i] = m.nodes[i].parent >= 0 ? depth[m.nodes[i].parent] + 1 : 0;
    }
    auto under = [&](int node, int ancestor) {
        for (int p = m.nodes[node].parent; p >= 0; p = m.nodes[p].parent)
            if (p == ancestor) return true;
        return false;
    };
    // the best node under `from` (at most `levels` below it) that `ok` accepts: nearest first, then weighted, then
    // unnumbered
    auto best = [&](int from, int levels, const std::function<bool(int)>& ok) {
        int pick = -1;
        auto score = [&](int i) { return (depth[i] * 4) + (m.nodes[i].weighted ? 0 : 2) + (info[i].numbered ? 1 : 0); };
        for (int i = 0; i < n; i++) {
            if (!m.nodes[i].is_bone) continue;
            if (from >= 0 && (!under(i, from) || depth[i] - depth[from] > levels)) continue;
            if (!ok(i)) continue;
            if (pick < 0 || score(i) < score(pick)) pick = i;
        }
        return pick;
    };
    auto set = [&](HumanBone b, int node) {
        if (m.bones[(int)b] < 0 && node >= 0) m.bones[(int)b] = node;
    };
    const int deep = 1 << 20;

    int hips = m.bone(HumanBone::Hips);
    if (hips < 0) hips = best(-1, deep, [&](int i) { const auto& b = info[i].base; return info[i].side == 0 && (b == "hips" || b == "hip" || b == "pelvis"); });
    if (hips < 0) return;
    set(HumanBone::Hips, hips);

    for (int side = 1; side <= 2; side++) {
        const bool left = side == 1;
        auto H = [&](HumanBone l, HumanBone r) { return left ? l : r; };
        auto sided = [&](int i) { return info[i].side == side; };
        // legs
        int upper_leg = m.bone(H(HumanBone::LeftUpperLeg, HumanBone::RightUpperLeg));
        if (upper_leg < 0) upper_leg = best(hips, 3, [&](int i) { return sided(i) && (has_any(info[i].base, {"upleg", "upperleg", "thigh"}) || info[i].base == "leg"); });
        set(H(HumanBone::LeftUpperLeg, HumanBone::RightUpperLeg), upper_leg);
        if (upper_leg >= 0) {
            int lower_leg = m.bone(H(HumanBone::LeftLowerLeg, HumanBone::RightLowerLeg));
            if (lower_leg < 0) lower_leg = best(upper_leg, 2, [&](int i) { return has_any(info[i].base, {"lowerleg", "knee", "shin", "calf", "leg"}); });
            if (lower_leg < 0) lower_leg = best(upper_leg, 1, [&](int) { return true; });
            set(H(HumanBone::LeftLowerLeg, HumanBone::RightLowerLeg), lower_leg);
            if (lower_leg >= 0) {
                int foot = m.bone(H(HumanBone::LeftFoot, HumanBone::RightFoot));
                if (foot < 0) foot = best(lower_leg, 3, [&](int i) { return has_any(info[i].base, {"foot", "ankle"}); });
                if (foot < 0) foot = best(lower_leg, 1, [&](int) { return true; });
                set(H(HumanBone::LeftFoot, HumanBone::RightFoot), foot);
                if (foot >= 0) set(H(HumanBone::LeftToes, HumanBone::RightToes), best(foot, 2, [&](int i) { return has_any(info[i].base, {"toe"}); }));
            }
        }
        // arms
        auto in_leg = [&](int i) {
            int a = m.bone(HumanBone::LeftUpperLeg), b = m.bone(HumanBone::RightUpperLeg);
            return (a >= 0 && (i == a || under(i, a))) || (b >= 0 && (i == b || under(i, b)));
        };
        int shoulder = m.bone(H(HumanBone::LeftShoulder, HumanBone::RightShoulder));
        if (shoulder < 0) shoulder = best(hips, 8, [&](int i) { return sided(i) && !in_leg(i) && has_any(info[i].base, {"shoulder", "clavicle", "collar"}); });
        set(H(HumanBone::LeftShoulder, HumanBone::RightShoulder), shoulder);
        int upper_arm = m.bone(H(HumanBone::LeftUpperArm, HumanBone::RightUpperArm));
        if (upper_arm < 0 && shoulder >= 0) upper_arm = best(shoulder, 2, [&](int i) { return has_any(info[i].base, {"arm"}) && !has_any(info[i].base, {"fore", "lower"}); });
        if (upper_arm < 0 && shoulder >= 0) upper_arm = best(shoulder, 1, [&](int) { return true; });
        if (upper_arm < 0) upper_arm = best(hips, 9, [&](int i) { return sided(i) && !in_leg(i) && (info[i].base == "upperarm" || info[i].base == "arm"); });
        set(H(HumanBone::LeftUpperArm, HumanBone::RightUpperArm), upper_arm);
        if (upper_arm >= 0) {
            int lower_arm = m.bone(H(HumanBone::LeftLowerArm, HumanBone::RightLowerArm));
            if (lower_arm < 0) lower_arm = best(upper_arm, 2, [&](int i) { return has_any(info[i].base, {"lowerarm", "forearm", "elbow", "arm"}); });
            if (lower_arm < 0) lower_arm = best(upper_arm, 1, [&](int) { return true; });
            set(H(HumanBone::LeftLowerArm, HumanBone::RightLowerArm), lower_arm);
            if (lower_arm >= 0) {
                int hand = m.bone(H(HumanBone::LeftHand, HumanBone::RightHand));
                if (hand < 0) hand = best(lower_arm, 2, [&](int i) { return has_any(info[i].base, {"hand", "wrist"}); });
                if (hand < 0) hand = best(lower_arm, 1, [&](int) { return true; });
                set(H(HumanBone::LeftHand, HumanBone::RightHand), hand);
            }
        }
    }

    // the spine: the chain from the hips up to where the arms (or shoulders) hang
    int la = m.bone(HumanBone::LeftShoulder) >= 0 ? m.bone(HumanBone::LeftShoulder) : m.bone(HumanBone::LeftUpperArm);
    int ra = m.bone(HumanBone::RightShoulder) >= 0 ? m.bone(HumanBone::RightShoulder) : m.bone(HumanBone::RightUpperArm);
    int top = -1;
    if (la >= 0 && ra >= 0) {
        // their nearest common ancestor
        for (int p = m.nodes[la].parent; p >= 0 && top < 0; p = m.nodes[p].parent)
            if (ra == p || under(ra, p)) top = p;
    } else if (la >= 0 || ra >= 0) {
        top = m.nodes[la >= 0 ? la : ra].parent;
    }
    if (top >= 0 && under(top, hips)) {
        std::vector<int> chain;  // hips (exclusive) -> top (inclusive)
        for (int p = top; p >= 0 && p != hips; p = m.nodes[p].parent) chain.push_back(p);
        std::reverse(chain.begin(), chain.end());
        if (!chain.empty()) set(HumanBone::Spine, chain[0]);
        if (chain.size() >= 2) set(HumanBone::Chest, chain[1]);
        if (chain.size() >= 3) set(HumanBone::UpperChest, chain.back());
        int neck = m.bone(HumanBone::Neck);
        if (neck < 0) neck = best(top, 2, [&](int i) { return info[i].side == 0 && has_any(info[i].base, {"neck"}); });
        set(HumanBone::Neck, neck);
        int head = m.bone(HumanBone::Head);
        if (head < 0) head = best(neck >= 0 ? neck : top, 2, [&](int i) { return info[i].side == 0 && has_any(info[i].base, {"head"}) && !has_any(info[i].base, {"end", "top"}); });
        set(HumanBone::Head, head);
        if (head >= 0) {
            for (int side = 1; side <= 2; side++)
                set(side == 1 ? HumanBone::LeftEye : HumanBone::RightEye,
                    best(head, 3, [&](int i) { return info[i].side == side && info[i].base.rfind("eye", 0) == 0 && info[i].base.size() <= 4; }));
        }
    }
}

void compute_rest_world(Model& m) {
    for (ModelNode& nd : m.nodes) {
        nd.rest_world = nd.parent >= 0 ? m.nodes[nd.parent].rest_world * nd.rest : nd.rest;
        nd.rest_world_rot = quat_from_mat(nd.rest_world);
    }
}

void compute_bounds(Model& m) {
    std::vector<Mat4> jm(m.joints.size());
    for (size_t j = 0; j < m.joints.size(); j++) jm[j] = m.nodes[m.joints[j].node].rest_world * m.joints[j].inverse_bind;
    Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    for (const ModelVertex& v : m.vertices) {
        Vec3 p{};
        for (int k = 0; k < 4; k++)
            if (v.weights[k] > 0) p += mat_point(jm[v.joints[k]], Vec3{v.pos[0], v.pos[1], v.pos[2]}) * v.weights[k];
        for (int a = 0; a < 3; a++) lo[a] = std::min(lo[a], p[a]), hi[a] = std::max(hi[a], p[a]);
    }
    if (m.vertices.empty()) lo = hi = Vec3{};
    m.min = lo;
    m.max = hi;
}

// How wide the body is where hanging arms pass it (so they can hang clear of the hips and thighs, however broad an
// avatar is), and how thick an arm is. Vertices that move mostly with an arm don't count, nor do ones that hang from
// springy bones (a scarf's tails, a coat's flaps: they swing out of the way, and counting them held the arms far out).
void measure_arms(Model& m) {
    const int ua[2] = {m.bone(HumanBone::LeftUpperArm), m.bone(HumanBone::RightUpperArm)};
    const int la[2] = {m.bone(HumanBone::LeftLowerArm), m.bone(HumanBone::RightLowerArm)};
    const int hd[2] = {m.bone(HumanBone::LeftHand), m.bone(HumanBone::RightHand)};
    if (ua[0] < 0 || ua[1] < 0 || la[0] < 0 || la[1] < 0 || hd[0] < 0 || hd[1] < 0) return;
    // which joints are an arm's: the shoulder (or upper arm) and everything under it
    std::vector<char> arm_node(m.nodes.size(), 0);
    for (int side = 0; side < 2; side++) {
        int top = m.bone(side == 0 ? HumanBone::LeftShoulder : HumanBone::RightShoulder);
        if (top < 0) top = ua[side];
        for (size_t i = 0; i < m.nodes.size(); i++)
            for (int p = (int)i; p >= 0; p = m.nodes[(size_t)p].parent)
                if (p == top) {
                    arm_node[i] = 1;
                    break;
                }
    }
    std::vector<char> springy(m.nodes.size(), 0);
    for (const ModelSpringJoint& sj : m.spring_joints)
        if (sj.node >= 0 && sj.node < (int)m.nodes.size()) springy[(size_t)sj.node] = 1;
    for (size_t i = 0; i < m.nodes.size(); i++)  // (and everything under one)
        for (int p = m.nodes[i].parent; p >= 0 && !springy[i]; p = m.nodes[(size_t)p].parent)
            if (springy[(size_t)p]) springy[i] = 1;
    std::vector<Mat4> jm(m.joints.size());
    for (size_t j = 0; j < m.joints.size(); j++) jm[j] = m.nodes[(size_t)m.joints[j].node].rest_world * m.joints[j].inverse_bind;
    const Vec3 sh = mat_origin(m.nodes[(size_t)ua[1]].rest_world), el = mat_origin(m.nodes[(size_t)la[1]].rest_world),
               hn = mat_origin(m.nodes[(size_t)hd[1]].rest_world);
    const float len = length(el - sh) + length(hn - el);
    const float y_lo = sh.y - len - 0.08f * m.eye_height, y_hi = sh.y - 0.3f * len;
    float clear = 0;
    std::vector<float> radii;
    for (const ModelVertex& v : m.vertices) {
        float arm_w = 0, spring_w = 0;
        Vec3 p{};
        for (int k = 0; k < 4; k++) {
            if (v.weights[k] <= 0) continue;
            p += mat_point(jm[v.joints[k]], Vec3{v.pos[0], v.pos[1], v.pos[2]}) * v.weights[k];
            if (arm_node[(size_t)m.joints[v.joints[k]].node]) arm_w += v.weights[k];
            if (springy[(size_t)m.joints[v.joints[k]].node]) spring_w += v.weights[k];
        }
        if (arm_w < 0.5f && spring_w < 0.5f) {
            if (p.y > y_lo && p.y < y_hi) clear = std::max(clear, std::fabs(p.x));
        } else if (arm_w >= 0.5f && p.x > 0) {
            // the right forearm's thickness: distance from the line elbow -> hand, between them (an arm's own: a tail's
            // or an ear's springy ones aren't, the Design agent's note, 2026-10-24)
            Vec3 d = hn - el;
            float t = dot(p - el, d) / std::max(1e-8f, dot(d, d));
            if (t > 0.2f && t < 0.8f) radii.push_back(length(p - (el + d * t)));
        }
    }
    m.side_clear = clear;
    if (!radii.empty()) {
        std::sort(radii.begin(), radii.end());
        m.arm_radius = radii[radii.size() * 3 / 4];
    } else {
        m.arm_radius = 0.035f * m.eye_height;
    }
    // the least angle out an arm needs, swung forward or back: for each swing, the angle out (bisected) at which a
    // straight arm from the shoulder misses every point of the body beside it (hips, thighs, belly; not the arms, not
    // springy cloth) by its thickness. Mirrored: both sides as the right.
    std::vector<Vec3> body;
    size_t vi = 0;
    for (const ModelVertex& v : m.vertices) {
        if ((vi++ & 3) != 0) continue;  // (a quarter of them is plenty)
        float arm_w = 0, spring_w = 0;
        Vec3 p{};
        for (int k = 0; k < 4; k++) {
            if (v.weights[k] <= 0) continue;
            p += mat_point(jm[v.joints[k]], Vec3{v.pos[0], v.pos[1], v.pos[2]}) * v.weights[k];
            if (arm_node[(size_t)m.joints[v.joints[k]].node]) arm_w += v.weights[k];
            if (springy[(size_t)m.joints[v.joints[k]].node]) spring_w += v.weights[k];
        }
        if (arm_w >= 0.5f || spring_w >= 0.5f || p.y < y_lo || p.y > y_hi) continue;
        body.push_back(Vec3{std::fabs(p.x), p.y, p.z});
    }
    m.arm_swing0 = -0.7f;
    m.arm_swing_step = 0.1f;
    m.arm_out.assign(17, 0.0f);  // (-0.7 .. 0.9)
    const Vec3 shr{std::fabs(sh.x), sh.y, sh.z};
    const float r = 0.8f * m.arm_radius;  // (✎ an arm's edge may brush the body's)
    for (size_t i = 0; i < m.arm_out.size(); i++) {
        const float phi = m.arm_swing0 + m.arm_swing_step * (float)i;
        auto clear_at = [&](float th) {
            const Vec3 d{std::sin(th), -std::cos(th) * std::cos(phi), -std::cos(th) * std::sin(phi)};
            for (const Vec3& q : body) {
                const float t = dot(q - shr, d);
                if (t < 0.3f * len || t > len) continue;  // (alongside the forearm and the upper arm's lower part)
                const Vec3 nearest = shr + d * t;
                if (length(q - nearest) < r) return false;
            }
            return true;
        };
        float lo = 0, hi = 1.2f;
        if (clear_at(0)) {
            hi = 0;
        } else {
            for (int it = 0; it < 9; it++) {
                const float mid = 0.5f * (lo + hi);
                if (clear_at(mid)) hi = mid;
                else lo = mid;
            }
        }
        m.arm_out[i] = hi;
    }
    // (smoothed, never below what's needed: the most of each one and its neighbours, then averaged, so an arm swinging
    // through doesn't jerk in and out where the body's edge changes quickly)
    std::vector<float> most(m.arm_out.size());
    for (size_t i = 0; i < most.size(); i++)
        most[i] = std::max({m.arm_out[i], m.arm_out[i > 0 ? i - 1 : i], m.arm_out[i + 1 < most.size() ? i + 1 : i]});
    for (size_t i = 0; i < most.size(); i++)
        m.arm_out[i] = std::max(most[i], (most[i > 0 ? i - 1 : i] + 2 * most[i] + most[i + 1 < most.size() ? i + 1 : i]) * 0.25f);
}
}  // namespace

namespace model_detail {
// After loading: the bones, then turned to face -Z, stood on y = 0 with the hips over the middle, and measured.
bool finish(Model& m, const ModelOptions& opts, const char* default_front_z, std::string* error) {
    if (m.vertices.empty() || m.indices.empty()) return *error = "the model has no triangles", false;
    for (const ModelPart& p : m.parts)
        if (p.material < 0 || p.material >= (int)m.materials.size()) return *error = "a part without a material", false;
    for (const ModelVertex& v : m.vertices)
        for (int k = 0; k < 4; k++)
            if (v.joints[k] >= m.joints.size()) return *error = "a vertex names a joint that isn't there", false;
    for (const ModelJoint& j : m.joints) m.nodes[j.node].is_bone = true;
    compute_rest_world(m);
    // bones named outright, then the guesses
    for (const auto& [vrm, node_name] : opts.bones) {
        int b = human_bone_from_name(vrm);
        if (b < 0) continue;
        for (int i = 0; i < (int)m.nodes.size(); i++)
            if (m.nodes[i].name == node_name) m.bones[b] = i;
    }
    guess_bones(m);

    // which way it faces: the right arm is on its right
    float turn = 0;
    int la = m.bone(HumanBone::LeftUpperArm), ra = m.bone(HumanBone::RightUpperArm);
    if (la < 0 || ra < 0) la = m.bone(HumanBone::LeftUpperLeg), ra = m.bone(HumanBone::RightUpperLeg);
    if (la >= 0 && ra >= 0) {
        Vec3 right = mat_origin(m.nodes[ra].rest_world) - mat_origin(m.nodes[la].rest_world);
        right.y = 0;
        Vec3 front = cross(Vec3{0, 1, 0}, right);
        if (length(front) > 1e-6f) turn = std::atan2(front.x, -front.z);
    } else if (std::strcmp(default_front_z, "+z") == 0) {
        turn = kPi;
    }
    // (square to an axis, when it nearly is)
    float quarter = std::round(turn / (kPi * 0.5f)) * (kPi * 0.5f);
    if (std::fabs(turn - quarter) < 0.09f) turn = quarter;
    if (opts.as_is) turn = 0;  // (a level's piece: just as the file has it)
    Mat4 fix = mat_from_quat(axis_angle(Vec3{0, 1, 0}, turn));
    for (ModelNode& nd : m.nodes)
        if (nd.parent < 0) nd.rest = fix * nd.rest;
    compute_rest_world(m);
    compute_bounds(m);
    if (!opts.as_is) {
        Vec3 middle = m.bone(HumanBone::Hips) >= 0 ? mat_origin(m.nodes[m.bone(HumanBone::Hips)].rest_world) : (m.min + m.max) * 0.5f;
        Mat4 shift = mat_translate(Vec3{-middle.x, -m.min.y, -middle.z});
        for (ModelNode& nd : m.nodes)
            if (nd.parent < 0) nd.rest = shift * nd.rest;
        compute_rest_world(m);
        compute_bounds(m);
    }

    // the eyes' height
    int le = m.bone(HumanBone::LeftEye), re = m.bone(HumanBone::RightEye), head = m.bone(HumanBone::Head);
    if (le >= 0 && re >= 0) {
        m.eye_height = 0.5f * (mat_origin(m.nodes[le].rest_world).y + mat_origin(m.nodes[re].rest_world).y);
    } else if (head >= 0) {
        float hy = mat_origin(m.nodes[head].rest_world).y;
        m.eye_height = hy + (m.max.y - hy) * 0.4f;
    } else {
        m.eye_height = m.max.y * 0.93f;
    }
    if (opts.as_is) m.eye_height = std::max(m.max.y - m.min.y, 1e-3f);  // (not a body: only how tall it is)
    if (!(m.eye_height > 1e-4f)) return *error = "the model has no height", false;
    m.eye = Vec3{0, m.eye_height, 0};
    if (le >= 0 && re >= 0) {
        m.eye = (mat_origin(m.nodes[le].rest_world) + mat_origin(m.nodes[re].rest_world)) * 0.5f;
    } else if (head >= 0) {
        Vec3 h = mat_origin(m.nodes[head].rest_world);
        m.eye = Vec3{h.x, m.eye_height, h.z - 0.03f * m.eye_height};
    }
    measure_arms(m);
    // springy bones: parents first; gravity turned the way the model was; an end with nothing after it reaching a
    // little way on past itself (7 cm, as VRM does), the way it was going
    std::sort(m.spring_joints.begin(), m.spring_joints.end(), [](const ModelSpringJoint& a, const ModelSpringJoint& b) { return a.node < b.node; });
    const Quat turned = axis_angle(Vec3{0, 1, 0}, turn);
    for (ModelSpringJoint& j : m.spring_joints) {
        const ModelNode& nd = m.nodes[(size_t)j.node];
        j.gravity_dir = length(j.gravity_dir) > 1e-6f ? normalize(rotate(turned, j.gravity_dir)) : Vec3{0, -1, 0};
        if (j.tail >= 0 && m.nodes[(size_t)j.tail].parent == j.node) {
            j.tail_at = mat_origin(m.nodes[(size_t)j.tail].rest);
        } else if (j.tail >= 0) {
            j.tail_at = mat_point(mat_inverse_affine(nd.rest_world), mat_origin(m.nodes[(size_t)j.tail].rest_world));
        } else {
            const Vec3 p = mat_origin(nd.rest_world), pp = nd.parent >= 0 ? mat_origin(m.nodes[(size_t)nd.parent].rest_world) : p - Vec3{0, 1, 0};
            const Vec3 way = unit_or(p - pp, Vec3{0, -1, 0}, 1e-6f);
            j.tail_at = mat_point(mat_inverse_affine(nd.rest_world), p + way * 0.07f);
        }
    }
    // (one too short to swing, as some ends are: left as it is)
    m.spring_joints.erase(std::remove_if(m.spring_joints.begin(), m.spring_joints.end(), [](const ModelSpringJoint& j) { return length(j.tail_at) < 1e-5f; }),
                          m.spring_joints.end());
    return true;
}
}  // namespace model_detail

const char* human_bone_name(HumanBone b) { return kBoneNames[(int)b]; }

int human_bone_from_name(const std::string& name) {
    for (int i = 0; i < kHumanBones; i++)
        if (name == kBoneNames[i]) return i;
    return -1;
}

}  // namespace rz
