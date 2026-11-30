// Claude's tasks as people in the city: the task feed (Claude Code sessions on this PC, agents at the door, the
// tasks file), the crowd that walks it (src/core/crowd.h), their bodies (the sophont, posed ahead of time into a
// few frames the renderer draws) and their name tags, and clicking one to see or open its task.
//
//   Click an NPC: its card opens beside it (what it's on, where, what it did last). Click it again: its task
//   opens (its link, or the Claude app). Click Claude: how everything stands.
//
// Door routes (see src/core/tasks.h): POST /task, POST /task_done, GET /tasks; POST /spot {kind} puts that kind's
// place where Milk stands (kept in %APPDATA%\FullImmersion\spots.txt).
#pragma once
#include "app/cards.h"
#include "app/renderer.h"
#include "core/agents.h"
#include "core/body.h"
#include "core/crowd.h"
#include "core/scene.h"
#include "core/tasks.h"
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace fi {

class Npcs {
 public:
  // The body every NPC wears (a copy of yours), posed into its frames now. False if there's no body.
  bool load(const BodyModel& model, Renderer& renderer);
  // Where the kinds of work go: from spots.txt, else near the city's lit signs round the desk.
  // `ground(x, z, top, y)`: the floor under a point (false if none).
  void place_spots(const Scene& scene, const std::function<bool(float, float, float, float&)>& ground,
                   float desk_floor_y);
  void set_dir(const std::wstring& appdata_dir) { dir_ = appdata_dir; }

  // A request at the door: true if it was ours (answered in `reply`). milk_feet for /spot.
  bool handle(const AgentRequest& req, double now_ms, Vec3 milk_feet, AgentReply& reply);

  // Each frame: the feed (every few seconds), the walk, their poses into the renderer, and their tags into
  // `extras` (drawn like the agents' cards). `eye`: where Milk sees from.
  void frame(double now_ms, Vec3 milk_feet, Vec3 eye, const std::vector<Agent>& agents, const Crowd::WalkFn& walk,
             Renderer& renderer, Cards& cards, std::vector<Panel>& extras,
             std::vector<ID3D11ShaderResourceView*>& pictures);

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
  void save_spots();
  bool read_spots();
  void open_task(const Npc& n);

  Crowd crowd_;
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
  std::vector<Spot> auto_spots_;
};

}  // namespace fi
