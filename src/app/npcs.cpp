#include "app/npcs.h"
#include <shellapi.h>
#include <shlobj.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace fi {

namespace {

constexpr int kWalkFrames = 16, kBusyFrames = 12;
constexpr float kBakeSpeed = 1.4f;
constexpr double kScanMs = 4000;
constexpr double kActiveS = 30 * 60;  // a Claude Code session untouched this long has gone home

uint32_t colour_of(const std::string& kind) {
  if (kind == "code") return 0x6FD3FF;
  if (kind == "build") return 0xFF9F6F;
  if (kind == "research") return 0x7FE0A0;
  if (kind == "writing") return 0xFFD36F;
  if (kind == "design") return 0xFF7FB8;
  if (kind == "music") return 0xC08CFF;
  if (kind == "finance") return 0x5FE0B0;
  if (kind == "game") return 0xFF6F6F;
  if (kind == "claude") return 0xD97757;
  return 0xB0B0C8;
}

uint32_t tag_colour(const Npc& n) {
  if (!n.task.accent.empty()) {
    try {
      return uint32_t(std::stoul(n.task.accent.substr(1), nullptr, 16)) & 0xFFFFFF;
    } catch (...) {
    }
  }
  if (n.task.background) return n.task.owner == "tfc" ? 0x8FD16F : colour_of("claude");
  return colour_of(n.task.kind);
}

uint64_t stamp_of(const FILETIME& f) { return (uint64_t(f.dwHighDateTime) << 32) | f.dwLowDateTime; }

// The first and last `n` bytes of a file another program may be writing (shared, so it isn't held up).
bool read_ends(const std::wstring& path, size_t n, std::string& head, std::string& tail, uint64_t& size) {
  HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                         nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  LARGE_INTEGER sz{};
  GetFileSizeEx(h, &sz);
  size = uint64_t(sz.QuadPart);
  auto read_at = [&](uint64_t at, size_t len, std::string& out) {
    out.assign(len, '\0');
    LARGE_INTEGER p;
    p.QuadPart = LONGLONG(at);
    SetFilePointerEx(h, p, nullptr, FILE_BEGIN);
    DWORD got = 0;
    ReadFile(h, out.data(), DWORD(len), &got, nullptr);
    out.resize(got);
  };
  read_at(0, size_t(std::min<uint64_t>(size, n)), head);
  if (size <= n) tail = head;
  else read_at(size - n, n, tail);
  CloseHandle(h);
  // Cut a tail that starts mid-line back to its first whole line.
  if (size > n) {
    size_t nl = tail.find('\n');
    tail = nl == std::string::npos ? std::string() : tail.substr(nl + 1);
  }
  return true;
}

std::wstring user_dir() {
  wchar_t* p = nullptr;
  std::wstring out;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Profile, 0, nullptr, &p))) out = p;
  CoTaskMemFree(p);
  return out;
}

}  // namespace

// --- bodies ---

bool Npcs::load(const BodyModel& model, Renderer& renderer) {
  if (model.vertices.empty()) return false;
  Body b;
  b.set_model(model);
  std::vector<std::vector<SceneVertex>> frames;
  BodyPose p;
  p.first_person = false;
  // Walking: warmed up to its pace, then one whole cycle (two steps).
  p.speed = kBakeSpeed;
  p.dt = 1.0f / 30;
  for (int i = 0; i < 60; ++i) b.update(p);
  float step = std::clamp(0.45f + 0.18f * kBakeSpeed, 0.45f, 1.3f);
  float rate = kPi * kBakeSpeed / step;  // radians a second
  walk_step_rate_ = kPi / step;          // radians a metre
  p.dt = (2 * kPi / kWalkFrames) / rate;
  for (int i = 0; i < kWalkFrames; ++i) {
    frames.push_back(b.vertices());
    b.update(p);
  }
  walk_frames_ = kWalkFrames;
  // Standing still: settle, then a frame of it.
  p.speed = 0;
  p.dt = 1.0f / 30;
  for (int i = 0; i < 90; ++i) b.update(p);
  idle_frame_ = int(frames.size());
  frames.push_back(b.vertices());
  head_height_ = b.bone_at("head").y;
  if (head_height_ < 0.8f || head_height_ > 2.5f) head_height_ = 1.6f;
  // At work: one cycle of the hands tapping (9 radians a second).
  p.busy = 1;
  for (int i = 0; i < 30; ++i) b.update(p);
  p.dt = (2 * kPi / 9.0f) / kBusyFrames;
  busy_frames_ = kBusyFrames;
  for (int i = 0; i < kBusyFrames; ++i) {
    b.update(p);
    frames.push_back(b.vertices());
  }
  std::vector<std::array<float, 4>> colours;
  std::vector<std::pair<uint32_t, uint32_t>> ranges;
  for (auto& bt : model.batches) {
    colours.push_back({bt.rgba[0], bt.rgba[1], bt.rgba[2], bt.rgba[3]});
    ranges.push_back({bt.first, bt.count});
  }
  renderer.set_crowd(model.indices, colours, ranges, frames);
  loaded_ = renderer.crowd_frames() == int(frames.size());
  if (log) {
    char line[160];
    std::snprintf(line, sizeof line, "npcs: %zu frames posed, head at %.2f m", frames.size(), head_height_);
    log(line);
  }
  return loaded_;
}

// --- where they can walk, and where they work ---

Npcs::~Npcs() {
  if (builder_.joinable()) builder_.join();
}

void Npcs::set_map(const Scene& scene, const Collider& collider, float desk_floor_y) {
  desk_floor_ = desk_floor_y;
  if (builder_.joinable()) builder_.join();  // a build for the last map: let it finish, then drop it
  built_ = false;
  nav_ready_ = false;
  // Lit signs near the desk, on its level, with a floor under them: the city's own landmarks.
  sign_spots_.clear();
  struct Cand {
    Vec3 at;
    float d;
  };
  std::vector<Cand> cands;
  for (auto& l : scene.lights) {
    float y;
    if (collider.empty() || !collider.ground(l.pos.x, l.pos.z, l.pos.y + 0.3f, 8, y)) continue;
    if (std::fabs(y - desk_floor_y) > 3.5f) continue;
    float d = std::hypot(l.pos.x, l.pos.z);
    if (d < 5 || d > 40) continue;
    cands.push_back({{l.pos.x, y, l.pos.z}, d});
  }
  std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.d < b.d; });
  for (auto& c : cands) sign_spots_.push_back(c.at);

  // The walkable floor, worked out on a thread (a second or so for the city): from the desk outward.
  auto grid = std::make_unique<NavGrid>();
  NavGrid* g = grid.get();
  building_ = std::move(grid);
  Vec3 desk{0, desk_floor_y, 0};
  if (collider.empty()) {
    float x0 = -12, x1 = 12, z0 = -12, z1 = 12;
    if (scene.walk_max_x > scene.walk_min_x) x0 = scene.walk_min_x, x1 = scene.walk_max_x, z0 = scene.walk_min_z, z1 = scene.walk_max_z;
    g->build_flat(x0, x1, z0, z1, desk_floor_y, 0.5f);
    built_ = true;
    return;
  }
  auto map = std::make_shared<Collider>(collider);
  builder_ = std::thread([this, g, map, desk] {
    g->build(desk, 45.0f, 0.5f,
             [&](float x, float z, float top, float depth, float& y) { return map->ground(x, z, top, depth, y); },
             [&](Vec3 a, Vec3 b, float r) { return map->blocked(a, b, r); });
    built_ = true;
  });
}

void Npcs::poll_nav() {
  if (nav_ready_ || !built_) return;
  if (builder_.joinable()) builder_.join();
  nav_ = std::move(*building_);
  building_.reset();
  nav_ready_ = true;
  crowd_.set_nav(&nav_);
  make_up_spots();
  read_spots();
  crowd_.reaim(Vec3{0, desk_floor_, 0});
  if (log) {
    int mine = 0;
    for (auto& s : crowd_.spots) mine += s.mine;
    char line[200];
    std::snprintf(line, sizeof line, "npcs: %zu m2 of floor to walk; %zu workspots (%d yours)",
                  nav_.reachable() / 4, crowd_.spots.size(), mine);
    log(line);
  }
}

// Workspots of their own when Milk hasn't made any: the lit signs nearest the desk that people can reach, each
// 6 m from the others; then a ring round the desk; and an entrance about 18 m off.
void Npcs::make_up_spots() {
  std::vector<Vec3> picked;
  auto reach = [&](Vec3 p, Vec3& out) { return nav_.nearest(p, out, 2.5f); };
  for (float apart : {6.0f, 4.0f, 2.5f})
    for (auto& c : sign_spots_) {
      if (picked.size() >= 9) break;
      Vec3 at;
      if (!reach(c, at)) continue;
      bool ok = std::none_of(picked.begin(), picked.end(), [&](Vec3 p) { return std::hypot(p.x - at.x, p.z - at.z) < apart; });
      if (ok) picked.push_back(at);
    }
  for (int k = 0; picked.size() < 9 && k < 64; ++k) {
    float a = float(k) * 2.39996f, r = 4.0f + float(k % 4) * 2.0f;
    Vec3 at;
    if (!reach({std::sin(a) * r, desk_floor_, -std::cos(a) * r}, at)) continue;
    bool ok = std::none_of(picked.begin(), picked.end(), [&](Vec3 p) { return std::hypot(p.x - at.x, p.z - at.z) < 1.5f; });
    if (ok) picked.push_back(at);
  }
  static const char* order[] = {"code", "build", "research", "writing", "chat", "design", "game", "music", "finance"};
  crowd_.spots.clear();
  for (size_t i = 0; i < picked.size() && i < 9; ++i) crowd_.spots.push_back({order[i], picked[i], spot_label(order[i])});
  Vec3 door;
  if (nav_.spot_away({0, desk_floor_, 0}, 18.0f, door)) crowd_.spots.push_back({"entrance", door, spot_label("entrance")});
}

// spots.txt: Milk's workspots, "kind x y z radius" a line (metres round the desk).
void Npcs::read_spots() {
  if (dir_.empty()) return;
  std::ifstream f(dir_ + L"\\spots.txt");
  if (!f) return;
  std::string line;
  while (std::getline(f, line)) {
    std::istringstream ss(line);
    Spot s;
    if (!(ss >> s.kind >> s.at.x >> s.at.y >> s.at.z) || s.kind.empty() || s.kind[0] == '#') continue;
    if (!(ss >> s.radius)) s.radius = 1.5f;
    s.radius = std::clamp(s.radius, 0.5f, 8.0f);
    s.label = spot_label(s.kind);
    s.mine = true;
    if (s.kind == "entrance")  // one entrance: hers replaces the made-up one
      crowd_.spots.erase(std::remove_if(crowd_.spots.begin(), crowd_.spots.end(), [](const Spot& o) { return o.kind == "entrance"; }),
                         crowd_.spots.end());
    crowd_.spots.push_back(s);
  }
}

void Npcs::save_spots() {
  if (dir_.empty()) return;
  std::ofstream f(dir_ + L"\\spots.txt", std::ios::trunc);
  f << "# Milk's workspots: kind x y z radius (metres round the desk). kind: a kind of work, any, or entrance.\n";
  for (auto& s : crowd_.spots) {
    if (!s.mine) continue;
    char line[160];
    std::snprintf(line, sizeof line, "%s %.2f %.2f %.2f %.1f\n", s.kind.c_str(), s.at.x, s.at.y, s.at.z, s.radius);
    f << line;
  }
}

bool Npcs::floor_hit(const Ray& ray, Vec3& at) const { return nav_ready_ && nav_.ray_hit(ray, at); }

void Npcs::add_workspot(const std::string& kind, Vec3 at, float radius, Vec3 milk) {
  Vec3 on;
  if (nav_ready_ && nav_.nearest(at, on, 3.0f)) at = on;
  if (kind == "entrance")
    crowd_.spots.erase(std::remove_if(crowd_.spots.begin(), crowd_.spots.end(), [](const Spot& o) { return o.kind == "entrance"; }),
                       crowd_.spots.end());
  crowd_.spots.push_back({kind, at, spot_label(kind), std::clamp(radius, 0.5f, 8.0f), true});
  save_spots();
  crowd_.reaim(milk);
  spots_shown_until_ = last_ms_ + 20000;
  if (log) log(("npcs: a workspot for " + kind + " made").c_str());
}

bool Npcs::remove_workspot(Vec3 where, Vec3 milk) {
  int best = -1;
  float bd = 4.0f;
  for (int i = 0; i < (int)crowd_.spots.size(); ++i) {
    const Spot& s = crowd_.spots[i];
    float d = std::hypot(s.at.x - where.x, s.at.z - where.z);
    if (s.mine && d < bd) bd = d, best = i;
  }
  if (best < 0) return false;
  std::string kind = crowd_.spots[best].kind;
  crowd_.spots.erase(crowd_.spots.begin() + best);
  if (kind == "entrance") {  // the made-up one again
    Vec3 door;
    if (nav_ready_ && nav_.spot_away({0, desk_floor_, 0}, 18.0f, door)) crowd_.spots.push_back({"entrance", door, spot_label("entrance")});
  }
  save_spots();
  crowd_.reaim(milk);
  spots_shown_until_ = last_ms_ + 20000;
  return true;
}

// --- the feed ---

bool Npcs::handle(const AgentRequest& req, double now, Vec3 milk, AgentReply& reply) {
  if (req.path == "/spot" || req.path == "/unspot") {
    if (req.method != "POST") {
      reply = {405, "application/json", "{\"error\": \"POST " + req.path + "\"}"};
      return true;
    }
    if (!nav_ready_) {
      reply = {503, "application/json", "{\"error\": \"the city's floor is still being worked out; try again\"}"};
      return true;
    }
    if (req.path == "/unspot") {
      bool ok = remove_workspot(milk, milk);
      reply = {ok ? 200 : 404, "application/json", ok ? "{\"ok\": true}" : "{\"error\": \"none of Milk's workspots near her\"}"};
      return true;
    }
    json::Value v;
    bool parsed = json::parse(req.body.empty() ? "{}" : req.body, v);
    std::string kind = parsed ? v.str("kind", "any") : "";
    auto& ks = task_kinds();
    if ((std::find(ks.begin(), ks.end(), kind) == ks.end() && kind != "any" && kind != "entrance") || kind == "claude") {
      reply = {400, "application/json",
               "{\"error\": \"kind: any, entrance, or one of code, build, research, writing, design, music, finance, game, chat\"}"};
      return true;
    }
    add_workspot(kind, milk, float(v.num("radius", 1.5)), milk);
    reply = {200, "application/json", "{\"ok\": true, \"kind\": " + json::quote(kind) + "}"};
    return true;
  }
  if (req.path == "/npcs" && req.method == "GET") {  // who's where, doing what (for agents, and for looking)
    std::string body = "{\"npcs\": [";
    const char* modes[] = {"going", "working", "idle", "coming", "leaving", "visiting"};
    for (size_t i = 0; i < crowd_.npcs.size(); ++i) {
      const Npc& n = crowd_.npcs[i];
      char at[160];
      std::snprintf(at, sizeof at, ", \"mode\": \"%s\", \"at\": [%.1f, %.1f, %.1f], \"to\": [%.1f, %.1f, %.1f]",
                    modes[int(n.mode)], n.feet.x, n.feet.y, n.feet.z, n.goal.x, n.goal.y, n.goal.z);
      body += (i ? ", " : "") + task_json(n.task).insert(task_json(n.task).size() - 1, at);
    }
    body += "], \"spots\": [";
    for (size_t i = 0; i < crowd_.spots.size(); ++i) {
      char at[160];
      std::snprintf(at, sizeof at, "%s{\"kind\": \"%s\", \"at\": [%.1f, %.1f, %.1f], \"radius\": %.1f, \"mine\": %s}",
                    i ? ", " : "", crowd_.spots[i].kind.c_str(), crowd_.spots[i].at.x, crowd_.spots[i].at.y,
                    crowd_.spots[i].at.z, crowd_.spots[i].radius, crowd_.spots[i].mine ? "true" : "false");
      body += at;
    }
    reply = {200, "application/json", body + "]}"};
    return true;
  }
  if (!board_.handles(req)) return false;
  reply = board_.handle(req, now);
  return true;
}

void Npcs::scan_claude_code(double now) {
  std::wstring root = user_dir();
  if (root.empty()) return;
  root += L"\\.claude\\projects";
  FILETIME ft_now;
  GetSystemTimeAsFileTime(&ft_now);
  uint64_t now_stamp = stamp_of(ft_now);
  std::map<std::wstring, Seen> keep;
  WIN32_FIND_DATAW d;
  HANDLE dirs = FindFirstFileW((root + L"\\*").c_str(), &d);
  if (dirs == INVALID_HANDLE_VALUE) return;
  do {
    if (!(d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || d.cFileName[0] == L'.') continue;
    // A project's folder changes when a session in it writes a new file; its files show when they changed.
    std::wstring dir = root + L"\\" + d.cFileName;
    WIN32_FIND_DATAW f;
    HANDLE files = FindFirstFileW((dir + L"\\*.jsonl").c_str(), &f);
    if (files == INVALID_HANDLE_VALUE) continue;
    do {
      uint64_t st = stamp_of(f.ftLastWriteTime);
      double quiet = now_stamp > st ? double(now_stamp - st) / 1e7 : 0;
      if (quiet > kActiveS) continue;
      std::wstring path = dir + L"\\" + f.cFileName;
      uint64_t size = (uint64_t(f.nFileSizeHigh) << 32) | f.nFileSizeLow;
      Seen s;
      auto it = transcripts_.find(path);
      if (it != transcripts_.end() && it->second.stamp == st && it->second.size == size) {
        s = it->second;
        // Unchanged, but time tells: a tool call with no answer for a while waits on Milk; a quiet turn is over.
        if (s.ok) {
          std::string head, tail;
          uint64_t sz;
          if (quiet > 20 && read_ends(path, 96 * 1024, head, tail, sz)) {
            s.ok = summarize_transcript(head, tail, quiet, s.task);
            s.task.open = "claude://";
          }
        }
      } else {
        std::string head, tail;
        s.stamp = st;
        s.size = size;
        s.ok = read_ends(path, 96 * 1024, head, tail, s.size) && summarize_transcript(head, tail, quiet, s.task);
        if (s.ok) s.task.open = "claude://";
      }
      if (s.ok) s.task.seen_ms = now - quiet * 1000;
      keep[path] = s;
    } while (FindNextFileW(files, &f));
    FindClose(files);
  } while (FindNextFileW(dirs, &d));
  FindClose(dirs);
  transcripts_ = std::move(keep);
  local_.clear();
  for (auto& [path, s] : transcripts_)
    if (s.ok) local_.push_back(s.task);
  // Two sessions in one folder: told apart by the start of their ids.
  for (auto& a : local_) {
    int same = 0;
    for (auto& b : local_) same += a.name == b.name;
    if (same > 1) a.name += " " + a.id.substr(3, 4);
  }
}

void Npcs::read_tasks_file(double now) {
  if (dir_.empty()) return;
  std::wstring path = dir_ + L"\\tasks.json";
  WIN32_FILE_ATTRIBUTE_DATA a;
  if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a)) {
    if (file_stamp_) board_.from_file.clear(), file_stamp_ = 0;
    return;
  }
  uint64_t st = stamp_of(a.ftLastWriteTime);
  if (st == file_stamp_) {
    for (auto& t : board_.from_file) t.seen_ms = now;  // still there, still true
    return;
  }
  file_stamp_ = st;
  std::ifstream f(path, std::ios::binary);
  std::stringstream ss;
  ss << f.rdbuf();
  if (!board_.read_file(ss.str(), now) && log) log("npcs: tasks.json isn't {\"tasks\": [...]}");
}

void Npcs::gather(double now, const std::vector<Agent>& agents, Vec3 milk) {
  if (now - last_scan_ < kScanMs) return;
  last_scan_ = now;
  scan_claude_code(now);
  read_tasks_file(now);
  read_crew_file(now);
  board_.tick(now);
  auto lower = [](std::string t) {
    for (char& c : t) c = char(std::tolower((unsigned char)c));
    return t;
  };
  auto crew_member = [&](const std::string& name) {
    return std::any_of(crew_.begin(), crew_.end(), [&](const TaskInfo& c) { return lower(c.name) == lower(name); });
  };
  std::vector<TaskInfo> all = local_;
  auto more = board_.all();
  for (auto& t : more)
    if (!crew_member(t.name)) all.push_back(t);  // a crew agent's own report: they're about already, by name
  // Agents in the room who haven't reported a task of their own: their presence is their task.
  for (auto& a : agents) {
    bool has_own = std::any_of(more.begin(), more.end(), [&](const TaskInfo& t) { return t.name == a.name; });
    if (has_own || crew_member(a.name)) continue;
    TaskInfo t;
    t.id = "agent:" + a.name;
    t.name = a.name;
    t.state = a.state;
    t.title = a.says.empty() ? a.state : a.says;
    t.says = a.says;
    t.source = "agent";
    t.seen_ms = a.seen_at;
    t.kind = kind_of(a.says + " " + a.state);
    all.push_back(t);
  }
  // Everything so far is work under Claude or under the TFC pack: background bots.
  int tfc_working = 0, tfc_all = 0;
  for (auto& t : all) {
    t.background = true;
    t.owner = is_tfc(t) ? "tfc" : "claude";
    if (t.owner == "tfc" && !done_state(t.state)) {
      ++tfc_all;
      tfc_working += t.state != "idle" && !waiting_state(t.state);
    }
  }
  // The named: TFC, and the Switchboard's crew (Claude itself the crowd keeps).
  TaskInfo tfc;
  tfc.id = "tfc";
  tfc.name = "TFC";
  tfc.look = "tfc";
  tfc.kind = "game";
  tfc.source = "tfc";
  tfc.state = tfc_working ? "working" : "idle";
  tfc.title = tfc_all ? std::to_string(tfc_all) + (tfc_all == 1 ? " TFC task underway" : " TFC tasks underway")
                      : "The TFC pack: nothing underway";
  tfc.says = tfc.title;
  tfc.seen_ms = now;
  all.push_back(tfc);
  all.insert(all.end(), crew_.begin(), crew_.end());
  // Their looks: posed when new or changed; their extras for the walk.
  std::vector<std::string> wanted{"claude"};
  for (auto& t : all)
    if (!t.background && !t.look.empty()) wanted.push_back(t.look);
  looks_.want(wanted, now);
  crowd_.extras = looks_.extras();
  for (auto& t : all)
    if (auto it = crowd_.extras.find(t.look); !t.look.empty() && it != crowd_.extras.end()) {
      if (!it->second.accent.empty()) t.accent = it->second.accent;
      t.motto = it->second.motto;
    }
  crowd_.sync(all, milk);
}

// The Switchboard's crew: crew.json, kept by the Switchboard (see core/tasks.h). Read again when it changes; an
// agent there long untouched is shown idle.
void Npcs::read_crew_file(double now) {
  if (dir_.empty()) return;
  std::wstring path = dir_ + L"\\crew.json";
  WIN32_FILE_ATTRIBUTE_DATA a;
  if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a)) {
    crew_.clear(), crew_stamp_ = 0;
    return;
  }
  uint64_t st = stamp_of(a.ftLastWriteTime);
  FILETIME ft_now;
  GetSystemTimeAsFileTime(&ft_now);
  double age_s = stamp_of(ft_now) > st ? double(stamp_of(ft_now) - st) / 1e7 : 0;
  if (st != crew_stamp_) {
    crew_stamp_ = st;
    std::ifstream f(path, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    std::vector<TaskInfo> got;
    if (read_crew(ss.str(), now, got)) {
      crew_ = std::move(got);
      if (log) log(("npcs: the Switchboard's crew, " + std::to_string(crew_.size()) + " about").c_str());
    } else if (log) {
      log("npcs: crew.json isn't {\"agents\": [...]}");
    }
  }
  for (auto& t : crew_) {
    t.seen_ms = now;  // there while the file is
    if (age_s > 15 * 60 && !waiting_state(t.state)) t.state = "idle";  // the Switchboard's not keeping it now
  }
}

// --- each frame ---

void Npcs::frame(double now, Vec3 milk, Vec3 eye, const std::vector<Agent>& agents, Renderer& renderer,
                 Cards& cards, std::vector<Panel>& extras, std::vector<ID3D11ShaderResourceView*>& pictures,
                 std::vector<Beam>& beams) {
  if (!loaded_) return;
  float dt = last_ms_ > 0 ? float(std::min(100.0, now - last_ms_) / 1000.0) : 0.0f;
  last_ms_ = now;
  poll_nav();
  if (!nav_ready_) return;  // nobody walks till they know where the floor is
  if (now - last_scan_ >= kScanMs) gather(now, agents, milk);
  looks_.poll(renderer);
  crowd_.step(dt, milk);
  workspot_marks(eye, cards, extras, pictures, beams);

  std::vector<Renderer::CrowdMember> members;
  for (auto& n : crowd_.npcs) {
    const NpcLooks::Body* own = n.task.look.empty() ? nullptr : looks_.body(n.task.look);
    int walk = own ? own->walk : walk_frames_, idle = own ? own->idle : idle_frame_, busy = own ? own->busy : busy_frames_;
    float rate = own ? own->rate : walk_step_rate_;
    float& ph = phase_[n.task.id];
    ph = std::fmod(ph + n.speed * dt * rate, 2 * kPi);
    Renderer::CrowdMember m;
    m.body = own ? own->slot : 0;
    if (n.speed > 0.25f) m.frame = int(ph / (2 * kPi) * float(walk)) % walk;
    else if (n.busy > 0.5f) {
      double per = own ? 1.4 : 2 * kPi / 9.0;  // its own: a glance now and then; the plain body: tapping
      m.frame = idle + 1 + int(std::fmod(now / 1000.0 / per, 1.0) * busy + float(n.seed % 5)) % busy;
    } else m.frame = idle;
    m.feet = n.feet;
    m.yaw = n.yaw;
    uint32_t c = tag_colour(n);
    m.tint[0] = float((c >> 16) & 255) / 255, m.tint[1] = float((c >> 8) & 255) / 255, m.tint[2] = float(c & 255) / 255;
    m.tint_mix = own ? 0.0f : n.claude ? 0.55f : 0.35f;
    if (n.task.id == hovered_ || n.task.id == selected_) m.tint_mix += own ? 0.15f : 0.25f;
    m.fade = n.fade;
    members.push_back(m);
    // A named one's accent: a soft ring under its feet.
    if (!n.task.background && !n.task.accent.empty() && n.fade > 0.3f && std::hypot(n.feet.x - eye.x, n.feet.z - eye.z) < 25) {
      for (int k = 0; k < 16; ++k) {
        float a0 = float(k) / 16 * 2 * kPi, a1 = float(k + 1) / 16 * 2 * kPi;
        Beam b;
        b.from = n.feet + Vec3{std::sin(a0) * 0.45f, 0.02f, -std::cos(a0) * 0.45f};
        b.to = n.feet + Vec3{std::sin(a1) * 0.45f, 0.02f, -std::cos(a1) * 0.45f};
        b.width = 0.03f;
        b.rgba[0] = m.tint[0], b.rgba[1] = m.tint[1], b.rgba[2] = m.tint[2], b.rgba[3] = 0.6f * n.fade;
        beams.push_back(b);
      }
    }
  }
  renderer.set_crowd_members(std::move(members));
  for (auto it = phase_.begin(); it != phase_.end();)
    it = crowd_.find(it->first) < 0 ? phase_.erase(it) : std::next(it);
  if (!selected_.empty() && crowd_.find(selected_) < 0) selected_.clear();

  // Their tags: over their heads, turned to Milk; nearer ones (and Claude, and the one picked) only. A background
  // bot's only when you point at it, pick it, or it waits on you.
  for (auto& n : crowd_.npcs) {
    if (n.fade < 0.3f) continue;
    const NpcLooks::Body* own = n.task.look.empty() ? nullptr : looks_.body(n.task.look);
    Vec3 top = n.feet + Vec3{0, (own ? own->head : head_height_) + 0.3f, 0};
    float d = std::hypot(top.x - eye.x, top.z - eye.z);
    bool picked = n.task.id == selected_;
    bool waits = waiting_state(n.task.state);
    if (d > 35 && !picked && !n.claude) continue;
    if (n.task.background && !picked && !waits && n.task.id != hovered_) continue;
    if (d < 0.6f) continue;  // standing in it
    uint32_t colour = waits ? 0xFF5A3C : tag_colour(n);
    std::string head = n.task.name + (n.task.state.empty() ? "" : ", " + n.task.state);
    std::string body;
    if (picked) {
      body = n.task.title;
      if (!n.task.says.empty() && n.task.says != n.task.title) body += "\n" + n.task.says;
      if (!n.task.where.empty()) body += "\nin " + n.task.where;
      if (!n.task.motto.empty()) body += "\n\"" + n.task.motto + "\"";
      if (n.task.background) body += std::string("\n(a task under ") + (n.task.owner == "tfc" ? "TFC)" : "Claude)");
      if (const Spot* sp = crowd_.spot_of(n); sp && !n.claude) body += std::string("\nat ") + sp->label;
      if (!n.task.open.empty() || n.claude) body += "\n(click again to open it)";
    } else {
      body = n.claude ? n.task.title : (n.task.says.empty() ? n.task.title : n.task.says);
      if (body.size() > 90) body = body.substr(0, 87) + "...";
    }
    Panel c;
    c.exe = "npc";
    c.width = std::clamp(0.26f + d * 0.03f, 0.26f, 1.4f) * (picked ? 1.6f : 1.0f);
    auto* pic = cards.get(widen(head), widen(body), colour, c.aspect);
    c.anchor = eye;
    c.yaw = std::atan2(top.x - eye.x, -(top.z - eye.z));
    c.distance = std::max(0.5f, d);
    c.height = top.y - eye.y + c.panel_height() / 2;
    extras.push_back(c);
    pictures.push_back(pic);
  }
}

// Workspots shown: a ring on the floor round each, and a small sign in its middle. While "Show workspots" is on,
// and for a while after one changes.
void Npcs::workspot_marks(Vec3 eye, Cards& cards, std::vector<Panel>& extras,
                          std::vector<ID3D11ShaderResourceView*>& pictures, std::vector<Beam>& beams) {
  if (!show_spots_ && last_ms_ > spots_shown_until_) return;
  for (auto& s : crowd_.spots) {
    float d = std::hypot(s.at.x - eye.x, s.at.z - eye.z);
    if (d > 45) continue;
    uint32_t c = s.kind == "entrance" ? 0xFFFFFF : s.kind == "any" ? 0xD97757 : colour_of(s.kind);
    float rgb[3] = {float((c >> 16) & 255) / 255, float((c >> 8) & 255) / 255, float(c & 255) / 255};
    const int segs = 28;
    for (int k = 0; k < segs; ++k) {
      float a0 = float(k) / segs * 2 * kPi, a1 = float(k + 1) / segs * 2 * kPi;
      Beam b;
      b.from = s.at + Vec3{std::sin(a0) * s.radius, 0.03f, -std::cos(a0) * s.radius};
      b.to = s.at + Vec3{std::sin(a1) * s.radius, 0.03f, -std::cos(a1) * s.radius};
      b.width = 0.025f;
      b.rgba[0] = rgb[0], b.rgba[1] = rgb[1], b.rgba[2] = rgb[2], b.rgba[3] = s.mine ? 0.9f : 0.35f;
      beams.push_back(b);
    }
    Panel p;
    p.exe = "workspot";
    p.width = std::clamp(0.3f + d * 0.02f, 0.3f, 1.0f);
    std::string title = s.kind == "entrance" ? "The entrance" : s.kind == "any" ? "A workspot for anyone" : "A workspot: " + s.kind;
    std::string body = s.mine ? std::string(s.label) : std::string(s.label) + " (made up; make your own to replace it)";
    auto* pic = cards.get(widen(title), widen(body), c, p.aspect);
    Vec3 top = s.at + Vec3{0, 1.0f, 0};
    p.anchor = eye;
    p.yaw = std::atan2(top.x - eye.x, -(top.z - eye.z));
    p.distance = std::max(0.5f, d);
    p.height = top.y - eye.y;
    extras.push_back(p);
    pictures.push_back(pic);
  }
}

bool Npcs::click(const Ray& ray) {
  if (!loaded_) return false;
  float t;
  int i = crowd_.pick(ray, t);
  if (i < 0) {
    selected_.clear();
    return false;
  }
  const Npc& n = crowd_.npcs[i];
  if (selected_ == n.task.id) open_task(n);
  else selected_ = n.task.id;
  return true;
}

void Npcs::hover(const Ray* ray) {
  hovered_.clear();
  if (!ray || !loaded_) return;
  float t;
  int i = crowd_.pick(*ray, t);
  if (i >= 0) hovered_ = crowd_.npcs[i].task.id;
}

void Npcs::open_task(const Npc& n) {
  std::string link = n.task.open;
  if (link.empty() && (n.claude || n.task.source == "claude-code")) link = "claude://";
  if (link.empty()) return;
  if (log) log(("npcs: opening " + n.task.name + ": " + link).c_str());
  ShellExecuteW(nullptr, L"open", widen(link).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

}  // namespace fi
