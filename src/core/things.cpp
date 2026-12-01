#include "core/things.h"
#include "core/json.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

namespace fi {

namespace {

constexpr float kDeg = kPi / 180;
Vec3 ahead_of(float yaw) { return {std::sin(yaw), 0, -std::cos(yaw)}; }
float yaw_of(Vec3 dir) { return std::atan2(dir.x, -dir.z); }
float wrap_degrees(float d) {
  d = std::fmod(d, 360.0f);
  return d < 0 ? d + 360 : d;
}

bool flag(const json::Value& o, const char* key, bool fallback) {
  auto v = o.get(key);
  return v && v->kind == json::Value::Kind::Bool ? v->b : fallback;
}

bool four(const json::Value* v, float* out) {
  if (!v || v->kind != json::Value::Kind::Array || v->a.size() < 3) return false;
  for (size_t i = 0; i < 4; ++i) {
    if (i >= v->a.size()) {
      out[i] = 0;
      continue;
    }
    if (v->a[i].kind != json::Value::Kind::Number) return false;
    out[i] = float(v->a[i].n);
  }
  return true;
}

}  // namespace

uint32_t colour_for(const std::string& name) {
  // A hue from the name, kept rich but not neon: an HSV with fixed saturation and value.
  uint32_t h = 2166136261u;
  for (unsigned char c : name) h = (h ^ c) * 16777619u;
  float hue = float(h % 360), s = 0.55f, v = 0.78f;
  float c = v * s, x = c * (1 - std::fabs(std::fmod(hue / 60, 2.0f) - 1)), m = v - c;
  float r = 0, g = 0, b = 0;
  int sector = int(hue / 60) % 6;
  if (sector == 0) r = c, g = x;
  else if (sector == 1) r = x, g = c;
  else if (sector == 2) g = c, b = x;
  else if (sector == 3) g = x, b = c;
  else if (sector == 4) r = x, b = c;
  else r = c, b = x;
  auto to8 = [&](float f) { return uint32_t(std::clamp((f + m) * 255.0f + 0.5f, 0.0f, 255.0f)); };
  return (to8(r) << 16) | (to8(g) << 8) | to8(b);
}

bool parse_things(const std::string& text, std::vector<Thing>& out, std::string& err,
                  std::vector<std::string>* warnings) {
  json::Value root;
  if (!json::parse(text, root)) {
    err = "things.json isn't JSON (a missing comma or quote?)";
    return false;
  }
  const json::Value* list = root.kind == json::Value::Kind::Array ? &root : root.get("things");
  if (!list || list->kind != json::Value::Kind::Array) {
    err = "things.json has no \"things\": [...] list";
    return false;
  }
  std::vector<Thing> got;
  for (size_t i = 0; i < list->a.size(); ++i) {
    const json::Value& o = list->a[i];
    auto warn = [&](const std::string& w) {
      if (warnings) warnings->push_back("thing " + std::to_string(i + 1) + ": " + w);
    };
    if (o.kind != json::Value::Kind::Object) {
      warn("isn't an object: left out");
      continue;
    }
    Thing t;
    t.item.run = o.str("run");
    if (t.item.run.empty()) {
      warn("has nothing to run (\"run\"): left out");
      continue;
    }
    t.item.name = o.str("name");
    if (t.item.name.empty()) t.item.name = thing_for_file(t.item.run).item.name;
    t.item.args = o.str("args");
    t.item.dir = o.str("dir");
    t.item.note = o.str("note");
    t.item.admin = flag(o, "admin", false);
    t.item.keep_open = flag(o, "keep_open", true);
    t.item.pin = flag(o, "pin", true);
    t.colour = parse_colour(o.str("colour"), 0);
    t.size = std::clamp(float(o.num("size", 1)), 0.25f, 6.0f);
    float v[4];
    if (auto at = o.get("at"); at && four(at->get("map"), v)) {
      t.in_map = true;
      t.at = {v[0], v[1], v[2]};
      t.facing = v[3];
    } else if (at && four(at->get("desk"), v)) {
      t.at = {v[0], v[1], v[2]};
      t.facing = v[3];
    } else {
      if (at) warn("\"at\" needs {\"map\": [x, y, z, facing]} or {\"desk\": [x, y, z, facing]}; put at the desk");
      t.at = {-0.45f + 0.9f * float(i % 3), 0, -2.0f - 0.8f * float(i / 3)};  // rows in front of the desk, on the floor
      t.settle = true;
      t.facing = 180;  // looking back at you
    }
    got.push_back(std::move(t));
  }
  out = std::move(got);
  return true;
}

std::string things_to_json(const std::vector<Thing>& things) {
  using json::number;
  using json::quote;
  std::string o = "{\"things\": [";
  for (size_t i = 0; i < things.size(); ++i) {
    const Thing& t = things[i];
    char colour[8];
    std::snprintf(colour, sizeof colour, "#%06X", unsigned(t.colour & 0xFFFFFF));
    o += i ? ",\n" : "\n";
    o += "  {\"name\": " + quote(t.item.name) + ", \"run\": " + quote(t.item.run);
    if (!t.item.args.empty()) o += ", \"args\": " + quote(t.item.args);
    if (!t.item.dir.empty()) o += ", \"dir\": " + quote(t.item.dir);
    if (!t.item.note.empty()) o += ", \"note\": " + quote(t.item.note);
    if (t.item.admin) o += ", \"admin\": true";
    if (!t.item.keep_open) o += ", \"keep_open\": false";
    if (!t.item.pin) o += ", \"pin\": false";
    if (t.colour) o += ", \"colour\": " + quote(colour);
    if (t.size != 1) o += ", \"size\": " + number(t.size);
    if (!t.settle)  // not put anywhere yet: left out, so it starts in the row in front of the desk
      o += ",\n   \"at\": {\"" + std::string(t.in_map ? "map" : "desk") + "\": [" + number(t.at.x) + ", " +
           number(t.at.y) + ", " + number(t.at.z) + ", " + number(t.facing) + "]}";
    o += "}";
  }
  return o + (things.empty() ? "]}\n" : "\n]}\n");
}

Thing thing_for_file(const std::string& path) {
  Thing t;
  t.item.run = path;
  auto cut = path.find_last_of("\\/");
  std::string file = cut == std::string::npos ? path : path.substr(cut + 1);
  if (file.empty()) file = path;
  std::string ext = extension_of(file);
  std::string name = ext.empty() ? file : file.substr(0, file.size() - ext.size());
  // "prismlauncher" stays as it is; "run_rz-engine" reads "run rz engine".
  for (auto& c : name)
    if (c == '_') c = ' ';
  if (!name.empty()) name[0] = char(std::toupper((unsigned char)name[0]));
  t.item.name = name.empty() ? path : name;
  return t;
}

ThingPose thing_pose(const Thing& t, bool map, Vec3 spawn, float spawn_yaw, float floor_y) {
  ThingPose p;
  if (t.in_map && map) {
    p.bottom = map_to_room(t.at, spawn, spawn_yaw, floor_y);
    p.out = ahead_of(t.facing * kDeg - spawn_yaw);
  } else if (t.in_map) {  // no map here: in front of the desk, in a row, so it isn't lost
    p.bottom = {0, floor_y, -1.2f};
    p.out = {0, 0, 1};
  } else {
    p.bottom = t.at;
    if (t.settle) p.bottom.y = floor_y;
    p.out = ahead_of(t.facing * kDeg);
  }
  return p;
}

void set_thing_pose(Thing& t, Vec3 bottom, Vec3 out, bool map, Vec3 spawn, float spawn_yaw, float floor_y) {
  t.settle = false;
  out.y = 0;
  if (length(out) < 1e-4f) out = {0, 0, 1};
  float yaw = yaw_of(normalize(out));
  if (map) {
    t.in_map = true;
    t.at = room_to_map(bottom, spawn, spawn_yaw, floor_y);
    t.facing = wrap_degrees((yaw + spawn_yaw) / kDeg);
  } else {
    t.in_map = false;
    t.at = bottom;
    t.facing = wrap_degrees(yaw / kDeg);
  }
}

std::array<FaceRect, 5> faces_of(const Thing& t, const ThingPose& pose) {
  Vec3 f = pose.out;
  f.y = 0;
  f = length(f) > 1e-4f ? normalize(f) : Vec3{0, 0, 1};
  Vec3 left{-f.z, 0, f.x};  // your left as you face its front
  float w = t.width(), h = t.height(), d = t.depth();
  Vec3 mid = pose.bottom + Vec3{0, h / 2, 0};
  std::array<FaceRect, 5> out{};
  out[0] = {Face::Front, mid + f * (d / 2), f, {}, w, h};
  out[1] = {Face::Back, mid - f * (d / 2), f * -1.0f, {}, w, h};
  out[2] = {Face::Left, mid + left * (w / 2), left, {}, d, h};  // the spine
  out[3] = {Face::Right, mid - left * (w / 2), left * -1.0f, {}, d, h};
  out[4] = {Face::Top, pose.bottom + Vec3{0, h, 0}, {0, 1, 0}, f * -1.0f, w, d};
  return out;
}

}  // namespace fi
