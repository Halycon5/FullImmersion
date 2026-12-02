// Things in the room (see src/core/things.h): programs and scripts as cases you can pick up. Each case is drawn as
// five card faces (the program's own icon and name on the front, its name down the spine), clicked to open what it
// holds, carried to a shelf or a table and left there.
#pragma once
#include "app/launch.h"
#include "app/renderer.h"
#include "core/things.h"
#include <array>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace fi {

struct ThingHit {
  int thing = -1;
  float t = 0;
};

class ThingFront {
 public:
  ThingFront(ID3D11Device* device, std::wstring dir) : device_(device), dir_(std::move(dir)) {}

  std::function<std::vector<OpenWindow>()> open_windows;
  std::function<int(const OpenWindow&)> pin;
  std::function<void(const std::string&)> log;
  // The highest floor (or shelf, or table) under (x, z) no higher than `top`, within `depth` below it.
  std::function<bool(float, float, float, float, float&)> ground;
  // The list written the first time (things.json doesn't exist yet).
  std::vector<Thing> starters;

  void refresh(double now_ms);  // things.json again if it changed (every couple of seconds)
  void place(bool map, Vec3 spawn, float spawn_yaw, float floor_y);
  void tick(double now_ms);     // once a frame, before hovers: pins what opened, drops unused pictures

  std::optional<ThingHit> pick(const Ray& ray) const;
  void hover(int thing) { hovered_ = thing; }
  bool open(int thing);
  void add_draws(std::vector<PanelDraw>& draws);

  // Putting things in the world, and taking them out.
  int add(Thing t, Vec3 bottom, Vec3 out);  // settled on what's under `bottom`; returns its index
  void remove(int thing);
  void resize(int thing, float times);
  void face(int thing, Vec3 eye);  // turns its front to look at `eye`

  // Carried by hand (the app's carrying, as for a shop's board): its front as a panel, then where it's held.
  const Panel* front_panel(int thing) const;
  void move_live(int thing, Vec3 centre, Vec3 out, Vec3 eye);
  void let_go(int thing);  // settles it on what's under it, and saves

  const std::vector<Thing>& things() const { return things_; }
  std::string json() const { return things_to_json(things_); }
  std::wstring path() const { return dir_ + L"\\things.json"; }
  // Where a thing put in front of you lands: `ahead` metres the way you face from `eye`, on what's under it.
  Vec3 spot_ahead(Vec3 eye, float yaw, float ahead) const;

 private:
  struct Shape {
    ThingPose pose;
    std::array<Panel, 5> faces;
  };
  struct Picture {
    winrt::com_ptr<ID3D11ShaderResourceView> srv;
    bool used = true;
  };
  void load();
  void save();
  void lay_out();
  Shape shape_of(const Thing& t, const ThingPose& pose) const;
  Vec3 settled(Vec3 bottom) const;
  ID3D11ShaderResourceView* picture(int thing, Face face, bool hovered);
  void say(int thing, const std::string& text, bool bad);

  ID3D11Device* device_;
  std::wstring dir_;
  std::vector<Thing> things_;
  std::vector<Shape> shapes_;
  std::map<std::wstring, Picture> pictures_;
  std::map<std::wstring, std::vector<uint32_t>> icons_;  // 256 x 256, by expanded path
  struct Said {
    std::string text;
    bool bad = false;
    double until = 0;
  };
  std::map<int, Said> said_;
  PinWatch watch_;
  int hovered_ = -1;
  double checked_at_ = -1e9;
  int64_t file_time_ = -1;
  bool map_ = false, placed_ = false;
  Vec3 spawn_;
  float spawn_yaw_ = 0, floor_y_ = -1.6f;
};

}  // namespace fi
