// The gallery: Milk's Hydrus Network client in the room (see src/core/hydrus.h). A browser board in front of you
// with her feeds down its side (the inbox her subscriptions fill, her open pages, the archive, searches of her
// own and one she types) and their thumbnails; a click takes a file into your hand, and wherever it's put down
// (on a wall, laid on a table, in the air) it stays, in gallery.json. Stills are shown as they are, gifs play their
// frames, videos play (silent until she turns their sound on) and loop.
//
// Hydrus is only ever asked, over its Client API on this PC, with the key in hydrus.json: nothing is changed in it
// but a page opened when she asks to "show it in Hydrus".
#pragma once
#include <d3d11.h>
#include <winrt/base.h>

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "app/renderer.h"
#include "core/hydrus.h"

namespace fi {

class HydrusPool;
class VideoPlayer;

class Gallery {
 public:
  using Log = std::function<void(const std::string&)>;
  Gallery(ID3D11Device* device, std::wstring dir, Log log);
  ~Gallery();

  // --- Hydrus ---
  enum class Link { Unknown, NoHydrus, NoKey, Asking, BadKey, Connected };
  Link link() const { return link_; }
  bool connected() const { return link_ == Link::Connected; }
  std::string status() const { return status_; }  // a line saying how it stands, for the browser's foot
  void connect();  // asks Hydrus for a key (Milk approves it there); it's saved when she has
  std::wstring settings_path() const { return dir_ + L"\\hydrus.json"; }
  std::wstring gallery_path() const { return dir_ + L"\\gallery.json"; }

  // --- the browser ---
  void open();  // the feeds (and Hydrus's pages) read again
  void close();
  bool is_open() const { return open_; }
  GalleryBrowser& browser() { return browser_; }
  ID3D11ShaderResourceView* picture(const GalleryBrowser::Hit& hover);  // drawn again when anything on it changed
  const std::vector<uint32_t>& pixels() const { return pixels_; }        // as last drawn, BGRA (for a PNG)
  // A click on it: a tile gives its file, to be taken into your hand.
  std::optional<HydrusFile> click(const GalleryBrowser::Hit& h);
  void wheel(int steps, const GalleryBrowser::Hit& at);
  bool type(wchar_t c);  // a letter of a search ('\r' runs it, Esc clears it); false when there was nothing to clear

  // --- what hangs ---
  void place(bool map, Vec3 spawn, float spawn_yaw, float floor_y);  // a new scene: each where it was
  int hang(const HydrusFile& f, Vec3 centre, Vec3 out);  // a new one; its index
  int count() const { return int(hung_.size()); }
  const HungPicture& hung(int i) const { return hung_[i].p; }
  const Panel* panel(int i) const { return i >= 0 && i < count() ? &hung_[i].panel : nullptr; }
  void move_live(int i, Vec3 centre, Vec3 out);
  void let_go(int i);  // saved
  void remove(int i);
  void resize(int i, float times);
  void toggle_sound(int i);
  void show_in_hydrus(int i);
  std::string label(int i) const;  // "a video, 1920 x 1080" or its hash's start
  // The picture a ray meets (not its handle): its index and how far.
  std::optional<std::pair<int, float>> pick(const Ray& r) const;

  void tick(double now_ms);  // every frame: answers from Hydrus, videos' and gifs' new frames
  void add_draws(std::vector<PanelDraw>& draws) const;

 private:
  struct Thumb {
    int w = 0, h = 0;
    std::vector<uint32_t> px;  // BGRA, already laid over the tile's colour
    bool failed = false;
  };
  struct Hung {
    HungPicture p;
    Panel panel;
    winrt::com_ptr<ID3D11ShaderResourceView> srv;  // a still's
    std::vector<winrt::com_ptr<ID3D11ShaderResourceView>> frames;  // a gif's
    std::vector<int> delays;  // each frame's, ms
    double frame_at = 0;
    int frame = 0;
    std::shared_ptr<VideoPlayer> video;
    bool loading = false, failed = false;
    int serial = 0;  // which load is its own (a picture taken down and another hung may share an index)
  };
  void load_settings();
  void save_settings() const;
  void load_gallery();
  void save_gallery() const;
  void verify();
  void read_pages();
  void build_feeds();
  void read_feed();
  void want_visible();  // metadata and thumbnails for what's on screen
  void load(Hung& h);
  void set_pose(Hung& h);
  void get(const std::string& path, std::function<void(int, std::string&)> done);
  winrt::com_ptr<ID3D11ShaderResourceView> upload(const std::vector<uint32_t>& rgba, int w, int h, bool mips);

  winrt::com_ptr<ID3D11Device> device_;
  winrt::com_ptr<ID3D11DeviceContext> ctx_;
  std::wstring dir_;
  Log log_;
  std::unique_ptr<HydrusPool> pool_;
  HydrusSettings settings_;
  Link link_ = Link::Unknown;
  std::string status_ = "Looking for Hydrus...";
  double ask_until_ = 0, next_verify_ = 0;
  std::string asked_key_;  // a key asked for, not approved yet

  // The browser.
  bool open_ = false;
  GalleryBrowser browser_;
  std::vector<HydrusPage> pages_;
  std::vector<HydrusFeed> feeds_;
  std::optional<HydrusFeed> typed_;
  int gen_ = 0;  // which feed's answers are wanted (older ones are dropped)
  bool feed_loading_ = false;
  std::string feed_error_;
  std::vector<int64_t> ids_;
  std::map<int64_t, HydrusFile> meta_;
  std::set<int64_t> meta_asked_;
  std::map<int64_t, Thumb> thumbs_;
  std::set<int64_t> thumb_asked_;
  bool dirty_ = true;
  std::string drawn_;
  winrt::com_ptr<ID3D11Texture2D> tex_;
  winrt::com_ptr<ID3D11ShaderResourceView> srv_;
  std::vector<uint32_t> pixels_;

  // What hangs.
  std::vector<Hung> hung_;
  int serial_ = 0;
  bool map_ = false, placed_ = false;
  Vec3 spawn_;
  float spawn_yaw_ = 0, floor_y_ = -1.6f;
};

}  // namespace fi
