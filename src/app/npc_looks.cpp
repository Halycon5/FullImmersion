#include "app/npc_looks.h"
#include "common/desktop.h"
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace fi {

namespace {

constexpr int kWalk = 8, kBusy = 2;
constexpr float kPace = 1.3f;
constexpr double kCheckMs = 5000;

std::string avatar_dir(const std::wstring& rz, const std::string& model) {
  std::string dir = narrow(rz) + "\\avatars\\" + model + "\\";
  std::string local = narrow(rz) + "\\local\\avatars\\" + model + "\\";
  if (GetFileAttributesA((dir + "avatar.txt").c_str()) == INVALID_FILE_ATTRIBUTES &&
      GetFileAttributesA((local + "avatar.txt").c_str()) != INVALID_FILE_ATTRIBUTES)
    return local;
  return dir;
}

uint32_t hash_of(const std::string& s) {
  uint32_t h = 2166136261u;
  for (unsigned char c : s) h = (h ^ c) * 16777619u;
  return h ? h : 1;
}

}  // namespace

std::mutex& NpcLooks::rz_lock() {
  static std::mutex m;
  return m;
}

NpcLooks::~NpcLooks() {
  {
    std::lock_guard<std::mutex> l(m_);
    stop_ = true;
  }
  cv_.notify_all();
  if (worker_.joinable()) worker_.join();
}

void NpcLooks::start(const std::wstring& looks_dir, const std::wstring& rz_root) {
  dir_ = looks_dir;
  rz_ = rz_root;
  if (!dir_.empty()) CreateDirectoryW(dir_.c_str(), nullptr);
  if (!rz_.empty() && !worker_.joinable()) worker_ = std::thread([this] { work(); });
}

std::string NpcLooks::file_of(const std::string& look) const { return narrow(dir_) + "\\" + look + ".txt"; }

uint64_t NpcLooks::stamp_of(const std::string& look) const {
  WIN32_FILE_ATTRIBUTE_DATA a;
  if (!GetFileAttributesExW(widen(file_of(look)).c_str(), GetFileExInfoStandard, &a)) return 0;
  return (uint64_t(a.ftLastWriteTime.dwHighDateTime) << 32) | a.ftLastWriteTime.dwLowDateTime;
}

void NpcLooks::want(const std::vector<std::string>& looks, double now) {
  if (rz_.empty() || dir_.empty() || now - checked_ < kCheckMs) return;
  checked_ = now;
  std::vector<std::string> fresh;
  for (auto& look : looks) {
    if (look.empty() || look.find_first_of("\\/:*?\"<>|.") != std::string::npos) continue;
    if (std::find(busy_.begin(), busy_.end(), look) != busy_.end()) continue;  // being posed (and maybe rolled)
    uint64_t st = stamp_of(look);
    auto it = stamps_.find(look);
    if (it != stamps_.end() && it->second == st) continue;
    stamps_[look] = st;
    // Its extras now (cheap); its body on the thread.
    std::ifstream f(file_of(look));
    std::stringstream ss;
    ss << f.rdbuf();
    extras_[look] = look_extras(ss.str());
    fresh.push_back(look);
    busy_.push_back(look);
  }
  if (fresh.empty()) return;
  {
    std::lock_guard<std::mutex> l(m_);
    for (auto& look : fresh)
      if (std::find(queue_.begin(), queue_.end(), look) == queue_.end()) queue_.push_back(look);
  }
  cv_.notify_all();
}

void NpcLooks::work() {
  for (;;) {
    std::string look;
    {
      std::unique_lock<std::mutex> l(m_);
      cv_.wait(l, [&] { return stop_ || !queue_.empty(); });
      if (stop_) return;
      look = queue_.front();
      queue_.pop_front();
    }
    Baked b;
    b.look = look;
    b.ok = bake(look, b);
    std::lock_guard<std::mutex> l(m_);
    done_.push_back(std::move(b));
  }
}

// The look worn, then posed: a walk (warmed up, then one whole cycle, from a foot coming down to the same foot
// coming down again, kWalk frames of it), standing, and at work (looking down at it). Feet at the origin, facing as
// yaw 0.
bool NpcLooks::bake(const std::string& look_id, Baked& b) {
  std::string file = file_of(look_id);
  b.stamp = stamp_of(look_id);
  SophontLook look;
  read_rz_look(file, &look);
  if (look.model.empty()) look.model = "rzcore";
  look.avatar_dir = avatar_dir(rz_, look.model);
  bool rolled = look.choices.empty();
  Sophont s;
  {
    std::lock_guard<std::mutex> l(rz_lock());
    if (!s.load(look, b.err, hash_of(look_id))) return false;
  }
  if (rolled) {  // kept, so it's the same one every time (and the Customise window shows it)
    write_rz_look(file, look);
    b.stamp = stamp_of(look_id);
  }
  b.indices = s.indices();
  for (auto& bt : s.batches()) {
    b.colours.push_back({bt.rgba[0], bt.rgba[1], bt.rgba[2], 1.0f});
    b.ranges.push_back({bt.first, bt.count});
  }
  SophontMotion m;
  m.dt = 1.0f / 60;
  m.yaw = 0;
  Vec3 feet{};
  auto snap = [&]() {
    std::vector<SceneVertex> v = s.vertices();
    for (auto& x : v) x.px -= feet.x, x.py -= feet.y, x.pz -= feet.z;
    return v;
  };
  // Walking.
  m.vel = {0, 0, -kPace};
  auto step = [&]() {
    feet.z -= kPace * m.dt;
    m.feet = feet;
    s.update(m);
    return s.footsteps();
  };
  for (int i = 0; i < 180; ++i) step();
  int guard = 0;
  while (step() == 0 && ++guard < 120) {}
  std::vector<std::vector<SceneVertex>> cycle;
  int falls = 0;
  for (int i = 0; i < 180 && falls < 2; ++i) {
    cycle.push_back(snap());
    falls += step();
  }
  if (cycle.size() < 4) {
    b.err = "no walk";
    return false;
  }
  for (int k = 0; k < kWalk; ++k) b.frames.push_back(std::move(cycle[k * cycle.size() / kWalk]));
  b.body.walk = kWalk;
  b.body.rate = 2 * 3.14159265f / (kPace * m.dt * float(cycle.size()));
  cycle.clear();
  // Standing.
  m.vel = {};
  for (int i = 0; i < 120; ++i) {
    m.feet = feet;
    s.update(m);
  }
  b.body.idle = int(b.frames.size());
  b.frames.push_back(snap());
  b.body.head = s.eye().y - feet.y + 0.08f;
  if (b.body.head < 0.8f || b.body.head > 2.6f) b.body.head = 1.6f;
  // At work: looking down at it, shifting a little.
  m.look_pitch = -0.45f;
  for (int k = 0; k < kBusy; ++k) {
    for (int i = 0; i < 45; ++i) {
      m.feet = feet;
      m.look_yaw = k ? 0.15f : -0.1f;
      s.update(m);
    }
    b.frames.push_back(snap());
  }
  b.body.busy = kBusy;
  return true;
}

void NpcLooks::poll(Renderer& renderer) {
  std::vector<Baked> got;
  {
    std::lock_guard<std::mutex> l(m_);
    got.swap(done_);
  }
  for (auto& b : got) {
    std::erase(busy_, b.look);
    if (!b.ok) {
      if (log) log(("npc look " + b.look + ": " + b.err + " (wears the plain body)").c_str());
      continue;
    }
    int slot;
    auto it = bodies_.find(b.look);
    slot = it != bodies_.end() ? it->second.slot : next_slot_++;
    renderer.set_crowd(b.indices, b.colours, b.ranges, b.frames, slot);
    if (renderer.crowd_frames(slot) != int(b.frames.size())) continue;
    b.body.slot = slot;
    bodies_[b.look] = b.body;
    stamps_[b.look] = b.stamp;  // a roll wrote it: not posed again for that
    if (log) {
      char line[200];
      std::snprintf(line, sizeof line, "npc look %s: %zu frames, %zu vertices; the crowd now takes %.0f MB", b.look.c_str(),
                    b.frames.size(), b.frames.empty() ? size_t(0) : b.frames[0].size(), renderer.crowd_bytes() / 1048576.0);
      log(line);
    }
  }
}

const NpcLooks::Body* NpcLooks::body(const std::string& look) const {
  auto it = bodies_.find(look);
  return it == bodies_.end() ? nullptr : &it->second;
}

}  // namespace fi
