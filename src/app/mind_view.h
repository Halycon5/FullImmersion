// The mind space on the monitor: Home (or Ctrl+Alt+Home) swaps the city for a globe of stars round an empty
// centre, one for each project, subtask, goal and idea in %APPDATA%\FullImmersion\mind.json (src/core/mind.h):
// bases on the innermost shell, each layer deeper further out, linked by arcs, coloured by how each stands. It
// turns slowly. Fly round and through it freely and edit it in place:
//
//   WASD / arrows   fly where you look (Shift: faster)      Space / C   up / down     Q / E   turn
//   wheel           towards or away from the pointer        right-drag  look round
//   drag space      turn the globe                          drag a star  move it round its shell
//   Ctrl+drag       from one star onto another: link them (a menu asks how; again to change or remove it)
//   right-click a star or space: everything else            double-click  open what the star points to
//   N  a new star at the pointer (on a star: its subtask)   F2 rename   Delete remove
//   F  see everything   T  face the middle   G  go to the middle   O  turning on/off   H  the legend
//   Home / Esc  back to the city
//
// In the middle stands the Library (src/app/library_view.h): every wiki page of E:\Library as a book on its
// shelves. Click a book to read it, right-click for its links, Ctrl+F (or F3) to find, L to stand among them.
//
// The file is read again whenever it changes on disk, so Milk's edits and agents' show up at once.
#pragma once
#include "app/cards.h"
#include "app/library_view.h"
#include "app/renderer.h"
#include "core/agents.h"
#include "core/mind.h"
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace fi {

class MindView {
 public:
  std::function<void(const std::string&)> log;
  bool read_only = false;  // --headless: shown, never saved

  void init(const std::wstring& data_dir);  // reads the map, or writes the first one
  bool on() const { return on_; }
  void enter(Renderer& r);  // the board instead of the city (the caller puts the city's scene back on leave)
  void leave(Renderer& r);
  bool wants_leave() const { return leave_; }

  Camera& camera() { return cam_; }
  View view(float aspect) const;
  // Each frame while on: the file, the keys (if the room has the keyboard), and what to draw.
  void frame(float dt, bool keys, HWND hwnd, Renderer& r, Cards& cards);
  const std::vector<PanelDraw>& draws() const { return draws_; }
  const std::vector<Beam>& beams() const { return beams_; }
  // The mouse, at `local` in the window (the middle while the mouse looks round). take_keys brings the keyboard
  // to the room.
  void on_mouse(HWND hwnd, UINT msg, WPARAM wp, POINT local, Renderer& r, const std::function<void()>& take_keys);
  // Agents' routes (GET /mind, POST /mind/...), on or not.
  std::optional<AgentReply> handle(const AgentRequest& req);
  void flush();  // a save that was waiting, now
  LibraryView& library() { return library_; }
  std::wstring path() const { return path_; }

 private:
  enum class Drag { None, Spin, Star, Link, Look };
  void fit(float aspect);
  void look_at(Vec3 p);
  Vec3 on_sphere(const Ray& ray, float r) const;
  void changed();  // the map changed here: save soon, draw again
  void save();
  void reload_if_changed();
  void rebuild(Renderer& r);
  void hover_at(POINT local, Renderer& r);
  void star_menu(HWND hwnd, int i, POINT local, Renderer& r);
  void board_menu(HWND hwnd, POINT local, Renderer& r);
  void link_menu(HWND hwnd, int from, int to);
  void add_star(HWND hwnd, StarKind kind, Vec3 at, const std::string& part_of = "");
  void rename(HWND hwnd, int i);
  void open_star(HWND hwnd, int i);

  void library_keys(HWND hwnd, const std::function<bool(int)>& pressed, const std::function<bool(int)>& key);
  void go_to_library();

  MindMap map_;
  LibraryView library_;
  int built_lib_ = -1;
  std::wstring path_;
  FILETIME known_{};    // the file's time as we last read or wrote it
  double checked_ = 0, save_at_ = 0;
  bool save_due_ = false;
  bool on_ = false, leave_ = false, dirty_ = true, fitted_ = false, moving_ = false;
  bool legend_ = true, orbit_ = true;
  Camera cam_;
  Quat spin_;           // how far the globe has turned
  float aspect_ = 16.f / 9.f;
  int hovered_ = -1, chosen_ = -1;
  int built_hover_ = -2, built_chosen_ = -2;
  Vec3 built_pos_;
  float built_yaw_ = 0, built_pitch_ = 0;
  Scene scene_;
  std::vector<Panel> labels_;
  std::vector<PanelDraw> draws_;
  std::vector<Beam> beams_;
  // the mouse
  Drag drag_ = Drag::None;
  POINT down_{}, last_{};
  bool moved_ = false;
  int drag_star_ = -1;
  float look_yaw_ = 0, look_pitch_ = 0;
  std::optional<Vec3> link_to_;  // the rubber band's end while linking
  POINT pointer_{-1, -1};
  DWORD last_click_ms_ = 0;
  int last_click_star_ = -1;
  std::map<int, bool> was_down_;  // keys, for presses
};

}  // namespace fi
