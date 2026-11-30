#include "core/shops.h"
#include "core/json.h"
#include <cmath>
#include <cstdio>
#include <set>

namespace fi {

namespace {

std::string lower(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}

bool flag(const json::Value& o, const char* key, bool fallback) {
  auto v = o.get(key);
  return v && v->kind == json::Value::Kind::Bool ? v->b : fallback;
}

// Two or three numbers from an array, or nothing.
bool numbers(const json::Value* v, size_t need, float* out) {
  if (!v || v->kind != json::Value::Kind::Array || v->a.size() < need) return false;
  for (size_t i = 0; i < need; ++i) {
    if (v->a[i].kind != json::Value::Kind::Number) return false;
    out[i] = float(v->a[i].n);
  }
  return true;
}

std::string colour_text(uint32_t c) {
  char b[8];
  std::snprintf(b, sizeof b, "#%06X", unsigned(c & 0xFFFFFF));
  return b;
}

// A command-line argument in quotes, as Windows' parser reads it back (backslashes before a quote doubled).
std::string quoted(const std::string& s) {
  std::string out = "\"";
  size_t slashes = 0;
  for (char c : s) {
    if (c == '\\') {
      ++slashes;
      continue;
    }
    if (c == '"') out.append(slashes * 2 + 1, '\\');
    else out.append(slashes, '\\');
    slashes = 0;
    out += c;
  }
  out.append(slashes * 2, '\\');
  return out + "\"";
}

}  // namespace

uint32_t parse_colour(const std::string& s, uint32_t fallback) {
  std::string h = s;
  if (!h.empty() && h[0] == '#') h = h.substr(1);
  if (h.size() != 6) return fallback;
  uint32_t v = 0;
  for (char c : h) {
    int d = std::isdigit((unsigned char)c) ? c - '0' : (c >= 'a' && c <= 'f') ? c - 'a' + 10 : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1;
    if (d < 0) return fallback;
    v = v * 16 + uint32_t(d);
  }
  return v;
}

bool parse_shops(const std::string& text, std::vector<Shop>& out, std::string& err,
                 std::vector<std::string>* warnings) {
  json::Value root;
  if (!json::parse(text, root)) {
    err = "shops.json isn't JSON (a missing comma or quote?)";
    return false;
  }
  const json::Value* list = root.kind == json::Value::Kind::Array ? &root : root.get("shops");
  if (!list || list->kind != json::Value::Kind::Array) {
    err = "shops.json has no \"shops\": [...] list";
    return false;
  }
  auto warn = [&](const std::string& w) {
    if (warnings) warnings->push_back(w);
  };
  std::vector<Shop> shops;
  for (size_t i = 0; i < list->a.size(); ++i) {
    const json::Value& s = list->a[i];
    if (s.kind != json::Value::Kind::Object) {
      warn("shop " + std::to_string(i + 1) + " isn't an object: left out");
      continue;
    }
    Shop shop;
    shop.name = s.str("name");
    if (shop.name.empty()) {
      warn("shop " + std::to_string(i + 1) + " has no name: left out");
      continue;
    }
    shop.sign = s.str("sign");
    shop.accent = parse_colour(s.str("accent"), shop.accent);
    shop.scripts = s.str("scripts");
    if (auto w = s.get("where")) {
      float v[4];
      if (numbers(w->get("map"), 3, v)) {
        shop.where.kind = ShopPlace::Kind::Map;
        shop.where.x = v[0], shop.where.y = v[1], shop.where.z = v[2];
        auto m = w->get("map");
        shop.where.facing = m->a.size() > 3 && m->a[3].kind == json::Value::Kind::Number ? float(m->a[3].n) : 0;
      } else if (numbers(w->get("desk"), 2, v)) {
        shop.where.kind = ShopPlace::Kind::Desk;
        shop.where.yaw = v[0];
        shop.where.distance = std::clamp(v[1], 1.0f, 500.0f);
      } else {
        warn(shop.name + ": \"where\" needs {\"desk\": [yaw, metres]} or {\"map\": [x, y, z, facing]}; put round the desk");
        shop.where.yaw = float(i) * 45;
      }
    } else {
      shop.where.yaw = float(i) * 45;  // spread round the desk
    }
    if (auto items = s.get("items"); items && items->kind == json::Value::Kind::Array) {
      for (auto& it : items->a) {
        ShopItem item;
        item.name = it.str("name");
        item.run = it.str("run");
        if (item.run.empty()) {
          warn(shop.name + ": a line with nothing to run (\"run\") left out");
          continue;
        }
        if (item.name.empty()) {  // its file's name
          auto cut = item.run.find_last_of("\\/");
          item.name = cut == std::string::npos ? item.run : item.run.substr(cut + 1);
        }
        item.args = it.str("args");
        item.dir = it.str("dir");
        item.note = it.str("note");
        item.admin = flag(it, "admin", false);
        item.keep_open = flag(it, "keep_open", true);
        item.pin = flag(it, "pin", true);
        shop.items.push_back(item);
      }
    }
    shops.push_back(std::move(shop));
  }
  out = std::move(shops);
  return true;
}

std::string shops_to_json(const std::vector<Shop>& shops, bool with_folder_items) {
  using json::number;
  using json::quote;
  std::string o = "{\"shops\": [\n";
  for (size_t i = 0; i < shops.size(); ++i) {
    const Shop& s = shops[i];
    o += "  {\"name\": " + quote(s.name) + ", \"sign\": " + quote(s.sign) + ", \"accent\": " + quote(colour_text(s.accent)) + ",\n";
    if (s.where.kind == ShopPlace::Kind::Map)
      o += "   \"where\": {\"map\": [" + number(s.where.x) + ", " + number(s.where.y) + ", " + number(s.where.z) + ", " +
           number(s.where.facing) + "]},\n";
    else
      o += "   \"where\": {\"desk\": [" + number(s.where.yaw) + ", " + number(s.where.distance) + "]},\n";
    if (!s.scripts.empty()) o += "   \"scripts\": " + quote(s.scripts) + ",\n";
    o += "   \"items\": [";
    bool first = true;
    for (auto& it : s.items) {
      if (it.from_folder && !with_folder_items) continue;
      o += first ? "\n" : ",\n";
      first = false;
      o += "     {\"name\": " + quote(it.name) + ", \"run\": " + quote(it.run);
      if (!it.args.empty()) o += ", \"args\": " + quote(it.args);
      if (!it.dir.empty()) o += ", \"dir\": " + quote(it.dir);
      if (!it.note.empty()) o += ", \"note\": " + quote(it.note);
      if (it.admin) o += ", \"admin\": true";
      if (!it.keep_open) o += ", \"keep_open\": false";
      if (!it.pin) o += ", \"pin\": false";
      if (it.from_folder) o += ", \"from_folder\": true";
      o += "}";
    }
    o += first ? "]}" : "\n   ]}";
    o += i + 1 < shops.size() ? ",\n" : "\n";
  }
  return o + "]}\n";
}

std::vector<Shop> starter_shops() {
  auto item = [](std::string name, std::string run, std::string note, std::string args = "") {
    ShopItem i;
    i.name = std::move(name), i.run = std::move(run), i.note = std::move(note), i.args = std::move(args);
    return i;
  };
  std::vector<Shop> s(5);
  s[0].name = "The Workshop";
  s[0].sign = "dev tools";
  s[0].accent = 0x6FD3FF;
  s[0].where.yaw = -50, s[0].where.distance = 5;
  s[0].items = {item("Visual Studio", "E:\\VS\\Common7\\IDE\\devenv.exe", "the one FullImmersion builds with"),
                item("Terminal", "wt.exe", "Windows Terminal"),
                item("PowerShell", "powershell.exe", "a plain console", "-NoLogo"),
                item("Blender", "C:\\Program Files\\Blender Foundation\\Blender 3.5\\blender.exe", "3.5"),
                item("FullImmersion's code", "E:\\FullImmersion", "the repo, in Explorer")};
  s[1].name = "Script Kiosk";
  s[1].sign = "your scripts";
  s[1].accent = 0xC08CFF;
  s[1].where.yaw = -15, s[1].where.distance = 6;
  s[1].scripts = "%APPDATA%\\FullImmersion\\scripts";
  s[1].items = {item("Open the scripts folder", "%APPDATA%\\FullImmersion\\scripts",
                     "drop a .ps1, .bat, .py or .js in it and it shows up here")};
  s[2].name = "Arcade";
  s[2].sign = "games and music";
  s[2].accent = 0xFF7FB8;
  s[2].where.yaw = 20, s[2].where.distance = 6;
  s[2].items = {item("Steam", "steam://open/games", "your library"),
                item("SteamVR", "steam://rungameid/250820", "for the Beyond"),
                item("Spotify", "spotify:", "if it's installed"),
                item("YouTube", "https://www.youtube.com", "in your browser")};
  s[3].name = "Records Office";
  s[3].sign = "files and folders";
  s[3].accent = 0xFFD36F;
  s[3].where.yaw = 55, s[3].where.distance = 5;
  s[3].items = {item("File Explorer", "explorer.exe", ""),
                item("Downloads", "shell:Downloads", ""),
                item("Documents", "shell:Personal", ""),
                item("DSKTP", "%USERPROFILE%\\Desktop\\DSKTP", "the desktop folder"),
                item("FullImmersion's settings", "%APPDATA%\\FullImmersion", "layout, logs and this shop list")};
  s[4].name = "Comms";
  s[4].sign = "messages";
  s[4].accent = 0x7FE0A0;
  s[4].where.yaw = 90, s[4].where.distance = 5;
  s[4].items = {item("Discord", "discord://", "if it's installed"),
                item("Claude", "https://claude.ai", "in your browser"),
                item("Gmail", "https://mail.google.com", "in your browser")};
  return s;
}

std::string extension_of(const std::string& path) {
  auto slash = path.find_last_of("\\/");
  auto dot = path.find_last_of('.');
  if (dot == std::string::npos || (slash != std::string::npos && dot < slash) || dot + 1 == path.size()) return "";
  return lower(path.substr(dot));
}

bool is_script(const std::string& path) {
  if (path.find("://") != std::string::npos) return false;
  static const std::set<std::string> kinds{".ps1", ".bat", ".cmd", ".py", ".js"};
  return kinds.count(extension_of(path)) > 0;
}

std::vector<ShopItem> items_from_folder(const std::string& folder, const std::vector<std::string>& files, size_t max) {
  std::vector<std::string> names;
  for (auto& f : files)
    if (is_script(f)) names.push_back(f);
  std::sort(names.begin(), names.end(), [](const std::string& a, const std::string& b) { return lower(a) < lower(b); });
  if (names.size() > max) names.resize(max);
  std::vector<ShopItem> out;
  std::string base = folder;
  if (!base.empty() && base.back() != '\\' && base.back() != '/') base += '\\';
  for (auto& n : names) {
    ShopItem i;
    auto dot = n.find_last_of('.');
    i.name = n.substr(0, dot);
    for (auto& c : i.name)
      if (c == '_' || c == '-') c = ' ';
    i.run = base + n;
    i.note = n;
    i.from_folder = true;
    out.push_back(i);
  }
  return out;
}

Launch launch_for(const ShopItem& item, const std::string& run) {
  Launch l;
  l.verb = item.admin ? "runas" : "open";
  l.dir = item.dir;
  std::string ext = is_script(run) ? extension_of(run) : "";
  std::string tail = item.args.empty() ? "" : " " + item.args;
  if (ext == ".ps1") {
    l.file = "powershell.exe";
    l.params = std::string("-NoLogo ") + (item.keep_open ? "-NoExit " : "") + "-ExecutionPolicy Bypass -File " +
               quoted(run) + tail;
  } else if (ext == ".bat" || ext == ".cmd" || ext == ".py" || ext == ".js") {
    // Through cmd, so it has a console of its own and, with /k, keeps it when the script ends.
    std::string runner = ext == ".py" ? "py " : ext == ".js" ? "node " : "";
    l.file = "cmd.exe";
    // cmd /k "<whole line>": the outer quotes are taken off and the rest run as typed.
    l.params = std::string(item.keep_open ? "/k " : "/c ") + "\"" + runner + quoted(run) + tail + "\"";
  } else {
    l.file = run;
    l.params = item.args;
  }
  if (l.dir.empty() && !ext.empty()) {  // a script starts in its own folder
    auto cut = run.find_last_of("\\/");
    if (cut != std::string::npos) l.dir = run.substr(0, cut);
  }
  return l;
}

int BoardLayout::row_at(float v, size_t rows) {
  size_t shown = std::min<size_t>(rows, kMaxRows);
  float y = v * float(height(rows));
  if (y < kHeader) return -1;
  int r = int((y - kHeader) / kRow);
  return r < int(shown) ? r : -1;
}

Vec3 map_to_room(Vec3 p, Vec3 spawn, float yaw, float floor_y) {
  float c = std::cos(yaw), s = std::sin(yaw);
  float x = p.x - spawn.x, z = p.z - spawn.z;
  return {x * c + z * s, p.y - spawn.y + floor_y, -x * s + z * c};
}

Vec3 room_to_map(Vec3 p, Vec3 spawn, float yaw, float floor_y) {
  float c = std::cos(yaw), s = std::sin(yaw);
  return {p.x * c - p.z * s + spawn.x, p.y + spawn.y - floor_y, p.x * s + p.z * c + spawn.z};
}

namespace {
constexpr float kDeg = kPi / 180;
Vec3 ahead_of(float yaw) { return {std::sin(yaw), 0, -std::cos(yaw)}; }
}  // namespace

BoardPose board_pose(const ShopPlace& w, bool map, Vec3 spawn, float spawn_yaw, float floor_y) {
  BoardPose b;
  if (w.kind == ShopPlace::Kind::Map && map) {
    Vec3 at = map_to_room({w.x, w.y, w.z}, spawn, spawn_yaw, floor_y);
    b.centre = at + Vec3{0, kBoardRaise, 0};
    b.out = ahead_of(w.facing * kDeg - spawn_yaw);
    return b;
  }
  float yaw = w.kind == ShopPlace::Kind::Desk ? w.yaw * kDeg : 0;
  float dist = w.kind == ShopPlace::Kind::Desk ? w.distance : 6;
  if (w.kind == ShopPlace::Kind::Map) {  // no map here: keep it round the desk, roughly where it sits in the city
    Vec3 at{w.x - spawn.x, 0, w.z - spawn.z};
    float flat = std::sqrt(at.x * at.x + at.z * at.z);
    if (flat > 0.5f) {
      Vec3 r = map_to_room({w.x, spawn.y, w.z}, spawn, spawn_yaw, 0);
      yaw = std::atan2(r.x, -r.z);
      dist = std::clamp(flat, 3.0f, 8.0f);
    }
  }
  b.centre = ahead_of(yaw) * dist + Vec3{0, floor_y + kBoardRaise, 0};
  b.out = ahead_of(yaw) * -1.0f;  // facing the desk
  return b;
}

ShopPlace place_at(Vec3 centre, Vec3 out, bool map, Vec3 spawn, float spawn_yaw, float floor_y) {
  ShopPlace w;
  float facing = std::atan2(out.x, -out.z);
  if (map) {
    Vec3 m = room_to_map(centre - Vec3{0, kBoardRaise, 0}, spawn, spawn_yaw, floor_y);
    w.kind = ShopPlace::Kind::Map;
    w.x = m.x, w.y = m.y, w.z = m.z;
    float f = std::fmod((facing + spawn_yaw) / kDeg, 360.0f);
    w.facing = f < 0 ? f + 360 : f;
  } else {
    w.kind = ShopPlace::Kind::Desk;
    w.yaw = std::atan2(centre.x, -centre.z) / kDeg;
    w.distance = std::max(1.0f, std::sqrt(centre.x * centre.x + centre.z * centre.z));
  }
  return w;
}

ShopPlace place_here(Vec3 feet, float yaw, bool map, Vec3 spawn, float spawn_yaw, float floor_y) {
  ShopPlace w;
  Vec3 at = feet + ahead_of(yaw) * 2.5f;
  at.y = feet.y;
  if (map) {
    Vec3 m = room_to_map(at, spawn, spawn_yaw, floor_y);
    w.kind = ShopPlace::Kind::Map;
    w.x = m.x, w.y = m.y, w.z = m.z;
    // The board looks back at you: the way you face, turned round, in the map's turning.
    float f = (yaw + kPi + spawn_yaw) / kDeg;
    f = std::fmod(f, 360.0f);
    if (f < 0) f += 360;
    w.facing = f;
  } else {
    w.kind = ShopPlace::Kind::Desk;
    w.yaw = std::atan2(at.x, -at.z) / kDeg;
    w.distance = std::max(1.0f, std::sqrt(at.x * at.x + at.z * at.z));
  }
  return w;
}

}  // namespace fi
