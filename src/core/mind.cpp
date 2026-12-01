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
    case StarKind::Project: return 1.0f;
    case StarKind::Goal: return 1.35f;
    case StarKind::Idea: return 0.42f;
    default: return 0.55f;
  }
}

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
    if (s.placed) o += ", \"x\": " + number(std::round(s.x * 100) / 100 + 0.0) + ", \"z\": " + number(std::round(s.z * 100) / 100 + 0.0);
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
    const json::Value *x = e.get("x"), *z = e.get("z");
    if (x && z && x->kind == json::Value::Kind::Number && z->kind == json::Value::Kind::Number) {
      s.x = float(x->n), s.z = float(z->n);
      s.placed = std::isfinite(s.x) && std::isfinite(s.z);
      if (!s.placed) s.x = s.z = 0;
    }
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
      return false;
    }
  }
  links.push_back({from, to, kind});
  return true;
}

void MindMap::remove_star(const std::string& id) {
  int i = find(id);
  if (i < 0) return;
  stars.erase(stars.begin() + i);
  links.erase(std::remove_if(links.begin(), links.end(), [&](const StarLink& l) { return l.from == id || l.to == id; }),
              links.end());
}

int MindMap::pick(const Ray& ray, float* t_out) const {
  int best = -1;
  float best_t = 1e30f;
  for (size_t i = 0; i < stars.size(); ++i) {
    float r = star_radius(stars[i].kind) * 1.3f;
    Vec3 oc = ray.origin - stars[i].core();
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

void MindMap::bounds(float& cx, float& cz, float& half) const {
  if (stars.empty()) {
    cx = cz = 0, half = 10;
    return;
  }
  float lx = 1e30f, hx = -1e30f, lz = 1e30f, hz = -1e30f;
  for (auto& s : stars) lx = std::min(lx, s.x), hx = std::max(hx, s.x), lz = std::min(lz, s.z), hz = std::max(hz, s.z);
  cx = (lx + hx) / 2, cz = (lz + hz) / 2;
  half = std::max(8.0f, std::max(hx - lx, hz - lz) / 2 + 4);
}

int MindMap::place_unplaced() {
  auto clear_at = [&](float x, float z, float r, size_t self) {
    for (size_t j = 0; j < stars.size(); ++j) {
      if (j == self || !stars[j].placed) continue;
      float need = r + star_radius(stars[j].kind) + 3.2f;  // room for both labels
      float dx = stars[j].x - x, dz = stars[j].z - z;
      if (dx * dx + dz * dz < need * need) return false;
    }
    return true;
  };
  int placed = 0;
  // Parts round what they're part of, while that's placed (a part of a part waits for its parent's spot).
  for (bool more = true; more;) {
    more = false;
    for (size_t i = 0; i < stars.size(); ++i) {
      Star& s = stars[i];
      if (s.placed) continue;
      int parent = -1;
      for (auto& l : links)
        if (l.kind == LinkKind::Part && l.from == s.id) {
          int p = find(l.to);
          if (p >= 0 && stars[size_t(p)].placed) {
            parent = p;
            break;
          }
        }
      if (parent < 0) continue;
      const Star& p = stars[size_t(parent)];
      // Facing away from the middle of the board first, so families spread outwards.
      float away = std::atan2(p.x, -p.z);
      if (std::fabs(p.x) + std::fabs(p.z) < 0.01f) away = 0;
      float r = star_radius(s.kind), d0 = star_radius(p.kind) + r + 4.5f;
      bool done = false;
      for (int ring = 0; ring < 8 && !done; ++ring) {
        float d = d0 + float(ring) * 4.5f;
        int slots = std::max(8, int(2 * kPi * d / 4.0f));
        for (int k = 0; k < slots && !done; ++k) {
          // 0, +1, -1, +2, -2 ... slots round from straight away
          int step = (k + 1) / 2 * (k % 2 ? 1 : -1);
          float a = away + float(step) * 2 * kPi / float(slots);
          float x = p.x + std::sin(a) * d, z = p.z - std::cos(a) * d;
          if (clear_at(x, z, r, i)) {
            s.x = x, s.z = z, s.placed = true, done = true;
          }
        }
      }
      if (done) ++placed, more = true;
    }
  }
  // The rest on a widening spiral round the middle.
  for (size_t i = 0; i < stars.size(); ++i) {
    Star& s = stars[i];
    if (s.placed) continue;
    float r = star_radius(s.kind);
    for (int k = 0; k < 4000; ++k) {
      float a = float(k) * 2.39996f;  // the golden angle
      float d = 6.0f + 2.2f * std::sqrt(float(k)) * 3;
      float x = std::sin(a) * d, z = -std::cos(a) * d;
      if (clear_at(x, z, r, i)) {
        s.x = x, s.z = z, s.placed = true;
        break;
      }
    }
    if (!s.placed) s.placed = true;  // nowhere clear (thousands of stars): where it is
    ++placed;
  }
  return placed;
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
  // A flat square on the board, `half` each way from (x, y, z), its texture right way round from above.
  void flat(Group& g, float x, float y, float z, float half) {
    Vec3 up{0, 1, 0};
    uint32_t a = vert({x - half, y, z - half}, up, 0, 0), b = vert({x + half, y, z - half}, up, 1, 0),
             c = vert({x + half, y, z + half}, up, 1, 1), d = vert({x - half, y, z + half}, up, 0, 1);
    for (uint32_t i : {a, b, c, a, c, d}) g.idx.push_back(i);
  }
  // A star: `points` points round, `inner` of the way in between them, `h` thick each way; a point north.
  void star(Group& g, Vec3 c, float r, int points, float inner, float h) {
    std::vector<Vec3> ring;
    for (int k = 0; k < points * 2; ++k) {
      float a = float(k) * kPi / float(points);
      float rr = k % 2 ? r * inner : r;
      ring.push_back({c.x + std::sin(a) * rr, c.y, c.z - std::cos(a) * rr});
    }
    Vec3 top = c + Vec3{0, h, 0}, bottom = c - Vec3{0, h, 0};
    for (size_t k = 0; k < ring.size(); ++k) {
      Vec3 a = ring[k], b = ring[(k + 1) % ring.size()];
      for (Vec3 apex : {top, bottom}) {
        Vec3 n = normalize(cross(a - apex, b - apex));
        if (dot(n, apex - c) < 0) n = n * -1.0f;  // outwards
        uint32_t i0 = vert(apex, n, 0.5f, 0.5f), i1 = vert(a, n, 0.5f, 0.5f), i2 = vert(b, n, 0.5f, 0.5f);
        g.idx.push_back(i0), g.idx.push_back(i1), g.idx.push_back(i2);
      }
    }
  }
  Scene finish() {
    // Lit first, then glows, then what adds: the renderer sorts by shade too, but keep each kind together.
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

Scene mind_scene(const MindMap& m, int hovered, int chosen) {
  Builder bd;
  for (size_t i = 0; i < m.stars.size(); ++i) {
    const Star& s = m.stars[i];
    float rgb[3];
    status_rgb(s.status, rgb);
    bool hot = int(i) == hovered, picked = int(i) == chosen;
    float r = star_radius(s.kind);
    // The star itself, lit so its facets show; brighter under the pointer.
    float lift = hot || picked ? 1.35f : s.status == StarStatus::Done ? 0.8f : s.status == StarStatus::Dropped ? 0.6f : 1.0f;
    float body[3] = {std::min(1.0f, rgb[0] * lift), std::min(1.0f, rgb[1] * lift), std::min(1.0f, rgb[2] * lift)};
    auto& g = bd.group("white", Shade::Lit, body, 1);
    switch (s.kind) {
      case StarKind::Project: bd.star(g, s.core(), r, 5, 0.45f, r * 0.35f); break;
      case StarKind::Goal: bd.star(g, s.core(), r, 4, 0.28f, r * 0.3f); break;
      case StarKind::Idea: bd.star(g, s.core(), r, 8, 0.85f, r * 0.45f); break;
      default: bd.star(g, s.core(), r, 5, 0.5f, r * 0.35f); break;
    }
    // Its glow on the board.
    float glow = s.status == StarStatus::Done ? 0.45f : s.status == StarStatus::Dropped ? 0.2f : 0.95f;
    if (s.status == StarStatus::Active || s.status == StarStatus::Blocked) glow = 1.25f;
    if (hot) glow *= 1.5f;
    bd.flat(bd.group("glow", Shade::Add, rgb, glow), s.x, 0.02f, s.z, r * 3.4f);
    // A ring round the one chosen (and fainter, the one under the pointer).
    if (picked || hot) {
      const float white[3] = {1, 1, 1};
      bd.flat(bd.group("ring", Shade::Add, picked ? white : rgb, picked ? 1.1f : 0.6f), s.x, 0.03f, s.z, r * 2.2f);
    }
  }
  Scene sc = bd.finish();
  sc.ambient[0] = 1.25f, sc.ambient[1] = 1.25f, sc.ambient[2] = 1.3f;  // from above: the stars' tops near their colour
  sc.ground[0] = 0.25f, sc.ground[1] = 0.22f, sc.ground[2] = 0.35f;
  sc.sun_dir = normalize(Vec3{-0.5f, 0.8f, -0.35f});
  sc.sun[0] = sc.sun[1] = sc.sun[2] = 0.45f;
  sc.fog_density = 0;
  sc.sky = false;
  sc.floor_y = 0;
  return sc;
}

std::vector<MindLine> mind_lines(const MindMap& m, int hovered) {
  std::vector<MindLine> out;
  std::string hot = hovered >= 0 && hovered < (int)m.stars.size() ? m.stars[size_t(hovered)].id : "";
  for (auto& l : m.links) {
    int a = m.find(l.from), b = m.find(l.to);
    if (a < 0 || b < 0) continue;
    const Star &sa = m.stars[size_t(a)], &sb = m.stars[size_t(b)];
    Vec3 d = sb.core() - sa.core();
    float len = length(d);
    float ra = star_radius(sa.kind) * 1.1f, rb = star_radius(sb.kind) * 1.1f;
    if (len <= ra + rb + 0.05f) continue;
    d = d * (1.0f / len);
    MindLine ml;
    ml.from = sa.core() + d * ra;
    ml.to = sb.core() - d * rb;
    float rgb[3];
    link_rgb(l.kind, rgb);
    ml.rgba[0] = rgb[0], ml.rgba[1] = rgb[1], ml.rgba[2] = rgb[2];
    ml.rgba[3] = l.kind == LinkKind::Relates ? 0.55f : 0.85f;
    ml.width = l.kind == LinkKind::Part ? 0.16f : l.kind == LinkKind::Relates ? 0.09f : 0.13f;
    if (!hot.empty() && (l.from == hot || l.to == hot)) ml.rgba[3] = 1, ml.width *= 1.6f;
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
    const json::Value *x = v.get("x"), *z = v.get("z");
    if (x && z && x->kind == json::Value::Kind::Number && z->kind == json::Value::Kind::Number)
      s.x = float(x->n), s.z = float(z->n), s.placed = true;
    std::string sid = s.id;  // (s may move as stars are placed)
    if (!parent.empty() && parent != sid) {
      bool there = false;
      for (auto& l : m.links) there |= l.kind == LinkKind::Part && l.from == sid && l.to == parent;
      if (!there) m.links.push_back({sid, parent, LinkKind::Part});
    }
    m.place_unplaced();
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
    return &m.stars.back();
  };
  auto at = [](Star* s, float x, float z) { s->x = x, s->z = z, s->placed = true; };
  using K = StarKind;
  using S = StarStatus;
  at(add("second-brain", "My second brain", K::Goal, S::Active,
         "Everything on my PC, live and around me"), 0, -34);
  at(add("fullimmersion", "FullImmersion", K::Project, S::Active, "The city that mirrors my PC",
         "https://github.com/halycon5/fullimmersion"), 0, 0);
  at(add("rz-engine", "RZ Engine", K::Project, S::Active, "My engine: sophonts, OpenXR, Jolt"), -40, -6);
  at(add("switchboard", "Switchboard", K::Project, S::Active, "Where my agents meet"), 40, -6);
  at(add("central-hub", "Central Hub", K::Project, S::Active, "Urgencies, dailies and finances"), 0, 36);
  struct Part { const char* id; const char* title; S s; const char* note; };
  const Part parts[] = {
      {"flat-room", "Flat room and panels", S::Done, "M1: my windows round me"},
      {"headset", "Room in the headset", S::Done, "M2: Beyond 2 and Index"},
      {"agents-door", "Agents in the room", S::Done, "M3: the door on 127.0.0.1"},
      {"city8", "City 8", S::Done, "RP_City8 round my desk"},
      {"tv", "The TV", S::Done, "Whatever plays, on the wall"},
      {"tv-remote", "TV remote", S::Waiting, "In review"},
      {"boards", "Bank and task boards", S::Done, "Era and my Claude tasks"},
      {"shops", "Shops", S::Done, "Programs and scripts"},
      {"live-badge", "Live badge", S::Done, "What viewers see when I share"},
      {"phone", "Discord phone", S::Done, "P puts it in my hand"},
      {"sophont-body", "My sophont body", S::Waiting, "Customise window in review"},
      {"task-npcs", "Task NPCs", S::Waiting, "Workspots in review"},
      {"live-editing", "Live editing", S::Waiting, "Rebuild while it runs"},
      {"carry-things", "Carry the TV, boards, shops", S::Waiting, "In review"},
      {"artifacts", "Artifacts on panels", S::Waiting, "In review"},
      {"mind-space", "Mind space", S::Active, "Home: this board"},
  };
  for (auto& p : parts) {
    add(p.id, p.title, K::Task, p.s, p.note);
    m.links.push_back({p.id, "fullimmersion", LinkKind::Part});
  }
  add("vr-mind", "Mind space in the headset", K::Idea, S::Idea, "Fly it in VR");
  m.links.push_back({"vr-mind", "mind-space", LinkKind::Part});
  m.links.push_back({"fullimmersion", "second-brain", LinkKind::Leads});
  m.links.push_back({"central-hub", "second-brain", LinkKind::Leads});
  m.links.push_back({"switchboard", "second-brain", LinkKind::Leads});
  m.links.push_back({"sophont-body", "rz-engine", LinkKind::Needs});
  m.links.push_back({"task-npcs", "switchboard", LinkKind::Needs});
  m.links.push_back({"boards", "central-hub", LinkKind::Relates});
  m.links.push_back({"agents-door", "switchboard", LinkKind::Relates});
  m.place_unplaced();
  return m;
}

}  // namespace fi
