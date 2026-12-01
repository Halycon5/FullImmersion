// The room: the panels around you, where you're looking, and what your pointer is on.
// Your desk is the origin with your eyes at y = 0; -z is straight ahead; y is up. Each panel stands upright
// on a circle round its own anchor (where you stood when you opened or last carried it), facing that spot. No platform, no GPU: tested on its own.
#pragma once
#include "core/vec.h"
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace fi {

struct Panel {
  uint64_t window = 0;  // the real window's handle (HWND) as a number; 0 while not found
  std::string exe;      // e.g. "chrome.exe": how a panel finds its window again next time
  std::string title;
  // A web page FullImmersion shows itself (a Claude artifact): its window is our own, and it's opened again from
  // this rather than found among your windows. Empty for an ordinary pinned window.
  std::string url;
  float yaw = 0;          // radians round you; 0 straight ahead, positive to the right
  float height = 0;       // metres, the panel's middle against your eyes
  float distance = 1.4f;  // metres from you
  float width = 1.0f;     // metres
  float aspect = 9.0f / 16.0f;  // height / width, from the window's size
  float pitch = 0;  // radians its top leans away from you: 0 upright, pi/2 lying face up (a table), -pi/2 face down
  Vec3 anchor;  // the spot it faces (eye height): yaw, height and distance are round this

  // Round another spot, staying exactly where it is: facing `a` from now on only as it moves.
  void anchor_at(Vec3 a);
  // Its middle at `centre`, its picture facing `out` (any way: a wall, a table, a ceiling). Facing straight up or
  // down, its bottom edge is towards `toward` (a flat direction: from where you are to it). Height and distance
  // from its anchor are kept; the anchor moves.
  void set_pose(Vec3 centre, Vec3 out, Vec3 toward = {0, 0, -1});

  Vec3 forward() const;  // from you towards the panel, flat
  Vec3 right() const;
  Vec3 up() const;   // along the picture, bottom to top (tilted with pitch)
  Vec3 out() const;  // the way the picture faces
  Vec3 centre() const;
  float panel_height() const { return width * aspect; }

  // The handle under each panel: grab it to move the panel, scroll on it to resize. In metres.
  float handle_width() const { return std::fmin(0.3f, width * 0.4f); }
  static constexpr float kHandleGap = 0.025f, kHandleHeight = 0.022f;
};

struct Hit {
  int panel = -1;  // index into Room::panels
  bool handle = false;  // on the panel's handle rather than its picture (u, v are then 0)
  float u = 0, v = 0;  // 0..1 across and down the panel, as the window's pixels run
  float t = 0;  // distance along the ray
};

struct Camera {
  Vec3 pos;         // where you stand (your eyes); the origin is your desk, where the panels are arranged round
  float yaw = 0;    // radians, positive turns right
  float pitch = 0;  // radians, positive looks up
  float fov_y = 70.0f * kPi / 180.0f;
  Vec3 look() const;
  void basis(Vec3& fwd, Vec3& right, Vec3& up) const;
  // A pixel of a w x h view into the room (pixel centres at +0.5), and back again.
  Ray ray(float px, float py, float w, float h) const;
  bool project(Vec3 p, float w, float h, float& px, float& py) const;  // false if behind you
};

inline Vec3 cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

// The point on the room's side of a panel at (u, v): the inverse of Room::pick.
Vec3 point_on(const Panel& p, float u, float v);
Vec3 handle_point(const Panel& p);  // the middle of the panel's handle

struct Room {
  std::vector<Panel> panels;
  Camera camera;
  std::string scene = "city8";  // the surroundings: "city8" (the apartment) or "none" (the plain grid)

  std::optional<Hit> pick(const Ray& ray) const;  // the nearest panel the ray meets, front side only
  // Where a panel at `distance` from you would go to sit on the ray: its yaw and height. The ray may start
  // anywhere (a hand); it's followed out to that distance round you, flat.
  static void place_on_ray(const Ray& ray, float distance, float& yaw, float& height);
  // The same round `anchor` (a panel's own) rather than the desk.
  static void place_on_ray(const Ray& ray, Vec3 anchor, float distance, float& yaw, float& height);
  // A new panel's spot: where you stand and look, facing you, nudged so it doesn't sit exactly on another.
  void place_new(Panel& p) const;

  std::string to_json() const;
  bool from_json(const std::string& text);  // false (and nothing changed) if it isn't a layout
};

// Finding saved panels' windows again: the open window with the same exe and title, else the same exe.
struct OpenWindow {
  uint64_t window = 0;
  std::string exe, title;
};
// For each panel with window == 0 (but web pages', which FullImmersion opens itself), picks an open window not
// already taken. Returns how many were found.
// Panel `i`, if an edge of it is within `reach` (metres) of an edge of a panel facing the same way, beside it
// or above or below: moved flush against that one, in its plane, lined up with it (tops, bottoms or middles
// side by side; left edges, right edges or middles stacked) where those are within `reach` too. True if it
// snapped.
bool snap_to_panels(std::vector<Panel>& panels, int i, float reach = 0.1f);

// Every panel tidied round `eye`, facing it, ahead along `yaw`: in rows on a curve `distance` out, the order
// they were in left to right, a little gap between, the bottom row's middles at eye height and any more rows
// stacked above it. Tilted ones stand up again.
void tidy(std::vector<Panel>& panels, Vec3 eye, float yaw, float distance = 1.7f);

int reattach(std::vector<Panel>& panels, const std::vector<OpenWindow>& open);

}  // namespace fi
