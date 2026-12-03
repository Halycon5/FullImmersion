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
#include <optional>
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

  // The remote under the TV: play/pause, stop, back and ahead 10 s, previous, next, and a bar to seek on, for
  // what's on the TV or else whatever plays (music too). Click it with the mouse or a controller from anywhere.
  bool click(const Ray& r);   // true if the ray is on the remote (and a button there was pressed)
  void hover(const Ray* r);   // lights the button the pointer is on; null: none

  // Our own video (the video radio, src/app/radio.h) instead of what plays on the PC: given every frame it's on
  // (nullopt: it's off), before update(). The remote then drives it, through `send`.
  struct Own {
    ID3D11ShaderResourceView* picture = nullptr;  // sRGB; null: nothing to show yet (a dark screen)
    float aspect = 9.0f / 16;                     // height / width
    MediaSession now;                             // what plays, as Windows would say it
    double read_at = 0;                           // when now.position was read
    std::function<void(MediaCommand, double)> send;
  };
  void show_own(std::optional<Own> own) { own_ = std::move(own); }
  bool showing_own() const { return own_.has_value(); }

 private:
  void watch(HWND w);
  void read_motion();
  void save() const;
  std::optional<RemoteHit> remote_at(const Ray& r) const;
  void draw_remote();  // its picture, again if anything on it changed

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

  // The remote.
  Panel remote_;
  bool remote_shown_ = false;
  std::string remote_app_;      // the session it drives
  MediaSession remote_now_;     // as last read
  double remote_read_at_ = 0;   // when (its position runs on from then while playing)
  RemoteHit::Part hovered_ = RemoteHit::Part::None;
  winrt::com_ptr<ID3D11Texture2D> remote_tex_;
  winrt::com_ptr<ID3D11ShaderResourceView> remote_srv_;
  std::string remote_drawn_;    // what its picture shows now
  std::optional<Own> own_;
};

}  // namespace fi
