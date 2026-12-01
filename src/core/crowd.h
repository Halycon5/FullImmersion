// The city's NPCs: one sophont for each of Claude's tasks (src/core/tasks.h), plus Claude itself. Each comes in by
// the entrance, walks (round walls, by src/core/nav.h's routes) to a workspot that fits its work, keeps busy there,
// comes over to Milk when it needs her, and walks back out by the entrance when it's done. Claude goes round them,
// checking in. No platform, no GPU.
#pragma once
#include "core/nav.h"
#include "core/tasks.h"
#include "core/vec.h"
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace fi {

// A workspot: an area in the city where NPCs work. Its kind is a kind of work (task_kinds()), "any" (anyone's), or
// "entrance" (where they come in and go home). Milk's own (`mine`) are the only ones used once she's made any.
struct Spot {
  std::string kind;
  Vec3 at;             // the middle, on the floor
  std::string label;   // what the tag says while working there ("the workshop")
  float radius = 1.5f;  // metres: they stand round inside it
  bool mine = false;   // Milk made it (else made up from the city's signs)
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
  float fade = 0;            // 0..1: how much it's there (fades in at the entrance, out as it goes through it)
  float timer = 0;           // seconds to the next thing it does where it stands
  float missing = -1;        // seconds since its task last showed (-1: it's there)
  int spot = -1;             // its workspot (an index into Crowd::spots)
  int slot = 0;              // its place in that spot
  int visiting = -1;         // Claude: which NPC it's checking in on
  uint32_t seed = 0;
  bool gone = false;         // left: the crowd drops it
  // The way to the goal: corners, walked in turn.
  std::vector<Vec3> route;
  size_t leg = 0;
  Vec3 routed_to;
  bool reroute = true;
};

class Crowd {
 public:
  std::vector<Spot> spots;
  std::vector<Npc> npcs;  // Claude first, when shown
  bool with_claude = true;
  // The named NPCs' own extras (their look files' accent, motto, pace, hangout), by look.
  std::map<std::string, LookExtras> extras;
  static constexpr int kMax = 15;               // background bots shown at once (named NPCs aren't counted)
  static constexpr float kMissingS = 90;        // a task gone from the feed this long goes home
  static constexpr float kHeight = 1.75f, kRadius = 0.35f;

  // Where they can walk (null or empty: anywhere, in straight lines). Kept, not owned.
  void set_nav(const NavGrid* nav) { nav_ = nav; }
  // The tasks as they are now: new ones come in by the entrance (or are already at work the first time), changed
  // ones change what they do, done ones go home; missing ones go home after kMissingS.
  void sync(const std::vector<TaskInfo>& tasks, Vec3 milk_feet);
  void step(float dt, Vec3 milk_feet);
  void reaim(Vec3 milk_feet);  // the workspots changed: everyone picks theirs again
  // The NPC a ray meets (body or tag), nearest; -1 if none. `t`: how far along.
  int pick(const Ray& ray, float& t) const;
  int find(const std::string& id) const;
  // The workspots an NPC of `kind` may use: Milk's if she has any (of that kind, else "any", else all of hers),
  // else the made-up ones (that kind, else "chat", else all). Indices into spots.
  std::vector<int> spots_for(const std::string& kind) const;
  Vec3 entrance(Vec3 milk_feet) const;  // where they come and go
  const Spot* spot_of(const Npc& n) const { return n.spot >= 0 && n.spot < (int)spots.size() ? &spots[n.spot] : nullptr; }

 private:
  void aim(Npc& n, Vec3 milk);  // where its mode sends it
  void place_in(Npc& n);         // its place in its workspot
  void choose_spot(Npc& n);
  float pace_of(const Npc& n, float usual) const;
  void walk(Npc& n, float dt, int& routes_left);
  Vec3 on_floor(Vec3 p, float within) const;  // the walkable point nearest p
  const NavGrid* nav_ = nullptr;
  bool first_ = true;
  uint32_t next_seed_ = 1;
};

float rand01(uint32_t& s);  // a small, repeatable random number

}  // namespace fi
