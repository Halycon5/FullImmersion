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

// --- where they work ---

void Npcs::place_spots(const Scene& scene, const std::function<bool(float, float, float, float&)>& ground,
                       float desk_floor_y) {
  desk_floor_ = desk_floor_y;
  // Lit signs near the desk, on the same level, with a floor under them: the city's own landmarks.
  struct Cand {
    Vec3 at;
    float d;
  };
  std::vector<Cand> cands;
  for (auto& l : scene.lights) {
    float y;
    if (!ground(l.pos.x, l.pos.z, l.pos.y + 0.3f, y)) continue;
    if (std::fabs(y - desk_floor_y) > 3.5f) continue;
    float d = std::hypot(l.pos.x, l.pos.z);
    if (d < 5 || d > 40) continue;
    cands.push_back({{l.pos.x, y, l.pos.z}, d});
  }
  std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.d < b.d; });
  // The nearest first, each at least 6 m from the others.
  std::vector<Vec3> picked;
  for (float apart : {6.0f, 4.0f, 2.5f}) {
    for (auto& c : cands) {
      if (picked.size() >= 9) break;
      bool ok = true;
      for (auto& p : picked)
        if (std::hypot(p.x - c.at.x, p.z - c.at.z) < apart) ok = false;
      if (ok) picked.push_back(c.at);
    }
  }
  // Not enough signs (the apartment, the plain grid): a ring round the desk, kept on the floor.
  for (int k = 0; picked.size() < 9 && k < 64; ++k) {
    float a = float(k) * 2.39996f, r = 4.0f + float(k % 4) * 2.0f;
    Vec3 at{std::sin(a) * r, desk_floor_y, -std::cos(a) * r};
    float y;
    if (ground(at.x, at.z, desk_floor_y + 1.0f, y)) at.y = y;
    if (scene.walk_max_x > scene.walk_min_x) scene.clamp_to_floor(at);
    bool ok = true;
    for (auto& p : picked)
      if (std::hypot(p.x - at.x, p.z - at.z) < 1.5f) ok = false;
    if (ok) picked.push_back(at);
  }
  static const char* order[] = {"code", "build", "research", "writing", "chat", "design", "game", "music", "finance"};
  auto_spots_.clear();
  for (size_t i = 0; i < picked.size() && i < 9; ++i) auto_spots_.push_back({order[i], picked[i], spot_label(order[i])});
  crowd_.spots = auto_spots_;
  int mine = read_spots() ? 1 : 0;
  if (log) {
    char line[200];
    std::snprintf(line, sizeof line, "npcs: %zu places for work (%zu from signs)%s", crowd_.spots.size(),
                  std::min<size_t>(9, cands.size()), mine ? ", some of them yours (spots.txt)" : "");
    log(line);
  }
}

// spots.txt: "kind x y z" a line, round the desk (the room's coordinates). Replaces the made-up one of that kind.
bool Npcs::read_spots() {
  if (dir_.empty()) return false;
  std::ifstream f(dir_ + L"\\spots.txt");
  if (!f) return false;
  std::string line;
  bool any = false;
  while (std::getline(f, line)) {
    std::istringstream ss(line);
    Spot s;
    if (!(ss >> s.kind >> s.at.x >> s.at.y >> s.at.z) || s.kind[0] == '#') continue;
    s.label = spot_label(s.kind);
    auto it = std::find_if(crowd_.spots.begin(), crowd_.spots.end(), [&](const Spot& o) { return o.kind == s.kind; });
    if (it != crowd_.spots.end()) *it = s;
    else crowd_.spots.push_back(s);
    any = true;
  }
  return any;
}

void Npcs::save_spots() {
  if (dir_.empty()) return;
  std::ofstream f(dir_ + L"\\spots.txt", std::ios::trunc);
  f << "# Where each kind of work goes: kind x y z (metres round the desk). POST /spot {kind} sets one.\n";
  for (auto& s : crowd_.spots) {
    bool made_up = std::any_of(auto_spots_.begin(), auto_spots_.end(), [&](const Spot& a) {
      return a.kind == s.kind && a.at.x == s.at.x && a.at.z == s.at.z;
    });
    if (made_up) continue;
    char line[160];
    std::snprintf(line, sizeof line, "%s %.2f %.2f %.2f\n", s.kind.c_str(), s.at.x, s.at.y, s.at.z);
    f << line;
  }
}

// --- the feed ---

bool Npcs::handle(const AgentRequest& req, double now, Vec3 milk, AgentReply& reply) {
  if (req.path == "/spot") {
    if (req.method != "POST") {
      reply = {405, "application/json", "{\"error\": \"POST /spot\"}"};
      return true;
    }
    json::Value v;
    std::string kind = json::parse(req.body.empty() ? "{}" : req.body, v) ? v.str("kind") : "";
    auto& ks = task_kinds();
    if (std::find(ks.begin(), ks.end(), kind) == ks.end() || kind == "claude") {
      reply = {400, "application/json",
               "{\"error\": \"kind: one of code, build, research, writing, design, music, finance, game, chat\"}"};
      return true;
    }
    Spot s{kind, milk, spot_label(kind)};
    auto it = std::find_if(crowd_.spots.begin(), crowd_.spots.end(), [&](const Spot& o) { return o.kind == kind; });
    if (it != crowd_.spots.end()) *it = s;
    else crowd_.spots.push_back(s);
    save_spots();
    crowd_.reaim(milk);  // those working there go to the new place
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
      std::snprintf(at, sizeof at, "%s{\"kind\": \"%s\", \"at\": [%.1f, %.1f, %.1f]}", i ? ", " : "",
                    crowd_.spots[i].kind.c_str(), crowd_.spots[i].at.x, crowd_.spots[i].at.y, crowd_.spots[i].at.z);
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
  board_.tick(now);
  std::vector<TaskInfo> all = local_;
  auto more = board_.all();
  all.insert(all.end(), more.begin(), more.end());
  // Agents in the room who haven't reported a task of their own: their presence is their task.
  for (auto& a : agents) {
    bool has_own = std::any_of(more.begin(), more.end(), [&](const TaskInfo& t) { return t.name == a.name; });
    if (has_own) continue;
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
  crowd_.sync(all, milk);
}

// --- each frame ---

void Npcs::frame(double now, Vec3 milk, Vec3 eye, const std::vector<Agent>& agents, const Crowd::WalkFn& walk,
                 Renderer& renderer, Cards& cards, std::vector<Panel>& extras,
                 std::vector<ID3D11ShaderResourceView*>& pictures) {
  if (!loaded_) return;
  float dt = last_ms_ > 0 ? float(std::min(100.0, now - last_ms_) / 1000.0) : 0.0f;
  last_ms_ = now;
  if (now - last_scan_ >= kScanMs) gather(now, agents, milk);
  crowd_.step(dt, milk, walk);

  std::vector<Renderer::CrowdMember> members;
  for (auto& n : crowd_.npcs) {
    float& ph = phase_[n.task.id];
    ph = std::fmod(ph + n.speed * dt * walk_step_rate_, 2 * kPi);
    Renderer::CrowdMember m;
    if (n.speed > 0.25f) m.frame = int(ph / (2 * kPi) * float(walk_frames_)) % walk_frames_;
    else if (n.busy > 0.5f) m.frame = idle_frame_ + 1 + int(std::fmod(now / 1000.0 * 9.0 / (2 * kPi), 1.0) * busy_frames_ + float(n.seed % 5)) % busy_frames_;
    else m.frame = idle_frame_;
    m.feet = n.feet;
    m.yaw = n.yaw;
    uint32_t c = colour_of(n.task.kind);
    m.tint[0] = float((c >> 16) & 255) / 255, m.tint[1] = float((c >> 8) & 255) / 255, m.tint[2] = float(c & 255) / 255;
    m.tint_mix = n.claude ? 0.55f : 0.35f;
    if (n.task.id == hovered_ || n.task.id == selected_) m.tint_mix += 0.25f;
    m.fade = n.fade;
    members.push_back(m);
  }
  renderer.set_crowd_members(std::move(members));
  for (auto it = phase_.begin(); it != phase_.end();)
    it = crowd_.find(it->first) < 0 ? phase_.erase(it) : std::next(it);
  if (!selected_.empty() && crowd_.find(selected_) < 0) selected_.clear();

  // Their tags: over their heads, turned to Milk; nearer ones (and Claude, and the one picked) only.
  for (auto& n : crowd_.npcs) {
    if (n.fade < 0.3f) continue;
    Vec3 top = n.feet + Vec3{0, head_height_ + 0.3f, 0};
    float d = std::hypot(top.x - eye.x, top.z - eye.z);
    bool picked = n.task.id == selected_;
    if (d > 35 && !picked && !n.claude) continue;
    if (d < 0.6f) continue;  // standing in it
    bool waits = waiting_state(n.task.state);
    uint32_t colour = waits ? 0xFF5A3C : colour_of(n.task.kind);
    std::string head = n.task.name + (n.task.state.empty() ? "" : ", " + n.task.state);
    std::string body;
    if (picked) {
      body = n.task.title;
      if (!n.task.says.empty() && n.task.says != n.task.title) body += "\n" + n.task.says;
      if (!n.task.where.empty()) body += "\nin " + n.task.where;
      if (!n.claude) body += std::string("\nat ") + spot_label(n.task.kind);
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
