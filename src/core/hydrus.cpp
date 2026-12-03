// The gallery's part with no platform (see hydrus.h).
#include "core/hydrus.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "core/json.h"
#include "core/shops.h"

namespace fi {
namespace {

std::string lower(std::string s) {
  for (char& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}
std::string trim(const std::string& s) {
  size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
  return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}
std::string json_list(const std::vector<std::string>& v) {
  std::string out = "[";
  for (size_t i = 0; i < v.size(); ++i) out += (i ? "," : "") + json::quote(v[i]);
  return out + "]";
}
std::string vec_json(Vec3 v) {
  return "[" + json::number(v.x) + ", " + json::number(v.y) + ", " + json::number(v.z) + "]";
}
bool vec_of(const json::Value* v, Vec3& out) {
  if (!v || v->kind != json::Value::Kind::Array || v->a.size() < 3) return false;
  for (auto& n : v->a)
    if (n.kind != json::Value::Kind::Number) return false;
  out = {float(v->a[0].n), float(v->a[1].n), float(v->a[2].n)};
  return true;
}
// A direction turned as the map is turned round the desk (map_to_room without moving it).
Vec3 turn_to_room(Vec3 d, float yaw) { return map_to_room(d, {}, yaw, 0); }
Vec3 turn_to_map(Vec3 d, float yaw) { return room_to_map(d, {}, yaw, 0); }

}  // namespace

// --- settings ---
bool parse_hydrus_settings(const std::string& text, HydrusSettings& out, std::string& err) {
  json::Value v;
  if (!json::parse(text, v) || v.kind != json::Value::Kind::Object) {
    err = "hydrus.json isn't a JSON object";
    return false;
  }
  out = HydrusSettings{};
  out.api = trim(v.str("api", out.api));
  while (!out.api.empty() && out.api.back() == '/') out.api.pop_back();
  if (out.api.empty()) out.api = HydrusSettings{}.api;
  out.key = trim(v.str("key"));
  out.limit = std::clamp(int(v.num("limit", out.limit)), 16, 20000);
  if (auto* feeds = v.get("feeds"); feeds && feeds->kind == json::Value::Kind::Array)
    for (auto& f : feeds->a) {
      if (f.kind != json::Value::Kind::Object) continue;
      HydrusFeed feed;
      feed.own = true;
      feed.name = f.str("name");
      if (auto* tags = f.get("tags"); tags && tags->kind == json::Value::Kind::Array)
        for (auto& t : tags->a)
          if (t.kind == json::Value::Kind::String && !trim(t.s).empty()) feed.tags.push_back(trim(t.s));
      if (feed.tags.empty()) continue;
      if (feed.name.empty()) feed.name = feed.tags.front();
      feed.sort = int(f.num("sort", feed.sort));
      if (auto* a = f.get("ascending"); a && a->kind == json::Value::Kind::Bool) feed.ascending = a->b;
      out.feeds.push_back(std::move(feed));
    }
  return true;
}

std::string hydrus_settings_json(const HydrusSettings& s) {
  std::string o = "{\n  \"api\": " + json::quote(s.api) + ",\n  \"key\": " + json::quote(s.key) + ",\n  \"limit\": " +
                  std::to_string(s.limit) + ",\n  \"feeds\": [";
  for (size_t i = 0; i < s.feeds.size(); ++i) {
    const HydrusFeed& f = s.feeds[i];
    o += std::string(i ? "," : "") + "\n    {\"name\": " + json::quote(f.name) + ", \"tags\": " + json_list(f.tags);
    if (f.sort != 2) o += ", \"sort\": " + std::to_string(f.sort);
    if (f.ascending) o += ", \"ascending\": true";
    o += "}";
  }
  return o + (s.feeds.empty() ? "]\n}\n" : "\n  ]\n}\n");
}

std::vector<HydrusFeed> standard_feeds() {
  auto search = [](const char* name, std::vector<std::string> tags, int sort = 2) {
    HydrusFeed f;
    f.name = name;
    f.tags = std::move(tags);
    f.sort = sort;
    return f;
  };
  return {search("Inbox", {"system:inbox"}), search("The last day", {"system:import time < 1 day"}),
          search("Archive", {"system:archive"}), search("Everything", {"system:everything"}),
          search("Shuffle", {"system:everything"}, 4)};
}

std::optional<HydrusFeed> typed_feed(const std::string& typed) {
  HydrusFeed f;
  size_t at = 0;
  while (at <= typed.size()) {
    size_t comma = typed.find(',', at);
    if (comma == std::string::npos) comma = typed.size();
    std::string t = trim(typed.substr(at, comma - at));
    if (!t.empty()) f.tags.push_back(lower(t));
    at = comma + 1;
  }
  if (f.tags.empty()) return std::nullopt;
  f.name = "Search: " + trim(typed);
  return f;
}

// --- the API's paths ---
std::string url_encode(const std::string& s) {
  static const char* hex = "0123456789ABCDEF";
  std::string o;
  for (unsigned char c : s) {
    if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') o += char(c);
    else o += '%', o += hex[c >> 4], o += hex[c & 15];
  }
  return o;
}

std::string hydrus_search_path(const HydrusFeed& f, int limit) {
  std::vector<std::string> tags = f.tags;
  bool has_limit = std::any_of(tags.begin(), tags.end(), [](auto& t) { return lower(t).rfind("system:limit", 0) == 0; });
  if (!has_limit && limit > 0) tags.push_back("system:limit = " + std::to_string(limit));
  return "/get_files/search_files?tags=" + url_encode(json_list(tags)) + "&file_sort_type=" + std::to_string(f.sort) +
         "&file_sort_asc=" + (f.ascending ? "true" : "false") + "&return_file_ids=true";
}
std::string hydrus_page_info_path(const std::string& page_key) {
  return "/manage_pages/get_page_info?page_key=" + url_encode(page_key) + "&simple=true";
}
std::string hydrus_metadata_path(const std::vector<int64_t>& ids) {
  std::string list = "[";
  for (size_t i = 0; i < ids.size(); ++i) list += (i ? "," : "") + std::to_string(ids[i]);
  return "/get_files/file_metadata?file_ids=" + url_encode(list + "]") +
         "&only_return_basic_information=true&include_services_object=false";
}
std::string hydrus_thumbnail_path(int64_t id) { return "/get_files/thumbnail?file_id=" + std::to_string(id); }
std::string hydrus_file_path(int64_t id) { return "/get_files/file?file_id=" + std::to_string(id); }
std::string hydrus_request_permissions_path(const std::string& name) {
  return "/request_new_permissions?name=" + url_encode(name) + "&basic_permissions=" +
         url_encode("[" + std::to_string(kHydrusSearchFiles) + "," + std::to_string(kHydrusManagePages) + "]");
}
std::string hydrus_file_url(const std::string& api, const std::string& key, int64_t id) {
  return api + hydrus_file_path(id) + "&Hydrus-Client-API-Access-Key=" + url_encode(key);
}
std::string hydrus_show_files_body(const std::vector<std::string>& hashes, const std::string& name) {
  return "{\"page_type\": 6, \"page_name\": " + json::quote(name) + ", \"hashes\": " + json_list(hashes) +
         ", \"focus_page\": true}";
}

bool parse_hydrus_address(const std::string& api, HydrusAddress& out) {
  out = HydrusAddress{};
  std::string s = trim(api);
  if (s.rfind("https://", 0) == 0) out.https = true, out.port = 443, s = s.substr(8);
  else if (s.rfind("http://", 0) == 0) s = s.substr(7);
  else return false;
  s = s.substr(0, s.find('/'));
  if (s.empty()) return false;
  if (auto colon = s.rfind(':'); colon != std::string::npos && s.find(']') == std::string::npos) {
    std::string port = s.substr(colon + 1);
    if (port.empty() || port.find_first_not_of("0123456789") != std::string::npos || port.size() > 5) return false;
    out.port = std::stoi(port);
    s = s.substr(0, colon);
  } else if (!out.https) {
    out.port = 80;
  }
  if (s.empty() || out.port <= 0 || out.port > 65535) return false;
  out.host = s;
  return true;
}

// --- the answers ---
namespace {
void walk_pages(const json::Value& p, const std::string& path, std::vector<HydrusPage>& out) {
  if (p.kind != json::Value::Kind::Object) return;
  int type = int(p.num("page_type", 0));
  std::string name = p.str("name");
  if (auto* kids = p.get("pages"); kids && kids->kind == json::Value::Kind::Array) {
    // The notebook at the top isn't a folder she named: its pages are at the top.
    std::string here = path.empty() && name == "top pages notebook" ? "" : (path.empty() ? name : path + " / " + name);
    for (auto& k : kids->a) walk_pages(k, here, out);
    return;
  }
  const json::Value* media = p.get("is_media_page");
  bool is_media = media ? (media->kind == json::Value::Kind::Bool && media->b) : type != 10;
  if (!is_media || p.str("page_key").empty()) return;
  out.push_back({name, p.str("page_key"), type, path});
}
}  // namespace

bool parse_hydrus_pages(const std::string& text, std::vector<HydrusPage>& out) {
  out.clear();
  json::Value v;
  if (!json::parse(text, v) || !v.get("pages")) return false;
  walk_pages(*v.get("pages"), "", out);
  return true;
}

bool parse_hydrus_file_ids(const std::string& text, std::vector<int64_t>& out) {
  out.clear();
  json::Value v;
  if (!json::parse(text, v)) return false;
  const json::Value* ids = v.get("file_ids");
  if (!ids)
    if (auto* info = v.get("page_info"))
      if (auto* media = info->get("media")) ids = media->get("hash_ids");
  if (!ids || ids->kind != json::Value::Kind::Array) return false;
  for (auto& n : ids->a)
    if (n.kind == json::Value::Kind::Number) out.push_back(int64_t(n.n));
  return true;
}

bool HydrusFile::video() const { return lower(mime).rfind("video/", 0) == 0; }

bool parse_hydrus_metadata(const std::string& text, std::vector<HydrusFile>& out) {
  out.clear();
  json::Value v;
  if (!json::parse(text, v)) return false;
  auto* list = v.get("metadata");
  if (!list || list->kind != json::Value::Kind::Array) return false;
  for (auto& m : list->a) {
    if (m.kind != json::Value::Kind::Object) continue;
    HydrusFile f;
    if (auto* id = m.get("file_id"); id && id->kind == json::Value::Kind::Number) f.id = int64_t(id->n);
    else continue;
    f.hash = m.str("hash");
    f.mime = m.str("mime");
    f.ext = m.str("ext");
    f.width = int(m.num("width", 0));
    f.height = int(m.num("height", 0));
    f.duration = m.num("duration", 0) / 1000.0;  // milliseconds
    f.frames = int(m.num("num_frames", 0));
    if (auto* a = m.get("has_audio"); a && a->kind == json::Value::Kind::Bool) f.audio = a->b;
    out.push_back(std::move(f));
  }
  return true;
}

bool parse_hydrus_access_key(const std::string& text, std::string& key) {
  json::Value v;
  if (!json::parse(text, v)) return false;
  key = v.str("access_key");
  return key.size() == 64 && key.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos;
}

bool parse_hydrus_verify(const std::string& text, bool& can_search, bool& can_pages, std::string& name) {
  json::Value v;
  if (!json::parse(text, v) || v.kind != json::Value::Kind::Object) return false;
  name = v.str("name");
  bool all = false;
  if (auto* e = v.get("permits_everything"); e && e->kind == json::Value::Kind::Bool) all = e->b;
  can_search = can_pages = all;
  if (auto* p = v.get("basic_permissions"); p && p->kind == json::Value::Kind::Array)
    for (auto& n : p->a) {
      if (int(n.n) == kHydrusSearchFiles) can_search = true;
      if (int(n.n) == kHydrusManagePages) can_pages = true;
    }
  return true;
}

std::string page_type_name(int type) {
  switch (type) {
    case 1: return "gallery downloader";
    case 2: return "simple downloader";
    case 3: return "import";
    case 5: return "petitions";
    case 6: return "search";
    case 7: return "URL downloader";
    case 8: return "duplicates";
    case 9: return "watcher";
    default: return "page";
  }
}

// --- the browser ---
int GalleryBrowser::columns() const { return std::max(1, (kW - kSide - 2 * kPad + kGap) / (kThumb + kGap)); }
int GalleryBrowser::rows() const { return std::max(1, (kH - kTop - kFoot - kPad + kGap) / (kThumb + kGap)); }
int GalleryBrowser::max_scroll() const {
  int c = columns(), all_rows = (count + c - 1) / c;
  return std::max(0, all_rows - rows());
}
int GalleryBrowser::feeds_shown() const { return std::max(1, (kH - kTop - kFoot - kPad) / kFeedH); }
void GalleryBrowser::wheel(int steps) { scroll = std::clamp(scroll - steps, 0, max_scroll()); }
void GalleryBrowser::wheel_feeds(int steps) {
  feed_scroll = std::clamp(feed_scroll - steps, 0, std::max(0, int(feeds.size()) - feeds_shown()));
}
void GalleryBrowser::pick_feed(int i) {
  if (i < 0 || i >= (int)feeds.size()) return;
  feed = i;
  scroll = 0;
  count = 0;
}

GalleryBrowser::Rect GalleryBrowser::feed_rect(int i) const {
  int slot = i - feed_scroll;
  if (slot < 0 || slot >= feeds_shown()) return {};
  return {kPad - 6, kTop + slot * kFeedH, kSide - 2 * kPad + 12, kFeedH - 4};
}
GalleryBrowser::Rect GalleryBrowser::tile_rect(int slot) const {
  int c = columns(), col = slot % c, row = slot / c;
  return {kSide + kPad + col * (kThumb + kGap), kTop + row * (kThumb + kGap), kThumb, kThumb};
}
GalleryBrowser::Rect GalleryBrowser::thumb_rect(int slot) const {
  Rect r = tile_rect(slot);
  return {r.x + 4, r.y + 4, r.w - 8, r.h - 8};
}
GalleryBrowser::Rect GalleryBrowser::close_rect() const { return {kW - kPad - 56, kPad, 56, 56}; }
GalleryBrowser::Rect GalleryBrowser::up_rect() const { return {kW - kPad - 56 - 2 * 64, kPad, 56, 56}; }
GalleryBrowser::Rect GalleryBrowser::down_rect() const { return {kW - kPad - 56 - 64, kPad, 56, 56}; }
GalleryBrowser::Rect GalleryBrowser::search_rect() const {
  int x = kSide + kPad;
  return {x, kPad, up_rect().x - 12 - x, 56};
}
GalleryBrowser::Rect GalleryBrowser::connect_rect() const {
  int x = kSide + (kW - kSide) / 2 - 170;
  return {x, kTop + 210, 340, 64};
}

GalleryBrowser::Hit GalleryBrowser::hit(float u, float v) const {
  float px = u * kW, py = v * kH;
  if (close_rect().has(px, py)) return {Hit::Close, -1};
  if (up_rect().has(px, py)) return {Hit::Up, -1};
  if (down_rect().has(px, py)) return {Hit::Down, -1};
  if (search_rect().has(px, py)) return {Hit::Search, -1};
  for (int i = feed_scroll; i < (int)feeds.size() && i < feed_scroll + feeds_shown(); ++i)
    if (feed_rect(i).has(px, py)) return {Hit::Feed, i};
  if (!connected) return connect_rect().has(px, py) ? Hit{Hit::Connect, -1} : Hit{};
  for (int s = 0; s < slots() && first() + s < count; ++s)
    if (tile_rect(s).has(px, py)) return {Hit::Tile, first() + s};
  return {};
}

void fit_in(int w, int h, int box, int& fw, int& fh) {
  fw = fh = 0;
  if (w <= 0 || h <= 0 || box <= 0) return;
  float k = std::min(1.0f, std::min(float(box) / w, float(box) / h));
  fw = std::max(1, int(std::lround(w * k)));
  fh = std::max(1, int(std::lround(h * k)));
}

// --- what hangs ---
bool HungPicture::video() const { return lower(mime).rfind("video/", 0) == 0; }
bool HungPicture::gif() const { return lower(mime) == "image/gif"; }

bool parse_gallery(const std::string& text, std::vector<HungPicture>& out, std::string& err) {
  out.clear();
  json::Value v;
  if (!json::parse(text, v) || v.kind != json::Value::Kind::Object) {
    err = "gallery.json isn't a JSON object";
    return false;
  }
  auto* list = v.get("pictures");
  if (!list) return true;
  if (list->kind != json::Value::Kind::Array) {
    err = "\"pictures\" isn't a list";
    return false;
  }
  for (auto& p : list->a) {
    if (p.kind != json::Value::Kind::Object) continue;
    HungPicture h;
    h.id = int64_t(p.num("id", -1));
    h.hash = p.str("hash");
    if (h.id < 0 && h.hash.empty()) continue;
    h.mime = p.str("mime");
    h.aspect = std::clamp(float(p.num("aspect", 1)), 0.05f, 20.0f);
    h.width = std::clamp(float(p.num("width", 0.9)), 0.05f, 12.0f);
    if (vec_of(p.get("map"), h.centre)) h.in_map = true;
    else if (!vec_of(p.get("desk"), h.centre)) h.centre = {0, 0, -1.5f};
    Vec3 o;
    if (vec_of(p.get("out"), o) && length(o) > 1e-4f) h.out = normalize(o);
    if (auto* s = p.get("sound"); s && s->kind == json::Value::Kind::Bool) h.sound = s->b;
    out.push_back(std::move(h));
  }
  return true;
}

std::string gallery_json(const std::vector<HungPicture>& pictures) {
  std::string o = "{\"pictures\": [";
  for (size_t i = 0; i < pictures.size(); ++i) {
    const HungPicture& p = pictures[i];
    o += std::string(i ? "," : "") + "\n  {\"id\": " + std::to_string(p.id) + ", \"hash\": " + json::quote(p.hash) +
         ", \"mime\": " + json::quote(p.mime) + ", \"aspect\": " + json::number(p.aspect) +
         ", \"width\": " + json::number(p.width) + ", \"" + (p.in_map ? "map" : "desk") + "\": " + vec_json(p.centre) +
         ", \"out\": " + vec_json(p.out) + (p.sound ? ", \"sound\": true" : "") + "}";
  }
  return o + (pictures.empty() ? "]}\n" : "\n]}\n");
}

HungPicture hung_from(const HydrusFile& f) {
  HungPicture h;
  h.id = f.id;
  h.hash = f.hash;
  h.mime = f.mime;
  h.aspect = std::clamp(f.aspect(), 0.05f, 20.0f);
  // About a metre across its longer side, a tall one less wide.
  h.width = h.aspect > 1 ? 1.0f / h.aspect : 1.0f;
  h.width = std::max(h.width, 0.3f);
  return h;
}

void picture_pose(const HungPicture& p, bool map, Vec3 spawn, float spawn_yaw, float floor_y, Vec3& centre, Vec3& out) {
  if (p.in_map && map) {
    centre = map_to_room(p.centre, spawn, spawn_yaw, floor_y);
    out = turn_to_room(p.out, spawn_yaw);
  } else if (p.in_map) {  // no map here: in front of the desk, so it isn't lost
    centre = {0, floor_y + 1.6f, -2.0f};
    out = {0, 0, 1};
  } else {
    centre = p.centre;
    out = p.out;
  }
  if (length(out) < 1e-4f) out = {0, 0, 1};
  out = normalize(out);
}

void set_picture_pose(HungPicture& p, Vec3 centre, Vec3 out, bool map, Vec3 spawn, float spawn_yaw, float floor_y) {
  if (length(out) < 1e-4f) out = {0, 0, 1};
  out = normalize(out);
  p.in_map = map;
  if (map) {
    p.centre = room_to_map(centre, spawn, spawn_yaw, floor_y);
    p.out = turn_to_map(out, spawn_yaw);
  } else {
    p.centre = centre;
    p.out = out;
  }
}

Panel picture_panel(const HungPicture& p, Vec3 centre, Vec3 out) {
  Panel panel;
  panel.exe = "hydrus";
  panel.title = p.hash;
  panel.distance = 1.0f;
  panel.height = 0;
  panel.width = p.width;
  panel.aspect = p.aspect;
  panel.set_pose(centre, out);
  return panel;
}

}  // namespace fi
