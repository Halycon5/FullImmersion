// Things: programs and scripts out in the city as objects you can hold. Each is a box, like a game's case, with
// the program's icon and name on its front and its name down the spine: click it and it opens (as a shop's line
// does), drag it and you carry it; let go and it settles on whatever is under it (a shelf, a table, the floor).
// Milk's own list, in %APPDATA%\FullImmersion\things.json:
//
//   {"things": [
//     {"name": "Prism Launcher", "run": "C:\\...\\prismlauncher.exe", "args": "", "dir": "", "note": "Minecraft",
//      "colour": "#3FA34D", "size": 1,
//      "at": {"map": [x, y, z, facing]}     RP_City8's own metres, y its bottom; facing in degrees (map turning)
//      "at": {"desk": [x, y, z, facing]}    or the room's own, round the desk (no map)
//     }, ...]}
//
// The fields of a line (run, args, dir, admin, keep_open, pin) are a shop line's: see src/core/shops.h.
// No platform, no GPU: tested on its own.
#pragma once
#include "core/shops.h"
#include "core/vec.h"
#include <array>
#include <string>
#include <vector>

namespace fi {

struct Thing {
  ShopItem item;
  uint32_t colour = 0;   // the case's colour; 0: one picked from its name
  float size = 1;        // times the usual case (0.30 x 0.40 x 0.09 m)
  bool in_map = false;   // where: in the map's metres, or the room's round the desk
  Vec3 at;               // the middle of its bottom
  float facing = 0;      // degrees: which way its front looks (in the map's turning when in_map)
  bool settle = false;   // no place given yet: on the floor in front of the desk, to settle on what's under it

  static constexpr float kWidth = 0.30f, kHeight = 0.40f, kDepth = 0.09f;
  float width() const { return kWidth * size; }
  float height() const { return kHeight * size; }
  float depth() const { return kDepth * size; }
};

bool parse_things(const std::string& text, std::vector<Thing>& out, std::string& err,
                  std::vector<std::string>* warnings = nullptr);
std::string things_to_json(const std::vector<Thing>& things);
uint32_t colour_for(const std::string& name);  // a pleasant, steady colour from a name

// A new thing from a file dropped or picked: named after the file (without its extension), run as it is. A
// shortcut (.lnk) or a link (.url) is opened as itself, so it keeps its own target and arguments.
Thing thing_for_file(const std::string& path);

// Where it is in the room: its bottom's middle and the way its front looks (flat), from the map's placing.
struct ThingPose {
  Vec3 bottom;
  Vec3 out{0, 0, 1};
};
ThingPose thing_pose(const Thing& t, bool map, Vec3 spawn, float spawn_yaw, float floor_y);
// And back: a thing put down at `bottom` facing `out` (room), kept in the map's metres if there is a map.
void set_thing_pose(Thing& t, Vec3 bottom, Vec3 out, bool map, Vec3 spawn, float spawn_yaw, float floor_y);

// Its case's faces, as flat rectangles: front, back, left, right, top (the top's picture reads from the front).
enum class Face { Front, Back, Left, Right, Top };
struct FaceRect {
  Face face;
  Vec3 centre;
  Vec3 out;      // the way it faces
  Vec3 toward;   // for the top: the way its picture's top points
  float width = 0, height = 0;
};
std::array<FaceRect, 5> faces_of(const Thing& t, const ThingPose& pose);

}  // namespace fi
