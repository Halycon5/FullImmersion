#include "spring_bones.h"

#include <algorithm>
#include <cmath>

namespace rz {

namespace {

// the closest point to p on a segment
Vec3 closest_on(const Vec3& a, const Vec3& b, const Vec3& p) {
    const Vec3 ab = b - a;
    const float l2 = dot(ab, ab);
    if (l2 < 1e-12f) return a;
    return a + ab * clampf(dot(p - a, ab) / l2, 0.0f, 1.0f);
}

}  // namespace

void SpringBones::update(const Model& m, const Mat4& place, float s, float dt, std::vector<Mat4>* node_world) {
    const size_t nj = m.spring_joints.size(), nn = m.nodes.size();
    if (nj == 0 || node_world->size() != nn || s <= 0) return;
    std::vector<Mat4>& world = *node_world;
    const Mat4 to_model = mat_inverse_affine(place);
    // a new model, or moved further than a frame takes you (a teleport, coming back): start again, hanging as posed
    const Vec3 root = mat_origin(place);
    if (model_ != &m || tails_.size() != nj || length(root - last_root_) > 3.0f || dt > 0.25f) {
        tails_.assign(nj, Tail{});
        for (size_t i = 0; i < nj; i++) {
            const ModelSpringJoint& j = m.spring_joints[i];
            tails_[i].now = tails_[i].before = mat_point(place, mat_point(world[(size_t)j.node], j.tail_at));
        }
        model_ = &m;
    }
    const Vec3 carried = root - last_root_;  // (how far you've gone since: the air goes with you, see below)
    last_root_ = root;
    dt = clampf(dt, 0.0f, 1.0f / 20);
    // (each node as it sits on its parent, posed: so what hangs from a bone that swings goes with it)
    local_.resize(nn);
    moved_.assign(nn, false);
    for (size_t i = 0; i < nn; i++) {
        const int p = m.nodes[i].parent;
        local_[i] = p >= 0 ? mat_inverse_affine(world[(size_t)p]) * world[i] : world[i];
    }
    size_t k = 0;
    for (size_t i = 0; i < nn; i++) {
        const int p = m.nodes[i].parent;
        if (p >= 0 && moved_[(size_t)p]) {
            world[i] = world[(size_t)p] * local_[i];
            moved_[i] = true;
        }
        while (k < nj && m.spring_joints[k].node < (int)i) k++;
        if (k >= nj || m.spring_joints[k].node != (int)i) continue;
        if (live_for_ == &m && live_.size() == nj && !live_[k]) continue;  // (nothing drawn hangs from it: as posed)
        const ModelSpringJoint& j = m.spring_joints[k];
        Tail& t = tails_[k];
        // where it is, and where its tail hangs as posed
        const Vec3 at = mat_point(place, mat_origin(world[i]));
        const Vec3 hang = mat_point(place, mat_point(world[i], j.tail_at));
        const float len = length(hang - at);
        if (len < 1e-6f) continue;
        const Vec3 rest_dir = (hang - at) / len;
        // the tail: on as it was going, less its drag (VRM's drag is a share lost each 60th of a second, whatever the
        // frame rate here); back toward how it hangs; down by its gravity
        const float keep = std::pow(clampf(1 - j.drag, 0.0f, 1.0f), dt * 60.0f);
        // (gravity's the world's way down, whichever way you face)
        // (its drag is against how it moves past you, not the world: running along steadily, it hangs as it would
        // standing; setting off, stopping, turning and every step's bob swing it)
        Vec3 next = t.now + carried + (t.now - t.before - carried) * keep + rest_dir * (j.stiffness * (1.0f - clampf(limp, 0.0f, 1.0f)) * dt * s) + j.gravity_dir * (j.gravity * dt * s) + force * (dt * s);
        // ... at its length
        Vec3 d = next - at;
        next = at + (length(d) > 1e-9f ? d / length(d) : rest_dir) * len;
        // ... and out of whatever it bumps
        if (j.group >= 0 && (size_t)j.group < m.spring_groups.size())
            for (int ci : m.spring_groups[(size_t)j.group].colliders) {
                const ModelSpringCollider& c = m.spring_colliders[(size_t)ci];
                if (c.node < 0 || (size_t)c.node >= nn) continue;
                const Vec3 a = mat_point(place, mat_point(world[(size_t)c.node], c.offset));
                const Vec3 centre = c.capsule ? closest_on(a, mat_point(place, mat_point(world[(size_t)c.node], c.tail)), next) : a;
                const float r = (j.radius + c.radius) * s;
                const Vec3 off = next - centre;
                if (length(off) >= r) continue;
                const Vec3 out = centre + (length(off) > 1e-6f ? off / length(off) : rest_dir) * r;
                d = out - at;
                next = at + (length(d) > 1e-9f ? d / length(d) : rest_dir) * len;
            }
        // ... and not into the ground (a corpse's: `floor_y`)
        if (next.y < floor_y + j.radius * s) {
            next.y = floor_y + j.radius * s;
            d = next - at;
            next = at + (length(d) > 1e-9f ? d / length(d) : rest_dir) * len;
        }
        t.before = t.now;
        t.now = next;
        // the bone turned to point at it (in the model: its own size, its own way round)
        const Vec3 from = mat_point(to_model, hang) - mat_origin(world[i]);
        const Vec3 to = mat_point(to_model, next) - mat_origin(world[i]);
        if (length(from) < 1e-9f || length(to) < 1e-9f) continue;
        const Quat q = from_to(normalize(from), normalize(to));
        const Vec3 o = mat_origin(world[i]);
        world[i] = mat_translate(o) * mat_from_quat(q) * mat_translate(-o) * world[i];
        moved_[i] = true;
    }
}

int SpringBones::push_chains(const Model& m, const std::string& starts, const std::string& ends, const Vec3& d) {
    if (model_ != &m || tails_.size() != m.spring_joints.size()) return 0;  // (not swinging yet: nothing to jolt)
    int n = 0;
    for (size_t k = 0; k < tails_.size(); k++) {
        const int node = m.spring_joints[k].node;
        if (node < 0 || (size_t)node >= m.nodes.size()) continue;
        const std::string& name = m.nodes[(size_t)node].name;
        if (name.size() < starts.size() + ends.size() || name.compare(0, starts.size(), starts) != 0 ||
            name.compare(name.size() - ends.size(), ends.size(), ends) != 0)
            continue;
        tails_[k].before -= d;
        n++;
    }
    return n;
}

void SpringBones::only(const Model& m, const std::vector<bool>& shown) {
    const size_t nn = m.nodes.size(), nj = m.spring_joints.size();
    // (each node: whether a drawn point moves with it, or with something hanging from it)
    std::vector<uint8_t> carries(nn, 0);
    for (size_t pi = 0; pi < m.parts.size() && pi < shown.size(); pi++) {
        if (!shown[pi]) continue;
        const ModelPart& p = m.parts[pi];
        for (size_t x = p.first_index; x < (size_t)p.first_index + p.index_count && x < m.indices.size(); x++) {
            const ModelVertex& v = m.vertices[m.indices[x]];
            for (int b = 0; b < 4; b++) {
                if (v.weights[b] <= 0 || v.joints[b] >= m.joints.size()) continue;
                const int node = m.joints[v.joints[b]].node;
                if (node >= 0 && (size_t)node < nn) carries[(size_t)node] = 1;
            }
        }
    }
    for (size_t i = nn; i-- > 1;) {  // (parents come before their children)
        const int p = m.nodes[i].parent;
        if (carries[i] && p >= 0) carries[(size_t)p] = 1;
    }
    std::vector<uint8_t> live(nj);
    for (size_t k = 0; k < nj; k++) {
        const int node = m.spring_joints[k].node;
        live[k] = node >= 0 && (size_t)node < nn && carries[(size_t)node];
    }
    if (live_for_ != &m || live != live_) reset();  // (one drawn now starts hanging as posed)
    live_ = std::move(live);
    live_for_ = &m;
}

}  // namespace rz
