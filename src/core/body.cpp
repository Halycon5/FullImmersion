#include "core/body.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace fi {
namespace {

// Column-major 4x4: m[c * 4 + r].
struct M4 {
  float m[16];
};
M4 identity() {
  M4 a{};
  a.m[0] = a.m[5] = a.m[10] = a.m[15] = 1;
  return a;
}
M4 mul(const M4& a, const M4& b) {
  M4 o{};
  for (int c = 0; c < 4; ++c)
    for (int r = 0; r < 4; ++r) {
      float s = 0;
      for (int k = 0; k < 4; ++k) s += a.m[k * 4 + r] * b.m[c * 4 + k];
      o.m[c * 4 + r] = s;
    }
  return o;
}
M4 trs(Vec3 t, Quat q, Vec3 s) {
  float x = q.x, y = q.y, z = q.z, w = q.w;
  float R[9] = {1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w),
                2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w),
                2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y)};  // columns
  M4 o{};
  float sc[3] = {s.x, s.y, s.z};
  for (int c = 0; c < 3; ++c)
    for (int r = 0; r < 3; ++r) o.m[c * 4 + r] = R[c * 3 + r] * sc[c];
  o.m[12] = t.x, o.m[13] = t.y, o.m[14] = t.z, o.m[15] = 1;
  return o;
}
Quat qx(float a) { return quat_axis_angle({1, 0, 0}, a); }
Quat qy(float a) { return quat_axis_angle({0, 1, 0}, a); }
Quat qz(float a) { return quat_axis_angle({0, 0, 1}, a); }

template <class T>
bool get(const std::string& b, size_t& at, T& v) {
  if (at + sizeof(T) > b.size()) return false;
  std::memcpy(&v, b.data() + at, sizeof(T));
  at += sizeof(T);
  return true;
}
bool get_name(const std::string& b, size_t& at, std::string& s) {
  uint16_t n;
  if (!get(b, at, n) || at + n > b.size()) return false;
  s.assign(b.data() + at, n);
  at += n;
  return true;
}

enum Bone { Hips, Spine, Chest, Neck, Head, LUpLeg, LLeg, LFoot, RUpLeg, RLeg, RFoot, LUpArm, LArm, RUpArm, RArm,
            LShoulder, RShoulder, UpperChest, kBones };
const char* kBoneNames[kBones] = {"hips", "spine", "chest", "neck", "head", "leftUpperLeg", "leftLowerLeg",
                                  "leftFoot", "rightUpperLeg", "rightLowerLeg", "rightFoot", "leftUpperArm",
                                  "leftLowerArm", "rightUpperArm", "rightLowerArm", "leftShoulder", "rightShoulder",
                                  "upperChest"};

}  // namespace

bool BodyModel::read(const std::string& b, std::string& err) {
  size_t at = 0;
  char magic[4];
  uint32_t version, nj, nv, ni, nb;
  if (!get(b, at, magic) || std::memcmp(magic, "FIBD", 4) != 0) return err = "not a .fibody", false;
  if (!get(b, at, version) || version != 1 || !get(b, at, nj) || !get(b, at, nv) || !get(b, at, ni) ||
      !get(b, at, nb))
    return err = "a .fibody of another version", false;
  if (nj > 65535 || nv > 4000000 || ni > 12000000 || nb > 100000) return err = "too big", false;
  joints.assign(nj, {});
  for (auto& j : joints) {
    int32_t parent;
    float f[10];
    if (!get(b, at, parent) || !get(b, at, f) || !get(b, at, j.ibm) || !get_name(b, at, j.human))
      return err = "cut short in the joints", false;
    if (parent >= int(&j - joints.data())) return err = "a joint before its parent", false;
    j.parent = parent;
    j.t = {f[0], f[1], f[2]};
    j.r = {f[3], f[4], f[5], f[6]};
    j.s = {f[7], f[8], f[9]};
  }
  static_assert(sizeof(BodyVertex) == 56, "the file's vertex");
  if (at + size_t(nv) * 56 + size_t(ni) * 4 > b.size()) return err = "cut short in the vertices", false;
  vertices.resize(nv);
  std::memcpy(vertices.data(), b.data() + at, size_t(nv) * 56);
  at += size_t(nv) * 56;
  indices.resize(ni);
  std::memcpy(indices.data(), b.data() + at, size_t(ni) * 4);
  at += size_t(ni) * 4;
  batches.assign(nb, {});
  for (auto& bt : batches)
    if (!get(b, at, bt.first) || !get(b, at, bt.count) || !get(b, at, bt.rgba) || !get_name(b, at, bt.material) ||
        uint64_t(bt.first) + bt.count > ni)
      return err = "cut short in the batches", false;
  for (auto& v : vertices)
    for (int k = 0; k < 4; ++k)
      if (v.j[k] >= nj) return err = "a vertex on a joint that isn't there", false;
  for (uint32_t i : indices)
    if (i >= nv) return err = "an index past the vertices", false;
  return true;
}

int BodyModel::bone(const std::string& human) const {
  for (size_t i = 0; i < joints.size(); ++i)
    if (joints[i].human == human) return int(i);
  return -1;
}

void Body::set_model(BodyModel m) {
  model_ = std::move(m);
  size_t n = model_.joints.size();
  rest_world_.assign(n, Quat{});
  for (size_t i = 0; i < n; ++i) {
    auto& j = model_.joints[i];
    rest_world_[i] = j.parent >= 0 ? rest_world_[j.parent] * j.r : j.r;
  }
  for (int b = 0; b < kBones; ++b) bone_[b] = model_.bone(kBoneNames[b]);
  skin_.assign(n * 12, 0);
  world_.assign(n * 16, 0);
  out_.assign(model_.vertices.size(), SceneVertex{});
  for (size_t i = 0; i < out_.size(); ++i) {
    out_[i].u = model_.vertices[i].uv[0];
    out_[i].v = model_.vertices[i].uv[1];
  }
}

Vec3 Body::bone_at(const std::string& human) const {
  int b = model_.bone(human);
  if (b < 0 || world_.empty()) return {};
  const float* m = &world_[size_t(b) * 16];
  return {m[12], m[13], m[14]};
}

int Body::update(const BodyPose& pose) {
  if (!loaded()) return 0;
  float dt = std::clamp(pose.dt, 0.0f, 0.1f);
  time_ += dt;
  // The walk: in step with the ground going by, so the feet don't slide. A step is about 0.45 m slow, longer faster.
  float speed = std::min(pose.speed, 6.0f);
  float step = std::clamp(0.45f + 0.18f * speed, 0.45f, 1.3f);
  float want = std::clamp(speed / 1.0f, 0.0f, 1.0f);
  blend_ += (want - blend_) * std::min(1.0f, dt * 6);
  if (speed > 0.05f) phase_ += kPi * (speed / step) * dt;  // pi a step
  else phase_ += (std::round(phase_ / kPi) * kPi - phase_) * std::min(1.0f, dt * 4);  // settle with feet together
  int steps = 0;
  int count = int(std::floor(phase_ / kPi + 0.5f));
  if (count != last_step_ && blend_ > 0.2f) steps = std::abs(count - last_step_);
  last_step_ = count;
  float a = blend_, run = std::clamp((speed - 2.2f) / 1.5f, 0.0f, 1.0f);
  float s = std::sin(phase_), c = std::cos(phase_);

  // World turns for the humanoid bones (in the model's rest frame: +z ahead, +y up, its left +x).
  std::vector<Quat> turn(kBones, Quat{});
  float thigh = a * (0.42f + 0.2f * run), lean = a * (0.06f + 0.16f * run);
  turn[LUpLeg] = qx(-thigh * s);
  turn[RUpLeg] = qx(thigh * s);
  turn[LLeg] = qx(a * (0.15f + (0.75f + 0.5f * run) * std::max(0.0f, c)));
  turn[RLeg] = qx(a * (0.15f + (0.75f + 0.5f * run) * std::max(0.0f, -c)));
  turn[LFoot] = qx(-0.5f * a * std::max(0.0f, c));
  turn[RFoot] = qx(-0.5f * a * std::max(0.0f, -c));
  float breathe = 0.012f * std::sin(time_ * 2 * kPi * 0.25f) * (1 - a);
  turn[Spine] = qx(lean * 0.6f + breathe);
  turn[Chest] = qx(lean * 0.4f) * qy(0.08f * a * s);
  turn[Head] = qx(-lean * 0.8f);
  float down = 1.2f, swing = a * (0.35f + 0.25f * run), lag = 0.35f;
  float sl = std::sin(phase_ - lag);
  float elbow = 0.25f + a * (0.25f + 1.0f * run);
  turn[LUpArm] = qx(-swing * sl) * qz(-down);
  turn[RUpArm] = qx(swing * sl) * qz(down);
  turn[LArm] = qy(-(elbow + 0.2f * a * std::max(0.0f, -sl)));
  turn[RArm] = qy(elbow + 0.2f * a * std::max(0.0f, sl));
  float bob = -a * (0.02f + 0.03f * run) * (1 - std::fabs(c));
  // At work: upper arms forward, forearms out level, hands tapping in turn, head bent to it.
  float w = std::clamp(pose.busy, 0.0f, 1.0f) * (1 - a);
  if (w > 0) {
    float tap = std::sin(time_ * 9.0f), tap2 = std::sin(time_ * 9.0f + 2.1f);
    turn[LUpArm] = qx(-w * (0.42f + 0.06f * tap)) * qz(-down);
    turn[RUpArm] = qx(-w * (0.42f + 0.06f * tap2)) * qz(down);
    turn[LArm] = qy(-(elbow + w * 1.1f));
    turn[RArm] = qy(elbow + w * 1.1f);
    turn[Head] = qx(w * (0.22f + 0.03f * std::sin(time_ * 0.7f))) * qy(w * 0.12f * std::sin(time_ * 0.31f));
    turn[Spine] = qx(breathe + w * 0.06f);
  }

  // Into the room: the model's +z turned to the way you face, its feet at yours.
  M4 place = trs(pose.feet, qy(kPi - pose.yaw), {1, 1, 1});
  size_t n = model_.joints.size();
  std::vector<M4> g(n);
  for (size_t i = 0; i < n; ++i) {
    const auto& j = model_.joints[i];
    Quat r = j.r;
    Vec3 t = j.t;
    for (int b = 0; b < kBones; ++b)
      if (bone_[b] == int(i)) {
        // A turn in the rest frame, made the joint's own: rest^-1 * turn * rest.
        Quat rw = rest_world_[i];
        r = j.r * (conjugate(rw) * turn[b] * rw);
        if (b == Hips) t.y += bob;
      }
    M4 local = trs(t, r, j.s);
    g[i] = j.parent >= 0 ? mul(g[j.parent], local) : mul(place, local);
    if (pose.first_person && bone_[Head] == int(i)) {  // folded into the neck: you see out, not your face
      M4 tiny = identity();
      tiny.m[0] = tiny.m[5] = tiny.m[10] = 0.001f;
      g[i] = mul(g[i], tiny);
    }
  }
  for (size_t i = 0; i < n; ++i) {
    M4 ib;
    std::memcpy(ib.m, model_.joints[i].ibm, sizeof ib.m);
    M4 k = mul(g[i], ib);
    std::memcpy(&world_[i * 16], g[i].m, sizeof g[i].m);
    float* o = &skin_[i * 12];
    for (int r = 0; r < 3; ++r)
      for (int col = 0; col < 4; ++col) o[r * 4 + col] = k.m[col * 4 + r];
  }
  const auto& vs = model_.vertices;
  for (size_t i = 0; i < vs.size(); ++i) {
    const BodyVertex& v = vs[i];
    float p[3] = {0, 0, 0}, nn[3] = {0, 0, 0};
    for (int w = 0; w < 4; ++w) {
      float wt = v.w[w];
      if (wt <= 0) continue;
      const float* m = &skin_[size_t(v.j[w]) * 12];
      for (int r = 0; r < 3; ++r) {
        p[r] += wt * (m[r * 4] * v.p[0] + m[r * 4 + 1] * v.p[1] + m[r * 4 + 2] * v.p[2] + m[r * 4 + 3]);
        nn[r] += wt * (m[r * 4] * v.n[0] + m[r * 4 + 1] * v.n[1] + m[r * 4 + 2] * v.n[2]);
      }
    }
    SceneVertex& o = out_[i];
    o.px = p[0], o.py = p[1], o.pz = p[2];
    float l = std::sqrt(nn[0] * nn[0] + nn[1] * nn[1] + nn[2] * nn[2]);
    l = l > 1e-8f ? 1 / l : 0;
    o.nx = nn[0] * l, o.ny = nn[1] * l, o.nz = nn[2] * l;
  }
  return steps;
}

}  // namespace fi
