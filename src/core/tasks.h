// Claude's tasks: every piece of work going on (a Claude Code session, an agent in the room, a thread that
// reported itself), as one list the city's NPCs are made from (src/core/crowd.h). No platform, no GPU.
//
// Where they come from (the app gathers them; see src/app/npcs.h):
//   - Claude Code sessions on this PC: their transcripts (%USERPROFILE%\.claude\projects\*\*.jsonl), read here
//     by summarize_transcript;
//   - agents at the door: their presence (src/core/agents.h), and tasks they report with POST /task;
//   - %APPDATA%\FullImmersion\tasks.json, for anything else that wants to show work (a bridge, a script):
//     {"tasks": [{"id", "name", "title", "state", "says", "kind", "open"}]}, as POST /task takes.
#pragma once
#include "core/agents.h"
#include "core/json.h"
#include <string>
#include <vector>

namespace fi {

struct TaskInfo {
  std::string id;      // unique, kept while it lasts ("cc:<session>", "door:<agent>/<id>", "agent:<name>")
  std::string name;    // who's doing it, short: the NPC's name tag
  std::string title;   // what it is
  std::string state = "working";  // working, waiting (on Milk), done; or the reporter's own word
  std::string says;    // the latest thing it did or said
  std::string kind;    // where in the city it works (see kind_of); "" to guess from the rest
  std::string open;    // what clicking it opens: a URL (https:, claude:), or ""
  std::string source;  // "claude-code", "door", "file", "agent"
  std::string where;   // its folder, if it has one
  double seen_ms = 0;  // when it was last heard from
  // Who walks it. A named NPC (Claude, TFC, each Switchboard agent) wears its own look; the tasks under Claude or
  // under the TFC pack are background bots: the plain body, no name tag till you point at one.
  bool background = false;
  std::string owner;   // a background bot's: "claude" or "tfc"
  std::string look;    // a named NPC's look: its file in %APPDATA%\FullImmersion\looks (without .txt)
  std::string accent;  // "#rrggbb": its name tag's colour ("" its kind's)
  std::string motto;   // a line on its card
};

// A Switchboard agent's own extras in its look file (FullImmersion's lines, beside RZ's): `accent RRGGBB`, `motto
// <words>`, `pace <m/s>`, `hangout <kind>`.
struct LookExtras {
  std::string accent;   // "#rrggbb", or ""
  std::string motto;
  float pace = 0;       // 0.8..2.0 m/s; 0 the usual
  std::string hangout;  // a kind of work (task_kinds()); "" its own work's
};
LookExtras look_extras(const std::string& text);

// The Switchboard's crew (%APPDATA%\FullImmersion\crew.json, kept by the Switchboard):
//   {"at": ms, "agents": [{"id", "name", "role", "accent", "doing", "goal", "state", "tasks": [{"title", "state"}]}]}
// state: working, idle, waiting (on Milk), offline (not shown). One named NPC each, "sb:<id>", wearing looks\<id>.
bool read_crew(const std::string& text, double now_ms, std::vector<TaskInfo>& out);
// The TFC pack's work (its folder, name or title says TFC).
bool is_tfc(const TaskInfo& t);

// The kinds of work, each with its own place in the city.
//   code, build, research, writing, design, music, finance, game, chat; and "claude" (Claude itself)
const std::vector<std::string>& task_kinds();
std::string kind_of(const std::string& text);  // a kind from words in a title, state or folder ("chat" if none)
bool waiting_state(const std::string& state);  // the task waits on Milk ("waiting", "blocked", "needs you" ...)
bool done_state(const std::string& state);     // finished ("done", "finished", "merged" ...)

// A Claude Code transcript (JSON lines), from its first and last few dozen KB (`head`, `tail`; either may begin
// or end mid-line). `quiet_s`: seconds since the file last changed. False if it holds nothing to show.
bool summarize_transcript(const std::string& head, const std::string& tail, double quiet_s, TaskInfo& out);
// The words of a prompt as a title: tags and relay wrappers stripped, the first sentence-ish, at most `max`.
std::string title_from_prompt(const std::string& text, size_t max = 80);
std::string folder_name(const std::string& path);  // "E:\\FullImmersion" -> "FullImmersion"

// Tasks reported at the door (POST /task, /task_done) or in a file. now_ms stamps them.
class TaskBoard {
 public:
  // POST /task {id?, name?, title, state?, says?, kind?, open?}: the asking agent's task (name defaults to the
  // agent). POST /task_done {id?}: it's finished. GET /tasks: everything the board knows. Anything else: 404.
  AgentReply handle(const AgentRequest& req, double now_ms);
  bool handles(const AgentRequest& req) const;
  // {"tasks": [...]} from a file: replaces what the file said before.
  bool read_file(const std::string& text, double now_ms);
  void tick(double now_ms);  // reported tasks not heard from in a while are forgotten
  std::vector<TaskInfo> all() const;  // the door's then the file's

  std::vector<TaskInfo> reported, from_file;
  static constexpr double kForgetMs = 15 * 60 * 1000, kDoneMs = 20 * 1000;
};

bool task_from_json(const json::Value& v, TaskInfo& out);  // false if it has neither id nor title
std::string task_json(const TaskInfo& t);

}  // namespace fi
