// The TV: whatever video plays on the PC, live on a screen hung on a wall of the city. Windows says what's
// playing (src/common/media.h); its window is captured, the moving part of it found (a browser's video, not
// its tabs), and drawn as two bare panels, a frame and a screen. Sound stays where it is. Nothing here touches
// the window: no input, no moving it, no restoring it.
#pragma once
#include "app/renderer.h"
#include "common/capture.h"
#include "common/media.h"
#include "core/tv.h"
#include <functional>
#include <memory>
#include <string>

namespace fi {

class Tv {
 public:
  using Log = std::function<void(const std::string&)>;
  Tv(ID3D11Device* device, std::wstring save_path, Log log);

  // A new scene: hangs the TV where it was hung for this desk (`desk`: the desk's spot in the map, x y z yaw),
  // else on the best wall near the desk. No walls (the grid) takes the TV down.
  void place(const Scene& scene, const float desk[4]);
  // "Hang the TV here": on the wall the ray meets. False (and the TV stays put) if no wall fits it there.
  bool hang(const Ray& r);
  bool can_hang() const { return !walls_.empty(); }
  bool hung() const { return spot_.has_value(); }
  // Carried by hand: its frame (what you take hold of), moved live, saved when let go. Off its wall it floats
  // where it's put (no stand).
  const Panel* grab_panel() const { return spot_ ? &frame_ : nullptr; }
  void move_live(Vec3 centre, Vec3 out);
  void let_go() { save(); }

  void update(HWND own);  // every frame: what plays, its window, its new pictures
  void add_draws(std::vector<PanelDraw>& draws) const;
  std::string showing() const;  // "Chrome: <title>" or "" (for the log, and agents)

 private:
  void watch(HWND w);
  void read_motion();
  void save() const;

  winrt::com_ptr<ID3D11Device> device_;
  winrt::com_ptr<ID3D11DeviceContext> ctx_;
  std::wstring save_path_;
  Log log_;
  MediaWatch media_;
  Collider walls_;  // the scene's solid walls
  std::optional<TvSpot> spot_;
  float desk_[4] = {};
  Panel frame_, screen_, stand_;

  std::unique_ptr<WindowCapture> cap_;
  std::string app_, title_;
  double checked_at_ = 0, lost_at_ = 0;

  // Finding the video in the window: a small mip read back a frame later, never waiting on the GPU.
  MotionMap motion_;
  winrt::com_ptr<ID3D11Texture2D> staging_;
  UINT staging_w_ = 0, staging_h_ = 0, staging_mip_ = 0;
  bool staged_ = false;
  double motion_at_ = 0, crop_at_ = 0;
  UvRect crop_, candidate_;
  bool fullscreen_ = false;
};

}  // namespace fi
