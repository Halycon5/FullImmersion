// The city's NPCs: one sophont for each of Claude's tasks (src/core/tasks.h), plus Claude itself. Each walks to
// the place in the city that fits its work, keeps busy there, comes over to Milk when it needs her, and walks off
// when it's done. Claude goes round them, checking in. No platform, no GPU: the app draws them and gives them a
// way to walk (its map's floors and walls).
#pragma once
#include "core/tasks.h"
#include "core/vec.h"
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace fi {

// A place in the city for a kind of work (task_kinds()): NPCs of that kind gather round it.
struct Spot {
  std::string kind;
  Vec3 at;           // on the floor
  std::string label;  // shown on the NPC's tag while it works there ("the workshop")
};
const char* spot_label(const std::string& kind);  // "code" -> "the terminals" ...

struct Npc {
  enum class Mode { Going, Working, Idle, Coming, Leaving, Visiting };
  TaskInfo task;
  bool claude = false;  // Claude itself
  Mode mode = Mode::Going;
  Vec3 feet, goal;
  float yaw = 0, face = 0;   // where it faces now, and where it turns to when it stops (radians, as the camera)
  float speed = 0;           // m/s over the ground (smoothed: the walk's pace)
  float pace = 1.3f;         // how fast it means to walk
  float busy = 0;            // 0..1: hands at work (smoothed)
  float fade = 0;            // 0..1: how much it's there (it fades in, and out as it leaves)
  float timer = 0;           // seconds to the next thing it does where it stands
  float stuck = 0;           // seconds it's barely moved while trying to
  int slot = 0;              // its place round its spot
  int visiting = -1;         // Claude: which NPC it's checking in on
  uint32_t seed = 0;
  bool gone = false;         // left: the crowd drops it
  Vec3 home() const { return goal; }
};

class Crowd {
 public:
  using WalkFn = std::function<Vec3(Vec3 feet, float dx, float dz)>;  // where feet end up after a step

  std::vector<Spot> spots;
  std::vector<Npc> npcs;  // Claude first, when shown
  bool with_claude = true;
  static constexpr int kMax = 15;  // tasks shown at once (the newest), besides Claude

  // The tasks as they are now: new ones come out to work (beside Milk, or straight at their places the first
  // time), changed ones change what they do, missing or done ones leave.
  void sync(const std::vector<TaskInfo>& tasks, Vec3 milk_feet);
  void step(float dt, Vec3 milk_feet, const WalkFn& walk);
  void reaim(Vec3 milk_feet);  // the spots moved: everyone heads for theirs again
  // The NPC a ray meets (body or tag), nearest; -1 if none. `t`: how far along.
  int pick(const Ray& ray, float& t) const;
  const Spot* spot_for(const std::string& kind) const;  // that kind's, else the "chat" one, else any; or null
  int find(const std::string& id) const;

  static constexpr float kHeight = 1.75f, kRadius = 0.35f;

 private:
  void aim(Npc& n, Vec3 milk);  // where its mode sends it
  void place_round(Npc& n, const Spot& s);
  bool first_ = true;
  uint32_t next_seed_ = 1;
};

float rand01(uint32_t& s);  // a small, repeatable random number

}  // namespace fi
