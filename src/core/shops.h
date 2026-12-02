// Shops round the city: each a sign with a menu board of the programs, folders, links and scripts it offers.
// Walk up to one, point at a line, click (or pull the trigger): it opens. Milk's own list, in
// %APPDATA%\FullImmersion\shops.json (written with a starter set the first time), read again when it changes.
//
//   {"shops": [
//     {"name": "The Workshop", "sign": "dev tools", "accent": "#6FD3FF",
//      "where": {"desk": [yaw, metres]}            round your desk, facing it; or
//      "where": {"map": [x, y, z, facing]}         in RP_City8's own metres (y: the floor), facing in degrees
//      "items": [
//        {"name": "Visual Studio", "run": "E:\\VS\\Common7\\IDE\\devenv.exe", "args": "", "dir": "",
//         "note": "a line under the name", "admin": false, "keep_open": true, "pin": true},
//        ...],
//      "scripts": "%APPDATA%\\FullImmersion\\scripts"   a folder: every script in it is a line too
//     }, ...]}
//
// `run` is anything Windows can open: a program, a folder, a file, a link (https://, steam://, spotify:), or a
// script (.ps1, .bat, .cmd, .py, .js), which opens in a console that stays up so you see what it says unless
// keep_open is false. %VARIABLES% are expanded. Only Milk's own list is ever run: agents can read it
// (GET /shops) but there is no way for them to open anything.
//
// No platform, no GPU: the reading, the board's layout and the command lines are tested on their own.
#pragma once
#include "core/vec.h"
#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace fi {

struct ShopItem {
  std::string name;
  std::string run;   // what opens (before %VARIABLES% are expanded)
  std::string args;  // its command line, after it
  std::string dir;   // where it starts; empty: its own folder
  std::string note;  // a short line under its name on the board
  bool admin = false;      // asks Windows to run it as administrator
  bool keep_open = true;   // scripts: the console stays up when it's done
  bool pin = true;         // the window it opens comes up as a panel in front of you
  bool from_folder = false;  // listed from the shop's scripts folder, not written in the file
};

struct ShopPlace {
  enum class Kind { Desk, Map } kind = Kind::Desk;
  float yaw = 0, distance = 6;     // Desk: degrees round your desk (0 ahead, + right), metres out; faces the desk
  float x = 0, y = 0, z = 0;       // Map: RP_City8's metres, y the floor there
  float facing = 0;                // Map: which way the board faces, degrees in the map's own turning
};

struct Shop {
  std::string name;
  std::string sign;  // a word or two under the name (what it sells)
  uint32_t accent = 0xC08CFF;
  ShopPlace where;
  std::vector<ShopItem> items;
  std::string scripts;  // a folder whose scripts are listed as lines too; may be empty
};

// Reading and writing the list. parse_shops fails (and says why) only if the file isn't a list of shops at
// all; a shop or line it can't use is left out, and `warnings` say which.
bool parse_shops(const std::string& text, std::vector<Shop>& out, std::string& err,
                 std::vector<std::string>* warnings = nullptr);
std::string shops_to_json(const std::vector<Shop>& shops, bool with_folder_items = false);
std::vector<Shop> starter_shops();  // the first list: a workshop, a script kiosk, an arcade, records, comms
uint32_t parse_colour(const std::string& s, uint32_t fallback);  // "#RRGGBB" or "RRGGBB"

// A script's lines, from the names of the files in its folder (no paths): the ones we know how to run, sorted,
// at most `max`.
std::vector<ShopItem> items_from_folder(const std::string& folder, const std::vector<std::string>& files,
                                        size_t max = 10);

// How an item is opened: Windows' ShellExecute with these. Scripts go to their interpreter.
struct Launch {
  std::string file;    // what ShellExecute opens
  std::string params;  // its command line
  std::string dir;
  std::string verb = "open";  // "runas" for admin
};
std::string extension_of(const std::string& path);  // lower case, with the dot: ".ps1"; empty if none
bool is_script(const std::string& path);
// `run` already has its %VARIABLES% expanded.
Launch launch_for(const ShopItem& item, const std::string& run);

// The menu board: a fixed layout (in the board's own pixels) so a point on it says which line it is.
struct BoardLayout {
  static constexpr int kWidth = 900, kHeader = 150, kRow = 74, kFooter = 64, kMaxRows = 14;
  static int height(size_t rows) { return kHeader + int(std::min<size_t>(rows, kMaxRows)) * kRow + kFooter; }
  static float aspect(size_t rows) { return float(height(rows)) / float(kWidth); }
  // The line at v (0..1 down the board), or -1 on the header, the footer or past the last line.
  static int row_at(float v, size_t rows);
};

// Where a shop's board stands in the room. `spawn`/`spawn_yaw`/`floor_y`: how the map was placed round the desk
// (see place_map); `map` false when there's no map (the small flat or the grid): map places then fall back to
// round the desk. `floor_at(x, z, y)`: the floor under a room point, if there's one near `y` (may be empty).
struct BoardPose {
  Vec3 centre;  // the board's middle
  Vec3 out;     // the way its face looks
};
Vec3 map_to_room(Vec3 p, Vec3 spawn, float spawn_yaw, float floor_y);
Vec3 room_to_map(Vec3 p, Vec3 spawn, float spawn_yaw, float floor_y);
constexpr float kBoardRaise = 1.75f;  // the board's middle over the floor it stands on
BoardPose board_pose(const ShopPlace& where, bool map, Vec3 spawn, float spawn_yaw, float floor_y);

// A place for a shop where you stand, facing you (the board a couple of metres ahead of `eye`, looking back):
// in the map's metres if there is a map, else round the desk.
ShopPlace place_here(Vec3 feet, float yaw, bool map, Vec3 spawn, float spawn_yaw, float floor_y);
// The place for a board whose middle is at `centre` (room), its face looking along `out`: carried there by hand.
ShopPlace place_at(Vec3 centre, Vec3 out, bool map, Vec3 spawn, float spawn_yaw, float floor_y);

}  // namespace fi
