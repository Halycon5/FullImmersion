// Claude's tasks as people in the city: the task feed (Claude Code sessions on this PC, agents at the door, the
// tasks file), the crowd that walks it (src/core/crowd.h), their bodies (the sophont, posed ahead of time into a
// few frames the renderer draws) and their name tags, and clicking one to see or open its task.
//
//   Click an NPC: its card opens beside it (what it's on, where, what it did last). Click it again: its task
//   opens (its link, or the Claude app). Click Claude: how everything stands.
//
// Workspots: right-click the floor ("Workspots" in the room's menu) to make one for a kind of work, for everyone,
// or the entrance they come and go by. Once you've made any, NPCs only work at yours. They walk the city's floors
// by routes round its walls (src/core/nav.h), worked out on a thread when the map loads.
//
// Door routes (see src/core/tasks.h): POST /task, POST /task_done, GET /tasks, GET /npcs; POST /spot {kind,
// radius?} makes a workspot where Milk stands, POST /unspot takes away the one nearest her (kept in
// %APPDATA%\FullImmersion\spots.txt).
#pragma once
#include "app/cards.h"
#include "app/npc_looks.h"
#include "app/renderer.h"
#include "core/agents.h"
#include "core/body.h"
#include "core/crowd.h"
#include "core/map.h"
#include "core/nav.h"
#include "core/scene.h"
#include "core/tasks.h"
#include <functional>
#include <atomic>
#include <map>
#include <memory>
#include <thread>
#include <string>
#include <vector>

namespace fi {

class Npcs {
 public:
  // The body every NPC wears (a copy of yours), posed into its frames now. False if there's no body.
  bool load(const BodyModel& model, Renderer& renderer);
  // The map changed: where people can walk is worked out again (on a thread; NPCs wait for it), from `collider`
  // (a copy is kept) or, without one, the scene's floor. The desk's floor is `desk_floor_y` below its middle.
  // Made-up workspots come from the city's lit signs near the desk; yours from spots.txt.
  void set_map(const Scene& scene, const Collider& collider, float desk_floor_y);
  void set_dir(const std::wstring& appdata_dir) { dir_ = appdata_dir; }
  // The named NPCs' looks (looks\<who>.txt) and RZ Engine's folder, for their own bodies.
  void set_looks(const std::wstring& looks_dir, const std::wstring& rz_root) {
    looks_.log = [this](const char* line) {
      if (log) log(line);
    };
    looks_.start(looks_dir, rz_root);
  }

  // A request at the door: true if it was ours (answered in `reply`). milk_feet for /spot.
  bool handle(const AgentRequest& req, double now_ms, Vec3 milk_feet, AgentReply& reply);

  // Each frame: the feed (every few seconds), the walk, their poses into the renderer, and their tags into
  // `extras` (drawn like the agents' cards). `eye`: where Milk sees from.
  void frame(double now_ms, Vec3 milk_feet, Vec3 eye, const std::vector<Agent>& agents, Renderer& renderer,
             Cards& cards, std::vector<Panel>& extras, std::vector<ID3D11ShaderResourceView*>& pictures,
             std::vector<Beam>& beams);

  // Workspots. `kind`: a kind of work, "any" or "entrance". The point where a ray meets the walkable floor.
  bool floor_hit(const Ray& ray, Vec3& at) const;
  void add_workspot(const std::string& kind, Vec3 at, float radius, Vec3 milk_feet);
  bool remove_workspot(Vec3 where, Vec3 milk_feet);  // Milk's nearest one within 4 m
  bool showing_spots() const { return show_spots_; }
  void show_spots(bool on) { show_spots_ = on; }
  bool ready() const { return nav_ready_; }

  // A click along a ray: true if it was on an NPC (and was used). hover: the one under the pointer, or -1.
  bool click(const Ray& ray);
  void hover(const Ray* ray);
  bool shown() const { return loaded_; }
  const Crowd& crowd() const { return crowd_; }

  std::function<void(const char*)> log;

 private:
  void gather(double now_ms, const std::vector<Agent>& agents, Vec3 milk_feet);
  void scan_claude_code(double now_ms);
  void read_tasks_file(double now_ms);
  void read_crew_file(double now_ms);
  void save_spots();
  void read_spots();
  void make_up_spots();  // from the signs, once the nav is in
  void poll_nav();
  void workspot_marks(Vec3 eye, Cards& cards, std::vector<Panel>& extras, std::vector<ID3D11ShaderResourceView*>& pictures,
                      std::vector<Beam>& beams);
  void open_task(const Npc& n);

  Crowd crowd_;
  NpcLooks looks_;
  std::vector<TaskInfo> crew_;  // the Switchboard's agents (crew.json)
  uint64_t crew_stamp_ = 0;
  TaskBoard board_;
  bool loaded_ = false;
  int walk_frames_ = 0, busy_frames_ = 0, idle_frame_ = 0;
  float head_height_ = 1.6f;
  float walk_step_rate_ = 0;  // radians of the walk cycle a metre
  std::map<std::string, float> phase_;  // each NPC's walk cycle
  std::wstring dir_;
  double last_scan_ = -1e9, last_ms_ = 0;
  struct Seen {
    uint64_t stamp = 0, size = 0;
    TaskInfo task;
    bool ok = false;
  };
  std::map<std::wstring, Seen> transcripts_;
  std::vector<TaskInfo> local_;  // from Claude Code
  uint64_t file_stamp_ = 0;
  std::string selected_, hovered_;
  float desk_floor_ = 0;
  std::vector<Vec3> sign_spots_;  // lit signs near the desk, on its level: candidates for made-up workspots
  // Where people can walk: built on a thread, swapped in when done.
  NavGrid nav_;
  std::unique_ptr<NavGrid> building_;
  std::thread builder_;
  std::atomic<bool> built_{false};
  bool nav_ready_ = false;
  bool show_spots_ = false;
  double spots_shown_until_ = 0;
  double started_ms_ = -1;

 public:
  ~Npcs();
};

}  // namespace fi
