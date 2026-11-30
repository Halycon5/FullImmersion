// Your body: a sophont (RZ Engine's RZ core, converted by tools/vrm_to_fibody.py into a .fibody), posed by a
// walk cycle from how fast you go, skinned on the CPU into plain scene vertices the renderer draws like the room.
// It tells when a foot lands, for the footsteps. No platform, no GPU.
#pragma once
#include "core/scene.h"
#include "core/vec.h"
#include <cstdint>
#include <string>
#include <vector>

namespace fi {

struct BodyVertex {
  float p[3], n[3], uv[2];
  uint16_t j[4];
  float w[4];
};
struct BodyBatch {
  uint32_t first = 0, count = 0;
  float rgba[4] = {1, 1, 1, 1};
  std::string material;
};
struct BodyJoint {
  int parent = -1;  // always before it
  Vec3 t, s{1, 1, 1};
  Quat r;
  float ibm[16];  // inverse bind, column-major
  std::string human;  // its VRM humanoid name ("hips", "leftUpperLeg" ...), or ""
};

struct BodyModel {
  std::vector<BodyJoint> joints;
  std::vector<BodyVertex> vertices;
  std::vector<uint32_t> indices;
  std::vector<BodyBatch> batches;
  bool read(const std::string& bytes, std::string& err);
  int bone(const std::string& human) const;  // -1 if it has none
};

// Where the body is and what it's doing this frame.
struct BodyPose {
  Vec3 feet;           // on the floor, between them
  float yaw = 0;       // the way it faces, as the camera's yaw (0: -z)
  float speed = 0;     // m/s over the ground
  float dt = 0;        // seconds since the last
  bool first_person = true;  // your own eyes are in its head: the head (and all on it) folded away
  float busy = 0;            // 0..1: standing at work, hands forward on something, head down to it (NPCs)
};

class Body {
 public:
  void set_model(BodyModel m);
  bool loaded() const { return !model_.vertices.empty(); }
  // Poses and skins it. Returns how many feet landed (0, 1, rarely 2): a footstep each.
  int update(const BodyPose& pose);
  const std::vector<SceneVertex>& vertices() const { return out_; }
  const BodyModel& model() const { return model_; }
  float phase() const { return phase_; }
  // Where a bone is now, in the room (after update); the feet if it has none.
  Vec3 bone_at(const std::string& human) const;

 private:
  BodyModel model_;
  std::vector<Quat> rest_world_;   // each joint's rotation at rest, in the model
  std::vector<float> skin_;        // a 3x4 matrix a joint (row-major), this frame
  std::vector<float> world_;       // a 4x4 a joint (column-major), this frame, in the room
  std::vector<SceneVertex> out_;
  float phase_ = 0, blend_ = 0, time_ = 0;
  int last_step_ = 0;
  int bone_[20];
};

}  // namespace fi
