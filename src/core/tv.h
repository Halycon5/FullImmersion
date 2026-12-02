// The TV: whatever video is playing on the PC, on a screen hung on a wall of the city.
// Here, the parts with no platform and no GPU: which playing thing to show, which window it's in, where the
// moving picture sits in that window (a browser's video, not its tabs), and where on a wall the TV hangs.
// The Windows side (the media sessions, the capture) is src/common/media.h and src/app/tv.h.
#pragma once
#include "core/map.h"
#include "core/room.h"
#include "core/vec.h"
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace fi {

// One app's media session, as Windows reports it (GlobalSystemMediaTransportControls).
struct MediaSession {
  enum class Status { Other, Paused, Playing };
  enum class Kind { Unknown, Music, Video, Image };
  std::string app;  // its AppUserModelID: "Chrome", "MSEdge", "308046B0AF4A39CB" (Firefox), "vlc.exe", ...
  std::string title, artist;
  Status status = Status::Other;
  Kind kind = Kind::Unknown;
  double position = -1;  // seconds in, as of when it was read (-1: the app doesn't say)
  double duration = 0;   // seconds long (0: the app doesn't say, or it's live)
};

// What the TV should show: a playing video over anything else, then anything playing that isn't music; while
// nothing plays, what it showed last (`current`, an app id) if that's still there and paused. -1: nothing.
int pick_session(const std::vector<MediaSession>& sessions, const std::string& current);

// What the remote drives: what's on the TV (`tv`, an app id); else whatever plays, music too, staying on what it
// drove last (`current`); else what it drove last, paused; else anything paused. -1: nothing to drive.
int pick_remote_session(const std::vector<MediaSession>& sessions, const std::string& tv, const std::string& current);

// What the remote can send.
enum class MediaCommand { TogglePlay, Stop, Next, Previous, Back, Ahead, SeekTo };
constexpr double kSkipSeconds = 10;  // Back and Ahead

// The remote under the TV: a picture kRemoteW x kRemoteH, the title along its top, a progress bar under that
// (click it to seek), and six buttons along the bottom. What's at (u, v) of it (0..1 across and down).
constexpr int kRemoteW = 1200, kRemoteH = 230;
struct RemoteHit {
  enum class Part { None, Previous, Back, TogglePlay, Stop, Ahead, Next, Progress } part = Part::None;
  float fraction = 0;  // on the progress bar: how far along (0..1)
};
RemoteHit remote_hit(float u, float v);
// The buttons' and the bar's rectangles in the picture's pixels, for drawing it: button i of 6 (in RemoteHit's
// order, from Previous), and the bar.
void remote_button_rect(int i, int& x0, int& y0, int& x1, int& y1);
void remote_bar_rect(int& x0, int& y0, int& x1, int& y1);
std::string media_clock_text(double seconds);  // 75 -> "1:15", 3725 -> "1:02:05"

// The exe an app id most likely runs as, lower case without ".exe" ("Chrome" -> "chrome"). Empty if unknown.
std::string exe_hint(const std::string& app);
bool is_browser(const std::string& app);  // Chrome, Edge, Firefox, Brave, Opera, Vivaldi
// The window a session plays in: one whose title holds the media's title (a browser tab's title is the video's)
// and whose exe fits the app, else the app's only (or first) window. 0 if none fits.
uint64_t match_window(const MediaSession& s, const std::vector<OpenWindow>& windows);

// Where in a window the picture moves: grey frames (w x h cells, 0..255) fed in one by one; a cell that keeps
// changing is video. The rectangle comes back in 0..1 of the window, or the whole window when nothing (or
// nearly everything) moves.
struct UvRect {
  float u0 = 0, v0 = 0, u1 = 1, v1 = 1;
  bool whole() const { return u0 <= 0 && v0 <= 0 && u1 >= 1 && v1 >= 1; }
};
class MotionMap {
 public:
  MotionMap(int w = 160, int h = 90) : w_(w), h_(h), heat_(size_t(w) * h, 0.0f) {}
  void reset();
  void add(const std::vector<uint8_t>& grey);  // w x h, top row first
  // The moving rectangle, `aspect` (width / height of the window, in pixels) used to round it to 16:9 or 4:3
  // when it's close to either.
  UvRect rect(float aspect) const;
  int samples() const { return samples_; }
  int width() const { return w_; }
  int height() const { return h_; }

 private:
  int w_, h_;
  std::vector<float> heat_;  // how often each cell changed lately (decays)
  std::vector<uint8_t> last_;
  int samples_ = 0;
};
// A B8G8R8A8 picture (pw x ph) shrunk to w x h grey cells, for MotionMap::add.
std::vector<uint8_t> grey_cells(const std::vector<uint32_t>& px, int pw, int ph, int w, int h);

// Where the TV hangs: its middle, the way its picture faces (flat), how wide it is. In the room's space.
struct TvSpot {
  Vec3 centre;
  Vec3 out{0, 0, 1};
  float width = 2.4f;
  float stand = 0;  // on the floor: how far its stand reaches down from the bottom of the screen; 0 on a wall
};
// The walls a TV can hang on: the scene's opaque ones (no glass, signs or screens of its own).
Collider solid_walls(const Scene& s);
// The best wall round `eye` for a TV `width` wide (16:9): flat and clear for the whole screen, facing you,
// near `distance` metres away; ahead (yaw 0) is avoided (the panels are ahead). Flat means flat: a window's
// frame or a pipe in front of the wall rules it out. `c` is best solid_walls().
std::optional<TvSpot> find_wall_for_tv(const Collider& c, Vec3 eye, float width = 2.4f, float distance = 5.0f);
// The wall a ray (the pointer) meets, within `reach`, if a TV `width` wide fits flat on it there; or the floor it
// meets first, for a TV on a stand facing back along the ray, if nothing's in its way.
std::optional<TvSpot> wall_on_ray(const Collider& c, const Ray& r, float width = 2.4f, float reach = 30.0f);

// The TV's panels from its spot: the frame (a little bigger, a little behind), the screen (`aspect` its
// picture's height / width) and, standing on the floor, its stand (width 0 on a wall).
void tv_panels(const TvSpot& s, float aspect, Panel& frame, Panel& screen, Panel& stand);

// tv.txt in the data folder: the desk's spot in the map ("x y z yaw") and the TV's, so a TV hung for one desk
// isn't hung in the air for another.
std::string tv_spot_text(const float desk[4], const TvSpot& s);
std::optional<TvSpot> tv_spot_from_text(const std::string& text, const float desk[4]);

}  // namespace fi
