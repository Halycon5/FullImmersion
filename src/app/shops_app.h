// The shops in the room (see src/core/shops.h): their boards drawn with GDI, pointed at and clicked, the lines
// opened with ShellExecute, and the window each one opens pinned in front of you as a panel.
#pragma once
#include "app/renderer.h"
#include "common/desktop.h"
#include "core/room.h"
#include "core/shops.h"
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace fi {

struct ShopHit {
  int shop = -1;
  int row = -1;  // the line on its board, or -1 (its header or footer)
  float t = 0;   // distance along the ray
};

class ShopFront {
 public:
  // `dir`: %APPDATA%\FullImmersion, where shops.json lives.
  ShopFront(ID3D11Device* device, std::wstring dir) : device_(device), dir_(std::move(dir)) {}

  // From the app: the open windows, and pinning one (returns its panel, or -1). Logging.
  std::function<std::vector<OpenWindow>()> open_windows;
  std::function<int(const OpenWindow&)> pin;
  std::function<void(const std::string&)> log;
  // The floor under a room point: (x, z, highest y to look from) -> y. May be empty (no map).
  std::function<bool(float, float, float, float&)> ground;
  // The first wall on the line from a to b: how far along (0..1). False if none. May be empty (no map).
  std::function<bool(Vec3, Vec3, float&)> wall;

  // Reads shops.json again if it changed (looked at every couple of seconds); the first time, writes the starter
  // set. And the scripts folders, which are listed again as often.
  void refresh(double now_ms);
  // Where the boards stand: the map's placing round the desk (see place_map); map false without one.
  void place(bool map, Vec3 spawn, float spawn_yaw, float floor_y);

  std::optional<ShopHit> pick(const Ray& ray) const;
  void hover(const std::optional<ShopHit>& h) {
    if (h) hovered_.insert({h->shop, h->row});
  }
  // Opens a shop's line. True if Windows took it; the board says how it went either way.
  bool open(int shop, int row);
  // Pins the window a line opened, once it shows. Call each frame.
  void tick(double now_ms);

  // This frame's boards, appended as bare panels. Clears the hovers for the next frame.
  void add_draws(std::vector<PanelDraw>& draws);

  const std::vector<Shop>& shops() const { return shops_; }
  void put_here(int shop, const ShopPlace& where);  // moves a shop and saves the list
  // Carried by hand: each board's panel (as drawn), moved live to a pose, then saved where it was let go.
  const Panel* board_panel(int shop) const {
    return shop >= 0 && shop < (int)boards_.size() ? &boards_[shop].panel : nullptr;
  }
  void move_live(int shop, Vec3 centre, Vec3 out);
  void let_go(int shop);
  std::wstring path() const { return dir_ + L"\\shops.json"; }
  std::string json() const { return shops_to_json(shops_, true); }  // for agents: GET /shops
  bool map() const { return map_; }
  Vec3 spawn() const { return spawn_; }
  float spawn_yaw() const { return spawn_yaw_; }
  float floor_y() const { return floor_y_; }

 private:
  struct Board {
    Panel panel;
    ID3D11ShaderResourceView* picture = nullptr;
  };
  struct Texture {
    winrt::com_ptr<ID3D11Texture2D> tex;
    winrt::com_ptr<ID3D11ShaderResourceView> srv;
    bool used = true;
  };
  struct Pending {  // a line just opened: its window, when it comes, is pinned
    std::string name, exe;
    DWORD pid = 0;
    std::set<uint64_t> before;  // the windows open before
    double at = 0;
  };
  void load();
  void list_scripts();
  void lay_out();
  ID3D11ShaderResourceView* draw_board(int shop, int hover_row, const std::wstring& footer, uint32_t footer_rgb);
  void say(int shop, const std::string& text, bool bad);

  ID3D11Device* device_;
  std::wstring dir_;
  std::vector<Shop> shops_;
  std::vector<Board> boards_;
  std::vector<Panel> posts_;  // the legs each board stands on
  std::vector<uint32_t> post_colours_;
  std::map<uint32_t, winrt::com_ptr<ID3D11ShaderResourceView>> plain_;  // a flat colour, for posts
  ID3D11ShaderResourceView* plain(uint32_t rgb);
  std::map<std::wstring, Texture> textures_;
  std::set<std::pair<int, int>> hovered_;
  struct Said {
    std::string text;
    bool bad = false;
    double until = 0;
  };
  std::map<int, Said> said_;
  std::vector<Pending> pending_;
  double checked_at_ = -1e9, pending_at_ = 0;
  int64_t file_time_ = -1;
  bool map_ = false;
  Vec3 spawn_;
  float spawn_yaw_ = 0, floor_y_ = -1.6f;
  bool placed_ = false;
};

}  // namespace fi
