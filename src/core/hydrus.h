// The gallery: Milk's Hydrus Network client, as feeds she scrolls in the room (her inbox, where her subscriptions'
// new files land; her open pages, downloader and subscription pages among them; searches of her own), and the
// pictures and videos she takes out of them and hangs on walls, where they stay.
//
// Hydrus's Client API (http://127.0.0.1:45869 unless she moved it) is asked with an access key that has
// "search for and fetch files" (3) and "manage pages" (4). Its settings, in %APPDATA%\FullImmersion\hydrus.json:
//
//   {"api": "http://127.0.0.1:45869", "key": "<64 hex>",
//    "feeds": [{"name": "Foxes", "tags": ["species:fox", "system:archive"]}, ...]}
//
// What hangs where, in gallery.json beside it:
//
//   {"pictures": [{"id": 1234, "hash": "<sha256>", "mime": "video/mp4", "aspect": 0.5625, "width": 0.9,
//                  "map": [x, y, z], "out": [x, y, z], "sound": false}, ...]}
//
// "map" is RP_City8's own metres (and "out" turned as the map is); "desk" instead of "map" is round the desk.
// This is the part with no platform: the API's paths and answers, the browser's layout, and placing. The rest is
// src/app/gallery.h.
#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "core/room.h"
#include "core/vec.h"

namespace fi {

// --- the Client API ---
constexpr int kHydrusSearchFiles = 3, kHydrusManagePages = 4;  // the permissions asked for

struct HydrusFeed {
  enum class Kind { Search, Page } kind = Kind::Search;
  std::string name;
  std::vector<std::string> tags;  // a search's (system predicates too: "system:inbox")
  std::string page_key;           // a page's (regenerated whenever Hydrus restarts: never saved)
  int sort = 2;                   // file_sort_type: 2 import time
  bool ascending = false;         // newest first
  bool own = false;               // one of Milk's own (in hydrus.json), not one of ours
};

struct HydrusSettings {
  std::string api = "http://127.0.0.1:45869";
  std::string key;  // the access key; empty: not connected yet
  std::vector<HydrusFeed> feeds;  // her own searches
  int limit = 1000;               // the most files a search brings back
};
bool parse_hydrus_settings(const std::string& text, HydrusSettings& out, std::string& err);
std::string hydrus_settings_json(const HydrusSettings& s);

// The feeds there always are, before hers and the pages: the inbox (new files, a subscription's among them), the
// last day's imports, the archive, everything.
std::vector<HydrusFeed> standard_feeds();
// A search typed in the browser ("fox, white fur" -> two tags), as a feed. Empty if nothing was typed.
std::optional<HydrusFeed> typed_feed(const std::string& typed);

std::string url_encode(const std::string& s);
// Paths (and queries) on the API, for the access key to be sent beside them as its header.
std::string hydrus_search_path(const HydrusFeed& f, int limit);
std::string hydrus_page_info_path(const std::string& page_key);
std::string hydrus_metadata_path(const std::vector<int64_t>& ids);
std::string hydrus_thumbnail_path(int64_t id);
std::string hydrus_file_path(int64_t id);
std::string hydrus_request_permissions_path(const std::string& name);
// A file's address with the key in it, for a player that can't send headers (Media Foundation).
std::string hydrus_file_url(const std::string& api, const std::string& key, int64_t id);
// The body of POST /manage_pages/new_page: a search page holding just these files ("show it in Hydrus").
std::string hydrus_show_files_body(const std::vector<std::string>& hashes, const std::string& name);

// Where the API lives: http or https, host and port, from "http://127.0.0.1:45869".
struct HydrusAddress {
  bool https = false;
  std::string host = "127.0.0.1";
  int port = 45869;
};
bool parse_hydrus_address(const std::string& api, HydrusAddress& out);

// The answers.
struct HydrusPage {
  std::string name, key;
  int type = 0;      // 1 gallery downloader, 2 simple downloader, 6 file search, 7 URL downloader, 9 watcher, ...
  std::string path;  // its page of pages, "subs / art" (empty at the top)
};
// The media pages (those that hold files), in the order Hydrus shows them, from GET /manage_pages/get_pages.
bool parse_hydrus_pages(const std::string& text, std::vector<HydrusPage>& out);
// File ids, from a search ("file_ids") or a page's info ("media": {"hash_ids"}).
bool parse_hydrus_file_ids(const std::string& text, std::vector<int64_t>& out);
struct HydrusFile {
  int64_t id = -1;
  std::string hash, mime, ext;
  int width = 0, height = 0;
  double duration = 0;  // seconds (0: a still)
  int frames = 0;
  bool audio = false;
  bool video() const;  // video/*: played by Media Foundation (a gif is animated as pictures)
  float aspect() const { return width > 0 && height > 0 ? float(height) / float(width) : 1.0f; }  // height / width
};
bool parse_hydrus_metadata(const std::string& text, std::vector<HydrusFile>& out);
bool parse_hydrus_access_key(const std::string& text, std::string& key);  // GET /request_new_permissions
// GET /verify_access_key: whether it may search and manage pages.
bool parse_hydrus_verify(const std::string& text, bool& can_search, bool& can_pages, std::string& name);
std::string page_type_name(int type);

// --- the browser: a board in front of you, the feeds down its side, a grid of thumbnails ---
struct GalleryBrowser {
  static constexpr int kW = 1280, kH = 800;
  static constexpr int kSide = 260, kTop = 92, kPad = 18, kThumb = 150, kGap = 12, kFeedH = 38, kFoot = 40;

  struct Rect {
    int x = 0, y = 0, w = 0, h = 0;
    bool has(float px, float py) const { return px >= x && py >= y && px < x + w && py < y + h; }
  };
  struct Hit {
    enum Kind { None, Feed, Tile, Close, Up, Down, Search, Connect } kind = None;
    int index = -1;  // Feed: its index; Tile: the file's index in the feed
  };

  std::vector<std::string> feeds;  // their names, down the side
  int feed = 0;
  int feed_scroll = 0;  // feeds scrolled down, when there are more than fit
  int count = 0;        // files in the feed shown
  int scroll = 0;       // rows scrolled down
  std::string typed;    // a search being typed
  bool connected = false;

  int columns() const;
  int rows() const;
  int max_scroll() const;
  int feeds_shown() const;  // how many fit down the side
  void wheel(int steps);    // positive scrolls up
  void wheel_feeds(int steps);
  void pick_feed(int i);    // and back to its top
  // Every file a slot shows now: [first, first + slots).
  int first() const { return scroll * columns(); }
  int slots() const { return columns() * rows(); }

  Rect feed_rect(int i) const;  // i among all feeds; empty if scrolled out of sight
  Rect tile_rect(int slot) const;
  Rect thumb_rect(int slot) const;  // the picture's square within its tile
  Rect close_rect() const;
  Rect search_rect() const;
  Rect up_rect() const;
  Rect down_rect() const;
  Rect connect_rect() const;  // in the middle, while not connected
  Hit hit(float u, float v) const;  // (u, v) across and down, 0..1
};

// A thumbnail w x h fitted into a box `box` square: its size there, aspect kept, never bigger than it is.
void fit_in(int w, int h, int box, int& fw, int& fh);

// --- what hangs on the walls ---
struct HungPicture {
  int64_t id = -1;
  std::string hash, mime;
  float aspect = 1;   // height / width
  float width = 0.9f; // metres
  bool in_map = false;
  Vec3 centre;        // in the map's metres when in_map, else the room's round the desk
  Vec3 out{0, 0, 1};  // the way it faces (turned as the map is, when in_map)
  bool sound = false; // a video's sound on
  bool video() const;  // video/*
  bool gif() const;    // its frames played in turn, when it has more than one
};
bool parse_gallery(const std::string& text, std::vector<HungPicture>& out, std::string& err);
std::string gallery_json(const std::vector<HungPicture>& pictures);
HungPicture hung_from(const HydrusFile& f);

// Where it is in the room, from where the map was put round the desk (see place_map), and back.
void picture_pose(const HungPicture& p, bool map, Vec3 spawn, float spawn_yaw, float floor_y, Vec3& centre, Vec3& out);
void set_picture_pose(HungPicture& p, Vec3 centre, Vec3 out, bool map, Vec3 spawn, float spawn_yaw, float floor_y);
// Its panel there.
Panel picture_panel(const HungPicture& p, Vec3 centre, Vec3 out);

}  // namespace fi
