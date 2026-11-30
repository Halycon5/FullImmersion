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
};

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
