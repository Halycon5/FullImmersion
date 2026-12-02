#include "core/room.h"
#include "core/json.h"
#include <algorithm>

namespace fi {

Vec3 Panel::forward() const { return {std::sin(yaw), 0, -std::cos(yaw)}; }
Vec3 Panel::right() const { return {std::cos(yaw), 0, std::sin(yaw)}; }
Vec3 Panel::up() const { return Vec3{0, std::cos(pitch), 0} + forward() * std::sin(pitch); }
Vec3 Panel::out() const { return forward() * -std::cos(pitch) + Vec3{0, std::sin(pitch), 0}; }
Vec3 Panel::centre() const { return anchor + forward() * distance + Vec3{0, height, 0}; }

void Panel::anchor_at(Vec3 a) {
  Vec3 c = centre(), d = c - a;
  float flat = std::sqrt(d.x * d.x + d.z * d.z);
  if (flat < 0.2f) return;  // standing in it: keep the old spot
  anchor = a;
  yaw = std::atan2(d.x, -d.z);
  distance = flat;
  height = d.y;
}

void Panel::set_pose(Vec3 c, Vec3 o, Vec3 toward) {
  o = normalize(o);
  Vec3 f{-o.x, 0, -o.z};
  if (length(f) > 0.02f) {
    f = normalize(f);
  } else {  // straight up or down: its top away from you
    f = Vec3{toward.x, 0, toward.z};
    if (length(f) < 1e-4f) f = forward();
    f = normalize(f);
    if (o.y < 0) f = f * -1.0f;  // face down, overhead: its top towards you, so it reads the right way up
  }
  yaw = std::atan2(f.x, -f.z);
  pitch = std::asin(std::clamp(o.y, -1.0f, 1.0f));
  anchor = c - forward() * distance - Vec3{0, height, 0};
}

Vec3 Camera::look() const {
  float cp = std::cos(pitch);
  return {std::sin(yaw) * cp, std::sin(pitch), -std::cos(yaw) * cp};
}

void Camera::basis(Vec3& f, Vec3& r, Vec3& u) const {
  f = normalize(look());
  r = normalize(cross(f, {0, 1, 0}));
  u = cross(r, f);
}

Ray Camera::ray(float px, float py, float w, float h) const {
  Vec3 f, r, u;
  basis(f, r, u);
  float ty = std::tan(fov_y / 2), tx = ty * w / h;
  float x = (px + 0.5f) / w * 2 - 1, y = 1 - (py + 0.5f) / h * 2;
  return {pos, normalize(f + r * (x * tx) + u * (y * ty))};
}

bool Camera::project(Vec3 p, float w, float h, float& px, float& py) const {
  Vec3 f, r, u;
  basis(f, r, u);
  p = p - pos;
  float z = dot(p, f);
  if (z <= 1e-4f) return false;
  float ty = std::tan(fov_y / 2), tx = ty * w / h;
  float x = dot(p, r) / (z * tx), y = dot(p, u) / (z * ty);
  px = (x + 1) / 2 * w - 0.5f;
  py = (1 - y) / 2 * h - 0.5f;
  return true;
}

Vec3 point_on(const Panel& p, float u, float v) {
  return p.centre() + p.right() * ((u - 0.5f) * p.width) + p.up() * ((0.5f - v) * p.panel_height());
}

Vec3 handle_point(const Panel& p) {
  return p.centre() + p.up() * (-p.panel_height() / 2 - Panel::kHandleGap - Panel::kHandleHeight / 2);
}

std::optional<Hit> Room::pick(const Ray& ray) const {
  std::optional<Hit> best;
  for (int i = 0; i < (int)panels.size(); ++i) {
    const Panel& p = panels[i];
    Vec3 n = p.out();
    float denom = dot(ray.dir, n);
    if (denom >= -1e-6f) continue;  // edge on, or from behind
    float t = dot(p.centre() - ray.origin, n) / denom;
    if (t <= 0) continue;
    Vec3 local = ray.origin + ray.dir * t - p.centre();
    float x = dot(local, p.right()), y = dot(local, p.up());
    float u = x / p.width + 0.5f;
    float v = 0.5f - y / p.panel_height();
    Hit h{i, false, u, v, t};
    if (u < 0 || u > 1 || v < 0 || v > 1) {
      float top = -p.panel_height() / 2 - Panel::kHandleGap;
      bool on_handle = std::fabs(x) <= p.handle_width() / 2 && y <= top && y >= top - Panel::kHandleHeight;
      if (!on_handle) continue;
      h = Hit{i, true, 0, 0, t};
    }
    if (!best || t < best->t) best = h;
  }
  return best;
}

void Room::place_on_ray(const Ray& ray, Vec3 anchor, float distance, float& yaw, float& height) {
  place_on_ray({ray.origin - anchor, ray.dir}, distance, yaw, height);
}

void Room::place_on_ray(const Ray& ray, float distance, float& yaw, float& height) {
  // Solve |(o + t d).xz| = distance for the t > 0 that leaves the circle.
  float ox = ray.origin.x, oz = ray.origin.z, dx = ray.dir.x, dz = ray.dir.z;
  float a = dx * dx + dz * dz, b = 2 * (ox * dx + oz * dz), c = ox * ox + oz * oz - distance * distance;
  float t;
  if (a < 0.25f * 0.25f) {
    // Looking near straight up or down: stop where the ray is 60-odd degrees off flat.
    t = distance / 0.25f;
  } else {
    float disc = std::max(0.0f, b * b - 4 * a * c);
    t = (-b + std::sqrt(disc)) / (2 * a);
    if (t <= 0) t = distance / std::sqrt(a);
  }
  Vec3 p = ray.origin + ray.dir * t;
  yaw = std::atan2(p.x, -p.z);
  height = p.y;
}

void Room::place_new(Panel& p) const {
  // Round where you stand, where you look: it faces you wherever you are.
  p.anchor = camera.pos;
  place_on_ray({{0, 0, 0}, normalize(camera.look())}, p.distance, p.yaw, p.height);
  // Step to the side until it isn't on top of another panel's middle.
  for (int tries = 0; tries < 12; ++tries) {
    bool clash = false;
    for (auto& q : panels)
      if (length(q.centre() - p.centre()) < 0.12f) clash = true;
    if (!clash) return;
    p.yaw += (p.width * 0.35f) / p.distance;
  }
}

std::string Room::to_json() const {
  using json::number;
  using json::quote;
  std::string o = "{\n  \"version\": 1,\n  \"scene\": " + quote(scene) + ",\n  \"camera\": {\"x\": " +
                  number(camera.pos.x) + ", \"z\": " + number(camera.pos.z) + ", \"yaw\": " + number(camera.yaw) +
                  ", \"pitch\": " + number(camera.pitch) + ", \"fov_y\": " + number(camera.fov_y) +
                  "},\n  \"panels\": [";
  for (size_t i = 0; i < panels.size(); ++i) {
    const Panel& p = panels[i];
    o += i ? ",\n    " : "\n    ";
    o += "{\"exe\": " + quote(p.exe) + ", \"title\": " + quote(p.title) +
         (p.url.empty() ? std::string() : ", \"url\": " + quote(p.url)) + ", \"yaw\": " + number(p.yaw) +
         ", \"height\": " + number(p.height) + ", \"distance\": " + number(p.distance) +
         ", \"width\": " + number(p.width) + ", \"aspect\": " + number(p.aspect) + ", \"pitch\": " + number(p.pitch) +
         ", \"at\": [" + number(p.anchor.x) + ", " + number(p.anchor.y) + ", " + number(p.anchor.z) + "]}";
  }
  o += panels.empty() ? "]\n}\n" : "\n  ]\n}\n";
  return o;
}

bool Room::from_json(const std::string& text) {
  json::Value v;
  if (!json::parse(text, v) || v.kind != json::Value::Kind::Object || v.num("version", 0) != 1) return false;
  Room r;
  if (auto c = v.get("camera")) {
    r.camera.yaw = (float)c->num("yaw", 0);
    r.camera.pos.x = std::clamp((float)c->num("x", 0), -50.0f, 50.0f);
    r.camera.pos.z = std::clamp((float)c->num("z", 0), -50.0f, 50.0f);
    r.camera.pitch = (float)c->num("pitch", 0);
    r.camera.fov_y = std::clamp((float)c->num("fov_y", r.camera.fov_y), 0.3f, 2.5f);
  }
  r.scene = v.str("scene", r.scene);
  if (auto ps = v.get("panels"); ps && ps->kind == json::Value::Kind::Array) {
    for (auto& e : ps->a) {
      Panel p;
      p.exe = e.str("exe");
      p.title = e.str("title");
      p.url = e.str("url");
      p.yaw = (float)e.num("yaw", 0);
      p.height = (float)e.num("height", 0);
      p.distance = std::clamp((float)e.num("distance", p.distance), 0.3f, 20.0f);
      p.width = std::clamp((float)e.num("width", p.width), 0.1f, 20.0f);
      p.aspect = std::clamp((float)e.num("aspect", p.aspect), 0.05f, 20.0f);
      p.pitch = std::clamp((float)e.num("pitch", 0), -1.5708f, 1.5708f);
      if (auto at = e.get("at"); at && at->kind == json::Value::Kind::Array && at->a.size() == 3)
        p.anchor = {(float)at->a[0].n, (float)at->a[1].n, (float)at->a[2].n};
      if (!p.exe.empty()) r.panels.push_back(std::move(p));
    }
  }
  *this = std::move(r);
  return true;
}

bool snap_to_panels(std::vector<Panel>& panels, int i, float reach) {
  const Panel& p = panels[i];
  const float gap = 0.006f;  // a hair apart: edges that touch, never overlap
  float best = reach;
  bool found = false;
  Vec3 to, out, toward;
  float pw = p.width / 2, ph = p.panel_height() / 2;
  // The nearest of `options` to `x`, if within reach; else x.
  auto align = [&](float x, std::initializer_list<float> options) {
    float b = x, d = reach;
    for (float o : options)
      if (std::fabs(x - o) < d) d = std::fabs(x - o), b = o;
    return b;
  };
  for (int k = 0; k < (int)panels.size(); ++k) {
    if (k == i) continue;
    const Panel& q = panels[k];
    if (dot(p.out(), q.out()) < 0.96f) continue;  // not facing the same way
    Vec3 rel = p.centre() - q.centre();
    if (std::fabs(dot(rel, q.out())) > 0.3f) continue;  // not in the same plane, near enough
    float x = dot(rel, q.right()), y = dot(rel, q.up());
    float qw = q.width / 2, qh = q.panel_height() / 2;
    float side = qw + pw + gap, stack = qh + ph + gap;
    float nx = x, ny = y, d = best;
    bool hit = false;
    if (std::fabs(y) < qh + ph) {  // level with it: beside, to the left or right
      for (float s : {side, -side})
        if (std::fabs(x - s) < d) d = std::fabs(x - s), nx = s, hit = true;
      if (hit) ny = align(y, {qh - ph, ph - qh, 0.0f});
    }
    if (std::fabs(x) < qw + pw) {  // over or under it
      for (float s : {stack, -stack})
        if (std::fabs(y - s) < d) {
          d = std::fabs(y - s), ny = s, hit = true;
          nx = align(x, {pw - qw, qw - pw, 0.0f});
        }
    }
    if (!hit) continue;
    best = d;
    found = true;
    to = q.centre() + q.right() * nx + q.up() * ny;
    out = q.out();
    toward = q.forward();
  }
  if (found) panels[i].set_pose(to, out, toward);
  return found;
}

void tidy(std::vector<Panel>& panels, Vec3 eye, float yaw, float distance) {
  if (panels.empty()) return;
  const float gap = 0.05f, widest = 2.3f;  // a row spans at most about 130 degrees
  std::vector<int> order(panels.size());
  for (size_t i = 0; i < order.size(); ++i) order[i] = int(i);
  auto round_from = [&](const Panel& p) {  // where it is now, left to right as seen from `eye`
    Vec3 d = p.centre() - eye;
    float a = std::atan2(d.x, -d.z) - yaw;
    return std::atan2(std::sin(a), std::cos(a));
  };
  std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return round_from(panels[a]) < round_from(panels[b]); });
  std::vector<std::vector<int>> rows(1);
  float span = 0;
  for (int i : order) {
    float s = (panels[i].width + gap) / distance;
    if (span + s > widest && !rows.back().empty()) rows.emplace_back(), span = 0;
    rows.back().push_back(i);
    span += s;
  }
  float y = 0;
  for (size_t r = 0; r < rows.size(); ++r) {
    float total = 0, tall = 0;
    for (int i : rows[r]) total += (panels[i].width + gap) / distance, tall = std::max(tall, panels[i].panel_height());
    if (r > 0) y += tall / 2;
    float at = yaw - total / 2;
    for (int i : rows[r]) {
      Panel& p = panels[i];
      float s = (p.width + gap) / distance;
      p.anchor = eye;
      p.distance = distance;
      p.yaw = at + s / 2;
      p.height = y;
      p.pitch = 0;
      at += s;
    }
    y += tall / 2 + Panel::kHandleGap + Panel::kHandleHeight + gap;
  }
}

int reattach(std::vector<Panel>& panels, const std::vector<OpenWindow>& open) {
  std::vector<bool> taken(open.size(), false);
  for (auto& p : panels)
    for (size_t i = 0; i < open.size(); ++i)
      if (p.window == open[i].window) taken[i] = true;
  int found = 0;
  for (int pass = 0; pass < 2; ++pass) {  // exact titles first, then any window of the same program
    for (auto& p : panels) {
      if (p.window || !p.url.empty()) continue;  // a web page is opened again, not found
      for (size_t i = 0; i < open.size(); ++i) {
        if (taken[i] || open[i].exe != p.exe || (pass == 0 && open[i].title != p.title)) continue;
        p.window = open[i].window;
        p.title = open[i].title;
        taken[i] = true;
        ++found;
        break;
      }
    }
  }
  return found;
}

}  // namespace fi
