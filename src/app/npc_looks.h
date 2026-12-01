// The named NPCs' own bodies: each one's RZ Core look (a file in %APPDATA%\FullImmersion\looks, as the Customise
// window keeps them: <switchboard id>.txt, claude.txt, tfc.txt) worn by a sophont (src/core/sophont.h) and posed
// ahead of time into a few frames (walking, standing, at work) on a thread, then handed to the renderer as a crowd
// body of its own. A look with no choices yet is rolled once and written back, so it's the same every time. A look
// file that changes is posed again. Its FullImmersion extras (accent, motto, pace, hangout) are read with it.
#pragma once
#include "app/renderer.h"
#include "core/sophont.h"
#include "core/tasks.h"
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace fi {

class NpcLooks {
 public:
  struct Body {
    int slot = 0;                   // the renderer's crowd body
    int walk = 0, idle = 0, busy = 0;  // frames: walk 0..walk-1, idle at `idle`, busy after it
    float rate = 0;                 // radians of the walk cycle a metre
    float head = 1.6f;              // the head's height
  };
  ~NpcLooks();
  // Where the looks are, and RZ Engine's folder (its avatars). Empty rz_root: nobody gets a look of their own.
  void start(const std::wstring& looks_dir, const std::wstring& rz_root);
  // The looks wanted now: new ones, and ones whose file changed (checked every few seconds), are posed.
  void want(const std::vector<std::string>& looks, double now_ms);
  // Posed ones into the renderer (call on the drawing thread).
  void poll(Renderer& renderer);
  const Body* body(const std::string& look) const;
  const std::map<std::string, LookExtras>& extras() const { return extras_; }
  // Held while any sophont loads (RZ's reader isn't known to be safe on two threads at once).
  static std::mutex& rz_lock();

  std::function<void(const char*)> log;

 private:
  struct Baked {
    std::string look;
    uint64_t stamp = 0;
    bool ok = false;
    std::string err;
    std::vector<uint32_t> indices;
    std::vector<std::array<float, 4>> colours;
    std::vector<std::pair<uint32_t, uint32_t>> ranges;
    std::vector<std::vector<SceneVertex>> frames;
    Body body;
  };
  void work();
  bool bake(const std::string& look, Baked& out);
  uint64_t stamp_of(const std::string& look) const;
  std::string file_of(const std::string& look) const;

  std::wstring dir_, rz_;
  std::map<std::string, Body> bodies_;
  std::map<std::string, uint64_t> stamps_;  // what each was posed from (or is being)
  std::map<std::string, LookExtras> extras_;
  int next_slot_ = 1;
  double checked_ = -1e9;
  std::thread worker_;
  std::mutex m_;
  std::condition_variable cv_;
  std::deque<std::string> queue_;
  std::vector<std::string> busy_;  // queued or being posed (not looked at again till done)
  std::vector<Baked> done_;
  bool stop_ = false;
};

}  // namespace fi
