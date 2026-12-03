// The radios in the room (see src/core/radio.h): a music radio and a video radio you switch on with a click. Each
// is a face standing in the world (a speaker grille, a little display, power / station / previous / play / next),
// carried by the handle under it like the TV.
//
// They play natively: libmpv (libmpv-2.dll) plays, yt-dlp (yt-dlp.exe) finds YouTube's streams; neither is a
// browser. Both are looked for in the data folder's radio\ (tools\get_radio_parts.ps1 puts them there), beside
// FullImmersion.exe, or on the PATH; without them the radio says what's missing. The music radio plays sound
// only. The video radio draws its pictures (libmpv's software renderer, on a thread of its own) and hands them to
// the TV, whose remote then drives it.
//
// Signed in to YouTube (once, on a page in the room: the spawn menu's "Sign in to YouTube"), the radios play her
// own: the sign-in's cookies are written to radio\cookies.txt for yt-dlp. Until then, the stations made from
// searches.
#pragma once
#include "app/renderer.h"
#include "core/radio.h"
#include "core/tv.h"
#include <atomic>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace fi {

class Tv;
struct MpvLib;  // libmpv's functions, found at run time (radio.cpp)

// One libmpv player: a playlist, sound out of the PC, and (video) its newest picture.
class Player {
 public:
  using Log = std::function<void(const std::string&)>;
  Player(const MpvLib& lib, bool video, const std::wstring& ytdl, const std::wstring& cookies, Log log);
  ~Player();
  Player(const Player&) = delete;
  Player& operator=(const Player&) = delete;
  bool ok() const { return mpv_ != nullptr; }

  void play(const std::vector<std::string>& urls);  // replaces the playlist, shuffled, and starts
  void command(MediaCommand c, double seconds = 0);
  void volume(float v);  // 0..100

  struct State {
    std::string title, artist, error;
    double position = -1, duration = 0;
    bool paused = false, idle = true, loading = false;
    int width = 0, height = 0;  // the video's (0: none)
    double read_at = 0;         // when position was (it runs on from then while playing)
  };
  State state() const;
  // The newest picture since `serial` (BGRA, top row first, alpha 255): true and the picture if there's a newer.
  bool frame(uint64_t& serial, std::vector<uint32_t>& px, int& w, int& h) const;

 private:
  void events();  // the event thread
  void render();  // the picture thread (video)
  const MpvLib& lib_;
  void* mpv_ = nullptr;     // mpv_handle*
  void* render_ = nullptr;  // mpv_render_context*
  bool video_;
  Log log_;
  mutable std::mutex mu_;
  State st_;
  std::vector<uint32_t> px_;
  int pw_ = 0, ph_ = 0;
  uint64_t serial_ = 0;
  int64_t count_ = 0;  // the playlist's length, as last told
  std::atomic<bool> stop_{false};
  std::condition_variable wake_;
  std::mutex wake_mu_;
  bool redraw_ = false;
  std::thread events_, renderer_;
  friend void on_mpv_update(void*);
};

class Radios {
 public:
  using Log = std::function<void(const std::string&)>;
  Radios(ID3D11Device* device, std::wstring dir, Log log);  // dir: the data folder's radio\ .
  ~Radios();

  // A new scene (or desk): the radios stand where they were put for this desk, else beside it.
  void place(const float desk[4]);
  void update(Tv* tv);  // every frame: the players' news, the faces, the video to the TV
  void add_draws(std::vector<PanelDraw>& draws) const;

  bool click(const Ray& r);  // true if the ray is on a radio (and what's there was pressed)
  void hover(const Ray* r);
  bool wheel(const Ray& r, int steps);  // the wheel on a radio: its volume
  std::optional<float> distance(const Ray& r) const;  // how far along the ray a radio is

  // Carried by hand (the app's carrying, as for the TV): its face, moved live, saved when let go.
  const Panel* grab_panel(int which) const { return &face_[which]; }
  void move_live(int which, Vec3 centre, Vec3 out);
  void let_go(int) { save_state(); }

  bool on(int which) const { return on_[which]; }
  void switch_on(int which, bool on);
  std::string now_playing(int which) const;  // "" when off
  std::string station_name(int which) const;

  // The sign-in: cookies from the YouTube page in the room. True if it holds a sign-in (and was written).
  bool take_cookies(const std::vector<WebCookie>& cookies);
  bool signed_in() const { return signed_in_; }
  std::wstring stations_path() const { return dir_ + L"\\radio.json"; }
  std::wstring dir() const { return dir_; }
  std::string missing() const;  // what isn't installed ("" if both are)

 private:
  void load_stations();
  void save_state() const;
  bool ensure_lib();
  void start(int which);
  void draw_face(int which);
  RadioKind kind(int which) const { return RadioKind(which); }
  std::optional<std::pair<int, RadioHit>> at(const Ray& r) const;

  ID3D11Device* device_;
  winrt::com_ptr<ID3D11DeviceContext> ctx_;
  std::wstring dir_;
  Log log_;
  std::unique_ptr<MpvLib> lib_;
  bool lib_tried_ = false;
  std::wstring ytdl_, mpv_dll_;
  RadioStations stations_;
  int64_t stations_time_ = -1;
  double stations_checked_ = -1e9;
  RadioState state_;
  float desk_[4] = {};
  bool placed_ = false;
  bool signed_in_ = false;
  bool on_[kRadioCount] = {false, false};
  std::unique_ptr<Player> player_[kRadioCount];
  Panel face_[kRadioCount];
  std::string said_[kRadioCount];  // a line for the display when there's nothing playing (what's wrong)
  RadioHit::Part hovered_[kRadioCount] = {RadioHit::Part::None, RadioHit::Part::None};
  winrt::com_ptr<ID3D11Texture2D> face_tex_[kRadioCount];
  winrt::com_ptr<ID3D11ShaderResourceView> face_srv_[kRadioCount];
  std::string drawn_[kRadioCount];
  // The video radio's pictures.
  uint64_t video_serial_ = 0;
  std::vector<uint32_t> video_px_;
  int video_w_ = 0, video_h_ = 0;
  winrt::com_ptr<ID3D11Texture2D> video_tex_;
  winrt::com_ptr<ID3D11ShaderResourceView> video_srv_;
};

}  // namespace fi
