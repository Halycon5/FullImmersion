#include "core/mind.h"
#include "core/json.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>

namespace fi {

namespace {

std::string lower(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  // "in_progress", "in-progress" and "in progress" are one word here
  for (auto& c : s)
    if (c == '_' || c == '-') c = ' ';
  return s;
}

}  // namespace

const char* name_of(StarKind k) {
  switch (k) {
    case StarKind::Project: return "project";
    case StarKind::Goal: return "goal";
    case StarKind::Idea: return "idea";
    default: return "task";
  }
}
const char* name_of(StarStatus s) {
  switch (s) {
    case StarStatus::Idea: return "idea";
    case StarStatus::Active: return "active";
    case StarStatus::Waiting: return "waiting";
    case StarStatus::Blocked: return "blocked";
    case StarStatus::Done: return "done";
    case StarStatus::Dropped: return "dropped";
    default: return "planned";
  }
}
const char* name_of(LinkKind k) {
  switch (k) {
    case LinkKind::Part: return "part";
    case LinkKind::Needs: return "needs";
    case LinkKind::Leads: return "leads";
    default: return "relates";
  }
}

StarKind kind_of(const std::string& raw, StarKind fallback) {
  std::string s = lower(raw);
  if (s == "project") return StarKind::Project;
  if (s == "task" || s == "subtask" || s == "sub task" || s == "step") return StarKind::Task;
  if (s == "goal" || s == "aim" || s == "dream") return StarKind::Goal;
  if (s == "idea" || s == "thought" || s == "note") return StarKind::Idea;
  return fallback;
}
StarStatus status_of(const std::string& raw, StarStatus fallback) {
  std::string s = lower(raw);
  if (s == "idea" || s == "someday" || s == "maybe") return StarStatus::Idea;
  if (s == "planned" || s == "todo" || s == "to do" || s == "next" || s == "not started") return StarStatus::Planned;
  if (s == "active" || s == "in progress" || s == "doing" || s == "wip" || s == "working" || s == "started")
    return StarStatus::Active;
  if (s == "waiting" || s == "paused" || s == "on hold" || s == "review" || s == "in review") return StarStatus::Waiting;
  if (s == "blocked" || s == "stuck") return StarStatus::Blocked;
  if (s == "done" || s == "complete" || s == "completed" || s == "merged" || s == "finished") return StarStatus::Done;
  if (s == "dropped" || s == "cancelled" || s == "canceled" || s == "abandoned") return StarStatus::Dropped;
  return fallback;
}
LinkKind link_kind_of(const std::string& raw, LinkKind fallback) {
  std::string s = lower(raw);
  if (s == "part" || s == "part of" || s == "subtask" || s == "child") return LinkKind::Part;
  if (s == "needs" || s == "blocked by" || s == "depends" || s == "depends on" || s == "after") return LinkKind::Needs;
  if (s == "leads" || s == "leads to" || s == "towards" || s == "for") return LinkKind::Leads;
  if (s == "relates" || s == "related" || s == "relates to" || s == "see") return LinkKind::Relates;
  return fallback;
}

void status_rgb(StarStatus s, float rgb[3]) {
  static const float c[7][3] = {
      {0.62f, 0.45f, 1.00f},  // idea: lavender
      {0.30f, 0.62f, 1.00f},  // planned: blue
      {0.35f, 1.00f, 0.50f},  // active: green
      {1.00f, 0.72f, 0.20f},  // waiting: amber
      {1.00f, 0.22f, 0.25f},  // blocked: red
      {0.55f, 0.85f, 0.80f},  // done: pale teal, quieter
      {0.35f, 0.33f, 0.38f},  // dropped: grey
  };
  for (int i = 0; i < 3; ++i) rgb[i] = c[int(s)][i];
}
uint32_t status_srgb(StarStatus s) {
  static const uint32_t c[7] = {0xB89CFF, 0x6FB0FF, 0x6FFF94, 0xFFC35A, 0xFF5A63, 0xA8E0D8, 0x8C8A92};
  return c[int(s)];
}
void link_rgb(LinkKind k, float rgb[3]) {
  static const float c[4][3] = {
      {0.80f, 0.72f, 1.00f},  // part: soft lavender white
      {1.00f, 0.45f, 0.20f},  // needs: orange
      {1.00f, 0.85f, 0.35f},  // leads: gold
      {0.35f, 0.65f, 1.00f},  // relates: blue
  };
  for (int i = 0; i < 3; ++i) rgb[i] = c[int(k)][i];
}
float star_radius(StarKind k) {
  switch (k) {
    case StarKind::Project: return 2.0f;
    case StarKind::Goal: return 2.6f;
    case StarKind::Idea: return 0.9f;
    default: return 1.15f;
  }
}

// --- directions ---

Vec3 dir_of(float lon_deg, float lat_deg) {
  float lo = lon_deg * kPi / 180, la = lat_deg * kPi / 180;
  return {std::cos(la) * std::sin(lo), std::sin(la), -std::cos(la) * std::cos(lo)};
}
void lon_lat_of(Vec3 d, float& lon_deg, float& lat_deg) {
  d = normalize(d);
  lat_deg = std::asin(std::clamp(d.y, -1.0f, 1.0f)) * 180 / kPi;
  lon_deg = std::atan2(d.x, -d.z) * 180 / kPi;
}

namespace {

// 0..1, the same every time for the same id (and salt): the "semi-random" in each star's place.
float hash01(const std::string& s, uint32_t salt) {
  uint32_t h = 2166136261u ^ salt * 16777619u;
  for (unsigned char c : s) h = (h ^ c) * 16777619u;
  h ^= h >> 15, h *= 0x2c1b3c6du, h ^= h >> 12;
  return float(h & 0xFFFFFF) / float(0x1000000);
}

}  // namespace

// --- the map ---

int MindMap::find(const std::string& id) const {
  for (size_t i = 0; i < stars.size(); ++i)
    if (stars[i].id == id) return int(i);
  return -1;
}

std::string MindMap::to_json() const {
  using json::number;
  using json::quote;
  std::string o = "{\n  \"stars\": [";
  for (size_t i = 0; i < stars.size(); ++i) {
    const Star& s = stars[i];
    o += i ? ",\n    {" : "\n    {";
    o += "\"id\": " + quote(s.id) + ", \"title\": " + quote(s.title) + ", \"kind\": " + quote(name_of(s.kind)) +
         ", \"status\": " + quote(name_of(s.status));
    if (s.pinned)
      o += ", \"lon\": " + number(std::round(s.lon * 10) / 10 + 0.0) + ", \"lat\": " + number(std::round(s.lat * 10) / 10 + 0.0);
    if (!s.note.empty()) o += ", \"note\": " + quote(s.note);
    if (!s.open.empty()) o += ", \"open\": " + quote(s.open);
    o += "}";
  }
  o += stars.empty() ? "],\n  \"links\": [" : "\n  ],\n  \"links\": [";
  for (size_t i = 0; i < links.size(); ++i) {
    const StarLink& l = links[i];
    o += i ? ",\n    {" : "\n    {";
    o += "\"from\": " + quote(l.from) + ", \"to\": " + quote(l.to) + ", \"kind\": " + quote(name_of(l.kind)) + "}";
  }
  o += links.empty() ? "]\n}\n" : "\n  ]\n}\n";
  return o;
}

bool MindMap::from_json(const std::string& text, std::string* err) {
  json::Value v;
  if (!json::parse(text, v) || v.kind != json::Value::Kind::Object) {
    if (err) *err = "not JSON (or not an object)";
    return false;
  }
  const json::Value* sv = v.get("stars");
  if (!sv || sv->kind != json::Value::Kind::Array) {
    if (err) *err = "no \"stars\" list";
    return false;
  }
  MindMap m;
  for (auto& e : sv->a) {
    if (e.kind != json::Value::Kind::Object) continue;
    Star s;
    s.title = e.str("title");
    s.id = e.str("id");
    if (s.id.empty() && s.title.empty()) continue;
    if (s.id.empty()) s.id = m.new_id(s.title);
    if (m.find(s.id) >= 0) continue;  // the first of a name wins
    if (s.title.empty()) s.title = s.id;
    s.kind = kind_of(e.str("kind"), StarKind::Task);
    s.status = status_of(e.str("status"), StarStatus::Planned);
    s.note = e.str("note");
    s.open = e.str("open");
    const json::Value *lo = e.get("lon"), *la = e.get("lat");
    if (lo && la && lo->kind == json::Value::Kind::Number && la->kind == json::Value::Kind::Number &&
        std::isfinite(lo->n) && std::isfinite(la->n)) {
      s.lon = float(lo->n), s.lat = std::clamp(float(la->n), -90.0f, 90.0f), s.pinned = true;
    }
    // (an older map's "x" and "z", a flat board's, are let go: the globe places everything)
    m.stars.push_back(std::move(s));
  }
  if (const json::Value* lv = v.get("links"); lv && lv->kind == json::Value::Kind::Array) {
    for (auto& e : lv->a) {
      if (e.kind != json::Value::Kind::Object) continue;
      StarLink l;
      l.from = e.str("from");
      l.to = e.str("to");
      if (l.from.empty() || l.to.empty() || l.from == l.to) continue;
      l.kind = link_kind_of(e.str("kind"), LinkKind::Relates);
      m.links.push_back(std::move(l));
    }
  }
  m.layout();
  *this = std::move(m);
  return true;
}

std::string MindMap::new_id(const std::string& title) const {
  std::string base;
  for (char c : title) {
    if (std::isalnum((unsigned char)c)) base += char(std::tolower((unsigned char)c));
    else if (!base.empty() && base.back() != '-') base += '-';
    if (base.size() >= 32) break;
  }
  while (!base.empty() && base.back() == '-') base.pop_back();
  if (base.empty()) base = "star";
  if (find(base) < 0) return base;
  for (int n = 2;; ++n) {
    std::string id = base + "-" + std::to_string(n);
    if (find(id) < 0) return id;
  }
}

bool MindMap::toggle_link(const std::string& from, const std::string& to, LinkKind kind) {
  if (from == to || find(from) < 0 || find(to) < 0) return false;
  for (size_t i = 0; i < links.size(); ++i) {
    const StarLink& l = links[i];
    if ((l.from == from && l.to == to) || (l.from == to && l.to == from)) {
      links.erase(links.begin() + long(i));
      layout();
      return false;
    }
  }
  links.push_back({from, to, kind});
  layout();
  return true;
}

void MindMap::remove_star(const std::string& id) {
  int i = find(id);
  if (i < 0) return;
  stars.erase(stars.begin() + i);
  links.erase(std::remove_if(links.begin(), links.end(), [&](const StarLink& l) { return l.from == id || l.to == id; }),
              links.end());
  layout();
}

void MindMap::layout() {
  const size_t n = stars.size();
  std::map<std::string, int> index;
  for (size_t i = 0; i < n; ++i) index[stars[i].id] = int(i);
  // What each is part of: its first "part" link out. A loop (a part of its own part) is cut where it closes.
  for (auto& s : stars) s.parent = -1, s.depth = 0;
  for (auto& l : links) {
    if (l.kind != LinkKind::Part) continue;
    auto a = index.find(l.from), b = index.find(l.to);
    if (a == index.end() || b == index.end() || a->second == b->second) continue;
    Star& child = stars[size_t(a->second)];
    if (child.parent >= 0) continue;
    bool loop = false;
    for (int up = b->second, guard = 0; up >= 0 && guard <= int(n); up = stars[size_t(up)].parent, ++guard)
      if (up == a->second) loop = true;
    if (!loop) child.parent = b->second;
  }
  std::vector<std::vector<int>> kids(n);
  std::vector<int> roots;
  for (size_t i = 0; i < n; ++i) {
    if (stars[i].parent >= 0) kids[size_t(stars[i].parent)].push_back(int(i));
    else roots.push_back(int(i));
  }
  // The bases: spread evenly over the innermost shell (a golden spiral), a little in and out of it.
  std::vector<int> order;
  for (size_t k = 0; k < roots.size(); ++k) {
    Star& s = stars[size_t(roots[k])];
    Vec3 d;
    if (s.pinned) {
      d = dir_of(s.lon, s.lat);
    } else {
      float count = float(roots.size());
      float y = 1 - 2 * (float(k) + 0.5f) / count;
      y *= 0.8f;  // keep off the poles: looking down on a star straight overhead is awkward
      float r = std::sqrt(std::max(0.0f, 1 - y * y));
      float a = float(k) * 2.39996f + 0.35f;
      d = {r * std::sin(a), y, -r * std::cos(a)};
    }
    s.pos = normalize(d) * (kMindCore + 5 * hash01(s.id, 1));
    s.depth = 0;
    order.push_back(roots[k]);
  }
  // Each layer out: its parts round it in a cone (two rings of them when there are many), each a semi-random step
  // further out than it.
  for (size_t q = 0; q < order.size(); ++q) {
    const Star& p = stars[size_t(order[q])];
    const std::vector<int>& ks = kids[size_t(order[q])];
    if (ks.empty()) continue;
    Vec3 dp = normalize(p.pos);
    float rp = length(p.pos);
    Vec3 helper = std::fabs(dp.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0};
    Vec3 u = normalize(cross(dp, helper)), v = cross(dp, u);
    size_t count = ks.size();
    bool two = count > 7;
    float az0 = hash01(p.id, 7) * 2 * kPi;
    for (size_t k = 0; k < count; ++k) {
      Star& c = stars[size_t(ks[k])];
      c.depth = p.depth + 1;
      float rc = rp + 11 + 9 * hash01(c.id, 2);
      if (two && k % 2) rc += 7;  // the outer ring a layer's half further, for depth
      Vec3 d;
      if (c.pinned) {
        d = dir_of(c.lon, c.lat);
      } else {
        size_t in_ring = two ? (count + 1) / 2 : count;
        // Wide enough that neighbours round the ring stand about 15 m apart at their shell (room for their names).
        float spread = std::asin(std::min(0.9f, float(in_ring) * 15.0f / (2 * kPi * rc)));
        spread = std::clamp(spread, 0.2f, 1.0f) * (two && k % 2 ? 1.45f : 1.0f);
        spread *= 0.88f + 0.24f * hash01(c.id, 3);
        float az = az0 + 2 * kPi * float(k) / float(count) + 0.35f * (hash01(c.id, 4) - 0.5f);
        d = dp * std::cos(spread) + (u * std::cos(az) + v * std::sin(az)) * std::sin(spread);
      }
      c.pos = normalize(d) * rc;
      order.push_back(ks[k]);
    }
  }
}

int MindMap::pick(const Ray& ray, Quat spin, float* t_out) const {
  int best = -1;
  float best_t = 1e30f;
  for (size_t i = 0; i < stars.size(); ++i) {
    float r = star_radius(stars[i].kind) * 1.3f;
    Vec3 oc = ray.origin - rotate(spin, stars[i].pos);
    float b = dot(oc, ray.dir), c = dot(oc, oc) - r * r;
    float disc = b * b - c;
    if (disc < 0) continue;
    float t = -b - std::sqrt(disc);
    if (t < 0) t = -b + std::sqrt(disc);
    if (t < 0 || t >= best_t) continue;
    best_t = t, best = int(i);
  }
  if (t_out) *t_out = best_t;
  return best;
}

float MindMap::outer() const {
  float r = kMindCore;
  for (auto& s : stars) r = std::max(r, length(s.pos));
  return r;
}

// --- what's drawn ---

namespace {

struct Builder {
  Scene sc;
  // Triangles gathered by look (texture, shade, colour, strength), made into batches at the end.
  struct Group {
    std::string tex;
    Shade shade;
    float rgb[3];
    float strength;
    std::vector<uint32_t> idx;
  };
  std::vector<Group> groups;
  Group& group(const std::string& tex, Shade shade, const float rgb[3], float strength) {
    for (auto& g : groups)
      if (g.tex == tex && g.shade == shade && g.strength == strength && g.rgb[0] == rgb[0] && g.rgb[1] == rgb[1] &&
          g.rgb[2] == rgb[2])
        return g;
    groups.push_back({tex, shade, {rgb[0], rgb[1], rgb[2]}, strength, {}});
    return groups.back();
  }
  uint32_t vert(Vec3 p, Vec3 n, float u, float v) {
    sc.vertices.push_back({p.x, p.y, p.z, n.x, n.y, n.z, u, v});
    return uint32_t(sc.vertices.size() - 1);
  }
  // A square facing you, `half` each way from `c`.
  void facing(Group& g, Vec3 c, Vec3 right, Vec3 up, float half) {
    Vec3 n = cross(right, up);
    Vec3 r = right * half, u = up * half;
    uint32_t a = vert(c - r + u, n, 0, 0), b = vert(c + r + u, n, 1, 0), d = vert(c + r - u, n, 1, 1),
             e = vert(c - r - u, n, 0, 1);
    for (uint32_t i : {a, b, d, a, d, e}) g.idx.push_back(i);
  }
  // A star facing you: `points` points round, `inner` of the way in between them, `h` thick each way (towards you
  // and away), a point up.
  void star(Group& g, Vec3 c, Vec3 right, Vec3 up, float r, int points, float inner, float h) {
    Vec3 toward = cross(right, up);  // (towards the camera)
    std::vector<Vec3> ring;
    for (int k = 0; k < points * 2; ++k) {
      float a = float(k) * kPi / float(points);
      float rr = k % 2 ? r * inner : r;
      ring.push_back(c + right * (std::sin(a) * rr) + up * (std::cos(a) * rr));
    }
    Vec3 front = c + toward * h, back = c - toward * h;
    for (size_t k = 0; k < ring.size(); ++k) {
      Vec3 a = ring[k], b = ring[(k + 1) % ring.size()];
      for (Vec3 apex : {front, back}) {
        Vec3 n = normalize(cross(a - apex, b - apex));
        if (dot(n, apex - c) < 0) n = n * -1.0f;  // outwards
        uint32_t i0 = vert(apex, n, 0.5f, 0.5f), i1 = vert(a, n, 0.5f, 0.5f), i2 = vert(b, n, 0.5f, 0.5f);
        g.idx.push_back(i0), g.idx.push_back(i1), g.idx.push_back(i2);
      }
    }
  }
  Scene finish() {
    for (Shade pass : {Shade::Lit, Shade::Glow, Shade::Add})
      for (auto& g : groups) {
        if (g.shade != pass || g.idx.empty()) continue;
        SceneBatch b;
        b.texture = g.tex;
        b.shade = g.shade;
        b.tint[0] = g.rgb[0], b.tint[1] = g.rgb[1], b.tint[2] = g.rgb[2];
        b.strength = g.strength;
        b.first = uint32_t(sc.indices.size());
        b.count = uint32_t(g.idx.size());
        sc.indices.insert(sc.indices.end(), g.idx.begin(), g.idx.end());
        sc.batches.push_back(b);
      }
    return std::move(sc);
  }
};

}  // namespace

Scene mind_scene(const MindMap& m, int hovered, int chosen, Quat spin, Vec3 right, Vec3 up) {
  Builder bd;
  right = normalize(right), up = normalize(up);
  for (size_t i = 0; i < m.stars.size(); ++i) {
    const Star& s = m.stars[i];
    float rgb[3];
    status_rgb(s.status, rgb);
    bool hot = int(i) == hovered, picked = int(i) == chosen;
    float r = star_radius(s.kind);
    Vec3 c = rotate(spin, s.pos);
    float lift = hot || picked ? 1.35f : s.status == StarStatus::Done ? 0.8f : s.status == StarStatus::Dropped ? 0.6f : 1.0f;
    float body[3] = {std::min(1.0f, rgb[0] * lift), std::min(1.0f, rgb[1] * lift), std::min(1.0f, rgb[2] * lift)};
    auto& g = bd.group("white", Shade::Lit, body, 1);
    switch (s.kind) {
      case StarKind::Project: bd.star(g, c, right, up, r, 5, 0.45f, r * 0.35f); break;
      case StarKind::Goal: bd.star(g, c, right, up, r, 4, 0.28f, r * 0.3f); break;
      case StarKind::Idea: bd.star(g, c, right, up, r, 8, 0.85f, r * 0.45f); break;
      default: bd.star(g, c, right, up, r, 5, 0.5f, r * 0.35f); break;
    }
    // Its glow round it, just behind it.
    float glow = s.status == StarStatus::Done ? 0.45f : s.status == StarStatus::Dropped ? 0.2f : 0.95f;
    if (s.status == StarStatus::Active || s.status == StarStatus::Blocked) glow = 1.25f;
    if (hot) glow *= 1.5f;
    Vec3 behind = cross(up, right) * (r * 0.5f);  // away from the camera
    bd.facing(bd.group("glow", Shade::Add, rgb, glow), c + behind, right, up, r * 3.4f);
    if (picked || hot) {
      const float white[3] = {1, 1, 1};
      bd.facing(bd.group("ring", Shade::Add, picked ? white : rgb, picked ? 1.1f : 0.6f), c, right, up, r * 2.2f);
    }
  }
  Scene sc = bd.finish();
  sc.ambient[0] = 1.25f, sc.ambient[1] = 1.25f, sc.ambient[2] = 1.3f;
  sc.ground[0] = 0.25f, sc.ground[1] = 0.22f, sc.ground[2] = 0.35f;
  sc.sun_dir = normalize(Vec3{-0.5f, 0.8f, 0.35f});
  sc.sun[0] = sc.sun[1] = sc.sun[2] = 0.45f;
  sc.fog_density = 0;
  sc.sky = false;
  return sc;
}

std::vector<MindLine> mind_lines(const MindMap& m, int hovered, Quat spin) {
  std::vector<MindLine> out;
  std::string hot = hovered >= 0 && hovered < (int)m.stars.size() ? m.stars[size_t(hovered)].id : "";
  for (auto& l : m.links) {
    int a = m.find(l.from), b = m.find(l.to);
    if (a < 0 || b < 0) continue;
    const Star &sa = m.stars[size_t(a)], &sb = m.stars[size_t(b)];
    float rgb[3];
    link_rgb(l.kind, rgb);
    float alpha = l.kind == LinkKind::Relates ? 0.55f : 0.85f;
    float width = l.kind == LinkKind::Part ? 0.3f : l.kind == LinkKind::Relates ? 0.18f : 0.25f;
    if (!hot.empty() && (l.from == hot || l.to == hot)) alpha = 1, width *= 1.6f;
    // An arc round the centre: the way slides from one star's to the other's, the distance with it, bowed outward
    // the further round it goes (a link never cuts through the empty middle).
    Vec3 pa = sa.pos, pb = sb.pos;
    float ra = length(pa), rb = length(pb);
    Vec3 da = normalize(pa), db = normalize(pb);
    float angle = std::acos(std::clamp(dot(da, db), -1.0f, 1.0f));
    int segs = std::clamp(int(angle / 0.08f), 1, 24);
    std::vector<Vec3> pts;
    for (int k = 0; k <= segs; ++k) {
      float t = float(k) / float(segs);
      Vec3 d;
      if (angle < 1e-3f) {
        d = da;
      } else if (angle > kPi - 1e-3f) {  // opposite sides: round by way of "up"
        Vec3 side = normalize(cross(da, std::fabs(da.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0}));
        float th = t * kPi;
        d = da * std::cos(th) + side * std::sin(th);
      } else {
        float s0 = std::sin((1 - t) * angle) / std::sin(angle), s1 = std::sin(t * angle) / std::sin(angle);
        d = da * s0 + db * s1;
      }
      float r = ra + (rb - ra) * t + std::sin(t * kPi) * angle * 0.12f * (ra + rb) / 2;
      pts.push_back(rotate(spin, normalize(d) * r));
    }
    // Stop at the stars' edges.
    float ea = star_radius(sa.kind) * 1.1f, eb = star_radius(sb.kind) * 1.1f;
    if (pts.size() >= 2) {
      Vec3 s0 = pts[1] - pts[0];
      if (length(s0) > ea) pts[0] = pts[0] + normalize(s0) * ea;
      Vec3 s1 = pts[pts.size() - 2] - pts.back();
      if (length(s1) > eb) pts.back() = pts.back() + normalize(s1) * eb;
    }
    for (size_t k = 0; k + 1 < pts.size(); ++k) {
      MindLine ml;
      ml.from = pts[k], ml.to = pts[k + 1];
      ml.width = width;
      ml.rgba[0] = rgb[0], ml.rgba[1] = rgb[1], ml.rgba[2] = rgb[2], ml.rgba[3] = alpha;
      out.push_back(ml);
    }
  }
  // The innermost shell, faintly: its equator and two meridians, turning with the globe.
  const int ring_segs = 72;
  for (int ring = 0; ring < 3; ++ring)
    for (int k = 0; k < ring_segs; ++k) {
      auto at = [&](int j) {
        float a = 2 * kPi * float(j) / float(ring_segs);
        Vec3 p = ring == 0   ? Vec3{std::sin(a), 0, -std::cos(a)}
                 : ring == 1 ? Vec3{std::sin(a), std::cos(a), 0}
                             : Vec3{0, std::cos(a), -std::sin(a)};
        return rotate(spin, p * kMindCore);
      };
      MindLine ml;
      ml.from = at(k), ml.to = at(k + 1);
      ml.width = 0.12f;
      ml.rgba[0] = 0.55f, ml.rgba[1] = 0.45f, ml.rgba[2] = 0.95f, ml.rgba[3] = 0.16f;
      out.push_back(ml);
    }
  return out;
}

// --- agents ---

namespace {

AgentReply bad(const std::string& why) { return {400, "application/json", "{\"error\": " + json::quote(why) + "}"}; }

}  // namespace

std::optional<AgentReply> mind_handle(MindMap& m, const AgentRequest& req, bool& changed) {
  if (req.path != "/mind" && req.path.rfind("/mind/", 0) != 0) return std::nullopt;
  if (req.method == "GET" && req.path == "/mind") return AgentReply{200, "application/json", m.to_json()};
  if (req.method != "POST") return bad("GET /mind, or POST /mind/star, /mind/link or /mind/remove");
  json::Value v;
  if (!json::parse(req.body, v) || v.kind != json::Value::Kind::Object) return bad("the body must be a JSON object");

  if (req.path == "/mind/star") {
    std::string id = v.str("id"), title = v.str("title");
    std::string parent = v.str("part_of");
    if (!parent.empty() && m.find(parent) < 0) return bad("no star \"" + parent + "\" to be part of");
    int i = id.empty() ? -1 : m.find(id);
    if (i < 0) {
      if (title.empty() && id.empty()) return bad("a new star needs a title (or an id)");
      Star s;
      s.id = id.empty() ? m.new_id(title) : id;
      s.title = title.empty() ? s.id : title;
      m.stars.push_back(s);
      i = int(m.stars.size()) - 1;
    }
    Star& s = m.stars[size_t(i)];
    if (!title.empty()) s.title = title;
    if (v.get("kind")) s.kind = kind_of(v.str("kind"), s.kind);
    if (v.get("status")) s.status = status_of(v.str("status"), s.status);
    if (v.get("note")) s.note = v.str("note");
    if (v.get("open")) s.open = v.str("open");
    const json::Value *lo = v.get("lon"), *la = v.get("lat");
    if (lo && la && lo->kind == json::Value::Kind::Number && la->kind == json::Value::Kind::Number)
      s.lon = float(lo->n), s.lat = std::clamp(float(la->n), -90.0f, 90.0f), s.pinned = true;
    std::string sid = s.id;
    if (!parent.empty() && parent != sid) {
      bool there = false;
      for (auto& l : m.links) there |= l.kind == LinkKind::Part && l.from == sid && l.to == parent;
      if (!there) m.links.push_back({sid, parent, LinkKind::Part});
    }
    m.layout();
    changed = true;
    return AgentReply{200, "application/json", "{\"ok\": true, \"id\": " + json::quote(sid) + "}"};
  }
  if (req.path == "/mind/link") {
    std::string from = v.str("from"), to = v.str("to");
    if (m.find(from) < 0 || m.find(to) < 0) return bad("from and to must be ids of stars");
    if (from == to) return bad("a star can't link to itself");
    LinkKind kind = link_kind_of(v.str("kind"), LinkKind::Relates);
    const json::Value* rm = v.get("remove");
    bool remove = rm && rm->kind == json::Value::Kind::Bool && rm->b;
    auto it = std::find_if(m.links.begin(), m.links.end(), [&](const StarLink& l) {
      return (l.from == from && l.to == to) || (l.from == to && l.to == from);
    });
    if (remove) {
      if (it != m.links.end()) m.links.erase(it), changed = true;
    } else if (it != m.links.end()) {
      *it = {from, to, kind};
      changed = true;
    } else {
      m.links.push_back({from, to, kind});
      changed = true;
    }
    m.layout();
    return AgentReply{200, "application/json", "{\"ok\": true}"};
  }
  if (req.path == "/mind/remove") {
    std::string id = v.str("id");
    if (m.find(id) < 0) return bad("no star \"" + id + "\"");
    m.remove_star(id);
    changed = true;
    return AgentReply{200, "application/json", "{\"ok\": true}"};
  }
  return bad("GET /mind, or POST /mind/star, /mind/link or /mind/remove");
}

// --- a first map ---

MindMap starter_mind() {
  MindMap m;
  auto add = [&](const char* id, const char* title, StarKind k, StarStatus s, const char* note = "",
                 const char* open = "") {
    Star st;
    st.id = id, st.title = title, st.kind = k, st.status = s, st.note = note, st.open = open;
    m.stars.push_back(st);
  };
  using K = StarKind;
  using S = StarStatus;
  add("fullimmersion", "FullImmersion", K::Project, S::Active, "The city that mirrors my PC",
      "https://github.com/halycon5/fullimmersion");
  add("second-brain", "My second brain", K::Goal, S::Active, "Everything on my PC, live and around me");
  add("rz-engine", "RZ Engine", K::Project, S::Active, "My engine: sophonts, OpenXR, Jolt");
  add("switchboard", "Switchboard", K::Project, S::Active, "Where my agents meet");
  add("central-hub", "Central Hub", K::Project, S::Active, "Urgencies, dailies and finances");
  struct Part { const char* id; const char* title; S s; const char* note; const char* of; };
  const Part parts[] = {
      {"flat-room", "Flat room and panels", S::Done, "M1: my windows round me", "fullimmersion"},
      {"headset", "Room in the headset", S::Done, "M2: Beyond 2 and Index", "fullimmersion"},
      {"agents-door", "Agents in the room", S::Done, "M3: the door on 127.0.0.1", "fullimmersion"},
      {"city8", "City 8", S::Done, "RP_City8 round my desk", "fullimmersion"},
      {"tv", "The TV", S::Done, "Whatever plays, on the wall", "fullimmersion"},
      {"tv-remote", "TV remote", S::Waiting, "In review", "tv"},
      {"boards", "Bank and task boards", S::Done, "Era and my Claude tasks", "fullimmersion"},
      {"shops", "Shops", S::Done, "Programs and scripts", "fullimmersion"},
      {"live-badge", "Live badge", S::Done, "What viewers see when I share", "fullimmersion"},
      {"phone", "Discord phone", S::Done, "P puts it in my hand", "fullimmersion"},
      {"sophont-body", "My sophont body", S::Waiting, "Customise window in review", "fullimmersion"},
      {"task-npcs", "Task NPCs", S::Waiting, "Workspots in review", "fullimmersion"},
      {"live-editing", "Live editing", S::Waiting, "Rebuild while it runs", "flat-room"},
      {"carry-things", "Carry the TV, boards, shops", S::Waiting, "In review", "flat-room"},
      {"artifacts", "Artifacts on panels", S::Waiting, "In review", "flat-room"},
      {"mind-space", "Mind space", S::Active, "Home: this globe", "fullimmersion"},
      {"vr-mind", "Mind space in the headset", S::Planned, "Fly it in VR", "mind-space"},
      {"mind-centre", "Something in the centre", S::Idea, "The middle is kept free for it", "mind-space"},
  };
  for (auto& p : parts) {
    add(p.id, p.title, p.s == S::Idea ? K::Idea : K::Task, p.s, p.note);
    m.links.push_back({p.id, p.of, LinkKind::Part});
  }
  m.links.push_back({"fullimmersion", "second-brain", LinkKind::Leads});
  m.links.push_back({"central-hub", "second-brain", LinkKind::Leads});
  m.links.push_back({"switchboard", "second-brain", LinkKind::Leads});
  m.links.push_back({"sophont-body", "rz-engine", LinkKind::Needs});
  m.links.push_back({"task-npcs", "switchboard", LinkKind::Needs});
  m.links.push_back({"boards", "central-hub", LinkKind::Relates});
  m.links.push_back({"agents-door", "switchboard", LinkKind::Relates});
  m.layout();
  return m;
}

}  // namespace fi
