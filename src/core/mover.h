// You, moving as RZ Engine's player moves (src/rz/game/movement.h, vendored: walking, Shift running, sliding, bunny
// hopping, ducking, Space jumping, climbing with a hand on each mouse button, and its other two ways to move, skating and
// the triple jump with a dash), over a map's floors and walls: each of the collider's triangles a thin brush. Ticks at
// RZ's fixed 120 a second, smoothed between for the picture. No platform.
#pragma once
#include "core/map.h"
#include "core/vec.h"
#include <memory>

namespace fi {

struct MoverKeys {
  float forward = 0, side = 0;  // -1..1 (right +)
  bool jump = false, duck = false, run = false;
  bool grab[2] = {false, false};  // held: the left hand, the right
  float yaw = 0, pitch = 0;       // where you look (FullImmersion's: the camera's)
};

enum class MoveWay { Basic, Skate, Triple };  // RZ's three: run, slide and hop; skating; triple jump and dash

class Mover {
 public:
  Mover();
  ~Mover();
  Mover(Mover&&) noexcept;
  Mover& operator=(Mover&&) noexcept;

  // The map's triangles as brushes: a slab each, 4 cm thick across its face; walls with a floor along their top made
  // ledges a hand can hold. Empty collider: empty (nothing to move over).
  void build(const Collider& c);
  bool empty() const;
  size_t brushes() const;
  // Your size (metres tall): the hull, the step you walk up and your reach scale with it, as in RZ.
  void set_height(float metres);
  // Put there, standing still (a load, a jump back to the desk, anything that moves you but your feet).
  void place(Vec3 feet);
  // As much time as passed: whole ticks of it, the rest carried to the next.
  void step(const MoverKeys& k, float dt);

  Vec3 feet() const;  // smoothed between the last two ticks
  Vec3 vel() const;   // m/s
  bool on_ground() const;
  bool ducked() const;
  bool sliding() const;
  bool climbing() const;
  float eye_share() const;  // the eyes' height now over standing's (lower ducked)
  // A hand (0 left, 1 right) would take hold looking that way: a ledge or a hold in reach. Or it holds one now.
  bool hold_in_reach(int hand, const MoverKeys& k) const;
  // How hard you came down the last time you landed (m/s into the ground), once: 0 after it's read.
  float take_impact();

  void set_way(MoveWay w);
  MoveWay way() const;

  struct Impl;

 private:
  std::unique_ptr<Impl> d_;
};

const wchar_t* way_name(MoveWay w);

}  // namespace fi
