#include "core/tasks.h"
#include <algorithm>
#include <cctype>
#include <cstring>
#include <functional>
#include <sstream>

namespace fi {

namespace {

using json::quote;
using Kind = json::Value::Kind;

bool alnum(char c) { return std::isalnum((unsigned char)c) != 0; }

// `word` in `text` (both lower case) standing on its own: not inside a longer word. A word ending in '*' may
// run on ("design*" finds "designing").
bool has_word(const std::string& text, std::string word) {
  bool prefix = !word.empty() && word.back() == '*';
  if (prefix) word.pop_back();
  for (size_t at = text.find(word); at != std::string::npos; at = text.find(word, at + 1)) {
    bool left = at == 0 || !alnum(text[at - 1]);
    size_t end = at + word.size();
    bool right = prefix || end >= text.size() || !alnum(text[end]);
    if (left && right) return true;
  }
  return false;
}

std::string squash(const std::string& s) {  // runs of whitespace to one space, trimmed
  std::string out;
  bool space = false;
  for (char c : s) {
    if (std::isspace((unsigned char)c)) {
      space = !out.empty();
      continue;
    }
    if (space) out += ' ';
    space = false;
    out += c;
  }
  return out;
}

std::string clip(const std::string& s, size_t max) {
  if (s.size() <= max) return s;
  size_t cut = s.rfind(' ', max);
  if (cut == std::string::npos || cut < max / 2) cut = max;
  while (cut > 0 && (s[cut - 1] & 0xC0) == 0x80) --cut;  // never in the middle of a UTF-8 character
  if (cut > 0 && (unsigned char)s[cut - 1] >= 0xC0) --cut;
  return s.substr(0, cut) + "...";
}

// The text of a message's content: a string, or the text parts of an array.
std::string text_of(const json::Value* content) {
  if (!content) return {};
  if (content->kind == Kind::String) return content->s;
  std::string out;
  if (content->kind == Kind::Array)
    for (auto& part : content->a)
      if (part.str("type") == "text") out += (out.empty() ? "" : "\n") + part.str("text");
  return out;
}

bool has_part(const json::Value* content, const char* type) {
  if (!content || content->kind != Kind::Array) return false;
  for (auto& part : content->a)
    if (part.str("type") == type) return true;
  return false;
}

// What a tool use is doing, in a few words: "Bash: cmake --build ...", "Edit: renderer.cpp".
std::string tool_words(const json::Value& use) {
  std::string name = use.str("name");
  if (name.rfind("mcp__", 0) == 0) {  // mcp__server__tool: the tool
    size_t k = name.rfind("__");
    name = name.substr(k + 2);
  }
  for (auto& ch : name)
    if (ch == '_') ch = ' ';
  const json::Value* in = use.get("input");
  std::string what;
  if (in) {
    for (const char* key : {"description", "file_path", "command", "pattern", "query", "url", "prompt"}) {
      what = in->str(key);
      if (!what.empty()) {
        if (!std::strcmp(key, "file_path")) what = folder_name(what);
        break;
      }
    }
  }
  what = squash(what);
  return what.empty() ? name : name + ": " + clip(what, 60);
}

// A JSON string's value from its opening quote at `at`, decoded as far as the text goes (it may be cut off).
std::string string_at(const std::string& s, size_t at, size_t max = 4000) {
  std::string out;
  for (size_t i = at + 1; i < s.size() && out.size() < max; ++i) {
    char c = s[i];
    if (c == '"') break;
    if (c != '\\' || i + 1 >= s.size()) {
      out += c;
      continue;
    }
    char e = s[++i];
    if (e == 'n' || e == 't' || e == 'r') out += ' ';
    else if (e == 'u' && i + 4 < s.size()) {
      unsigned v = unsigned(std::strtoul(s.substr(i + 1, 4).c_str(), nullptr, 16));
      i += 4;
      if (v < 0x80) out += char(v);
      else if (v < 0x800) out += char(0xC0 | (v >> 6)), out += char(0x80 | (v & 63));
      else out += char(0xE0 | (v >> 12)), out += char(0x80 | ((v >> 6) & 63)), out += char(0x80 | (v & 63));
    } else out += e;
  }
  return out;
}

// Each whole line that's a JSON object. A line too long to have come whole (the head cut it off) is still a
// prompt if it says it's a user's: then `partial` gets what can be read of its text.
void each_line(const std::string& text, const std::function<void(const json::Value&)>& f,
               const std::function<void(const std::string&)>& partial = nullptr) {
  size_t at = 0;
  while (at < text.size()) {
    size_t end = text.find('\n', at);
    if (end == std::string::npos) end = text.size();
    if (end > at + 1 && text[at] == '{') {
      json::Value v;
      std::string line = text.substr(at, end - at);
      if (json::parse(line, v) && v.kind == Kind::Object) f(v);
      else if (partial && line.find("\"type\":\"user\"") != std::string::npos && (line.find("\"isMeta\":true") == std::string::npos || line.find("<relay") != std::string::npos)) {
        size_t c = line.find("\"content\":\"");
        if (c != std::string::npos) partial(string_at(line, c + 10));
      }
    }
    at = end + 1;
  }
}

}  // namespace

const std::vector<std::string>& task_kinds() {
  static const std::vector<std::string> k = {"code",   "build", "research", "writing", "design",
                                             "music",  "finance", "game",   "chat",    "claude"};
  return k;
}

std::string kind_of(const std::string& text_in) {
  std::string t = to_lower(text_in);
  struct Rule {
    const char* kind;
    std::vector<const char*> words;
  };
  static const std::vector<Rule> rules = {
      {"finance", {"finance*", "financial", "money", "bank*", "budget*", "payment*", "invoice*", "spending",
                   "subscription*", "bill", "bills", "tax", "taxes", "era", "salary", "rent"}},
      {"music", {"music", "song*", "audio", "sound*", "synth*", "melody", "soundtrack", "mix"}},
      {"build", {"build*", "test*", "ci", "compile*", "deploy*", "release*", "merge*", "pr", "prs",
                 "pull request*", "bug*", "fix*", "crash*", "debug*", "lint*"}},
      {"design", {"design*", "ui", "ux", "art", "image*", "texture*", "icon*", "logo*", "style*", "look",
                  "blender", "model*", "render*", "shader*", "picture*", "sticker*", "comfy*", "avatar*"}},
      {"writing", {"writ*", "doc", "docs", "document*", "report*", "essay*", "notes", "memo*", "email*",
                   "letter*", "lore", "story", "plan", "plans", "resume", "post*", "draft*", "summar*"}},
      {"research", {"research*", "search*", "investigat*", "look up", "compare", "comparison", "find out",
                    "explore", "learn*", "study", "question*", "why", "how does", "what is"}},
      {"game", {"game*", "minecraft", "prism*", "rz", "resonance", "level*", "voxel*", "weapon*", "mod",
                "mods", "modpack*", "gmod", "city", "sophont*", "npc*", "dungeon*", "server*"}},
      {"code", {"code", "coding", "implement*", "refactor*", "feature*", "repo*", "branch*", "function*",
                "api", "src", "class", "script*", "program*", "app", "tool*", "plugin*"}},
  };
  for (auto& r : rules)
    for (auto* w : r.words)
      if (has_word(t, w)) return r.kind;
  return "chat";
}

bool waiting_state(const std::string& s) {
  std::string t = to_lower(s);
  for (const char* w : {"waiting", "blocked", "needs you", "need you", "question", "asking", "approval",
                        "permission", "review"})
    if (t.find(w) != std::string::npos) return true;
  return false;
}

bool done_state(const std::string& s) {
  std::string t = to_lower(s);
  for (const char* w : {"done", "finished", "complete", "merged", "resolved", "gone", "stopped", "closed"})
    if (has_word(t, w)) return true;
  return false;
}

std::string folder_name(const std::string& path) {
  std::string p = path;
  while (!p.empty() && (p.back() == '\\' || p.back() == '/')) p.pop_back();
  size_t k = p.find_last_of("\\/");
  return k == std::string::npos ? p : p.substr(k + 1);
}

std::string title_from_prompt(const std::string& raw, size_t max) {
  // Entities back first: a relay carries its inner tags escaped.
  std::string text;
  text.reserve(raw.size());
  for (size_t i = 0; i < raw.size(); ++i) {
    static const std::pair<const char*, char> ents[] = {{"&lt;", '<'}, {"&gt;", '>'}, {"&amp;", '&'},
                                                        {"&quot;", '"'}, {"&#39;", '\''}, {"&#34;", '"'}};
    bool hit = false;
    if (raw[i] == '&')
      for (auto& e : ents)
        if (raw.compare(i, std::strlen(e.first), e.first) == 0) {
          text += e.second;
          i += std::strlen(e.first) - 1;
          hit = true;
          break;
        }
    if (!hit) text += raw[i];
  }
  auto inner = [&](size_t open) -> std::string {  // the text of the element whose tag opens at `open`
    size_t gt = text.find('>', open);
    if (gt == std::string::npos) return {};
    size_t name_end = text.find_first_of(" >", open + 1);
    std::string close = "</" + text.substr(open + 1, name_end - open - 1);
    size_t end = text.find(close, gt);
    return text.substr(gt + 1, (end == std::string::npos ? text.size() : end) - gt - 1);
  };
  // A thread's first wake names the thread: its title is the best name for the work. Else the person's own
  // words a relay cites.
  if (size_t r = text.find("role=\"initiator\""); r != std::string::npos) {
    size_t open = text.rfind("<message", r);
    if (open != std::string::npos) {
      std::string t = title_from_prompt(inner(open), max);
      if (!t.empty()) return t;
    }
  }
  for (const char* tag : {"<cited", "<note"})  // the person's words a relay cites, else the note handing it over
    if (size_t c = text.find(tag); c != std::string::npos) {
      std::string t = title_from_prompt(inner(c), max);
      if (!t.empty()) return t;
    }
  // Tags out, and whole blocks that are never the ask itself.
  std::string out;
  out.reserve(text.size());
  for (size_t i = 0; i < text.size(); ++i) {
    char c = text[i];
    if (c == '<') {
      size_t end = text.find('>', i);
      if (end == std::string::npos) break;
      std::string tag = to_lower(text.substr(i + 1, std::min<size_t>(end - i - 1, 40)));
      for (const char* skip : {"system-reminder", "session-context", "command-message", "local-command", "wake",
                               "system-note", "task-notification", "pasted_content"}) {
        if (tag.rfind(skip, 0) == 0) {
          size_t close = text.find(std::string("</") + skip, end);
          if (close != std::string::npos) end = text.find('>', close);
          if (end == std::string::npos) end = text.size() - 1;
          break;
        }
      }
      out += ' ';
      i = end;
      continue;
    }
    out += c;
  }
  out = squash(out);
  // The first sentence, when it's long enough to say something.
  for (size_t i = 0; i + 1 < out.size(); ++i)
    if ((out[i] == '.' || out[i] == '?' || out[i] == '!') && out[i + 1] == ' ' && i >= 16) {
      out = out.substr(0, i + 1);
      break;
    }
  return clip(out, max);
}

bool summarize_transcript(const std::string& head, const std::string& tail, double quiet_s, TaskInfo& out) {
  std::string title, cwd, session;
  bool thread = false;  // a project thread: its title names it
  each_line(head, [&](const json::Value& v) {
    if (session.empty()) session = v.str("sessionId");
    if (cwd.empty()) cwd = v.str("cwd");
    if (!title.empty() || v.str("type") != "user") return;
    auto side = v.get("isSidechain");
    if (side && side->b) return;
    const json::Value* msg = v.get("message");
    const json::Value* content = msg ? msg->get("content") : nullptr;
    if (has_part(content, "tool_result")) return;
    std::string raw = text_of(content);
    // The system's own prompts don't name the work; a relay (the task handed over) does.
    auto meta = v.get("isMeta");
    if (meta && meta->b && raw.find("<relay") == std::string::npos) return;
    std::string t = title_from_prompt(raw);
    if (t.size() >= 3 && t[0] != '/') title = t, thread = raw.find("role=\"initiator\"") != std::string::npos;
  }, [&](const std::string& raw) {
    if (!title.empty()) return;
    std::string t = title_from_prompt(raw);
    if (t.size() >= 3 && t[0] != '/') title = t, thread = raw.find("role=\"initiator\"") != std::string::npos;
  });

  // The latest turn: what it did last, and whether it's still going.
  enum class Last { None, Asked, Tool, Result, Said } last = Last::None;
  std::string says;
  each_line(tail, [&](const json::Value& v) {
    std::string type = v.str("type");
    if (type != "user" && type != "assistant") return;
    if (session.empty()) session = v.str("sessionId");
    if (cwd.empty() || v.str("cwd").size()) cwd = v.str("cwd", cwd);
    const json::Value* msg = v.get("message");
    const json::Value* content = msg ? msg->get("content") : nullptr;
    if (type == "user") {
      if (has_part(content, "tool_result")) {
        last = Last::Result;
      } else {
        auto meta = v.get("isMeta");
        if (meta && meta->b) return;
        std::string raw = text_of(content);
        // Notices from the system (a background command ended, a reminder) aren't Milk talking.
        size_t first = raw.find_first_not_of(" \n\r\t");
        if (first != std::string::npos && raw[first] == '<' && raw.find("<cited") == std::string::npos) return;
        std::string t = title_from_prompt(raw, 100);
        if (t.empty()) return;
        last = Last::Asked;
        says = "Milk: " + t;
      }
      return;
    }
    if (content && content->kind == Kind::Array) {
      bool tool = false;
      for (auto& part : content->a) {
        std::string pt = part.str("type");
        if (pt == "tool_use") {
          says = tool_words(part);
          tool = true;
        } else if (pt == "text" && !squash(part.str("text")).empty()) {
          says = clip(squash(part.str("text")), 140);
          tool = false;
        }
      }
      last = tool ? Last::Tool : Last::Said;
    }
  });
  if (session.empty() || last == Last::None) return false;

  out.id = "cc:" + session;
  out.source = "claude-code";
  out.where = cwd;
  out.name = thread ? clip(title, 30) : cwd.empty() ? "Claude Code" : folder_name(cwd);
  out.title = title.empty() ? "a Claude Code session" : title;
  out.says = says;
  if (last == Last::Said && quiet_s > 20) {
    // Its turn is over: waiting on Milk if it ended on a question, otherwise resting.
    std::string t = says;
    while (!t.empty() && (std::isspace((unsigned char)t.back()) || t.back() == '.')) t.pop_back();
    if (t.size() > 3 && t.compare(t.size() - 3, 3, "...") == 0) t.resize(t.size() - 3);
    out.state = !t.empty() && t.back() == '?' ? "waiting" : "idle";
  } else {
    out.state = "working";  // a tool running (a build can be quiet for minutes), or just asked
    if (last == Last::Tool && quiet_s > 60)
      out.says = says + " (" + std::to_string(int(quiet_s / 60)) + " min)";
  }
  out.kind = kind_of(out.title + " " + out.name);
  return true;
}

bool task_from_json(const json::Value& v, TaskInfo& out) {
  if (v.kind != Kind::Object) return false;
  out.id = v.str("id");
  out.title = v.str("title");
  if (out.id.empty() && out.title.empty()) return false;
  out.name = v.str("name");
  out.state = v.str("state", "working");
  out.says = v.str("says");
  out.kind = v.str("kind");
  out.open = v.str("open");
  out.where = v.str("where");
  // Only links it's safe to hand to the shell: web pages and the Claude app.
  if (!(out.open.rfind("https://", 0) == 0 || out.open.rfind("http://", 0) == 0 ||
        out.open.rfind("claude://", 0) == 0))
    out.open.clear();
  auto& ks = task_kinds();
  if (std::find(ks.begin(), ks.end(), out.kind) == ks.end()) out.kind.clear();
  return true;
}

std::string task_json(const TaskInfo& t) {
  return "{\"id\": " + quote(t.id) + ", \"name\": " + quote(t.name) + ", \"title\": " + quote(t.title) +
         ", \"state\": " + quote(t.state) + ", \"says\": " + quote(t.says) + ", \"kind\": " + quote(t.kind) +
         ", \"open\": " + quote(t.open) + ", \"source\": " + quote(t.source) + "}";
}

bool TaskBoard::handles(const AgentRequest& req) const {
  return req.path == "/task" || req.path == "/task_done" || req.path == "/tasks";
}

AgentReply TaskBoard::handle(const AgentRequest& req, double now) {
  auto fail = [](int status, const std::string& why) {
    return AgentReply{status, "application/json", "{\"error\": " + quote(why) + "}"};
  };
  if (req.path == "/tasks" && req.method == "GET") {
    std::string body = "{\"tasks\": [";
    auto list = all();
    for (size_t i = 0; i < list.size(); ++i) body += (i ? ", " : "") + task_json(list[i]);
    return {200, "application/json", body + "]}"};
  }
  if (req.method != "POST") return fail(405, "POST " + req.path);
  json::Value v;
  if (!json::parse(req.body.empty() ? "{}" : req.body, v) || v.kind != Kind::Object)
    return fail(400, "the body must be a JSON object");
  std::string mine = "door:" + req.agent + "/";
  if (req.path == "/task_done") {
    std::string id = mine + v.str("id");
    bool found = false;
    for (auto& t : reported)
      if (t.id == id) {
        t.state = "done";
        t.seen_ms = now;
        found = true;
      }
    return found ? AgentReply{200, "application/json", "{\"ok\": true}"} : fail(404, "no such task");
  }
  TaskInfo t;
  if (!task_from_json(v, t)) return fail(400, "a task needs a title (and an id, if you have several)");
  t.id = mine + t.id;
  if (t.name.empty()) t.name = req.agent;
  t.source = "door";
  t.seen_ms = now;
  if (t.kind.empty()) t.kind = kind_of(t.title + " " + t.says);
  auto it = std::find_if(reported.begin(), reported.end(), [&](const TaskInfo& o) { return o.id == t.id; });
  if (it == reported.end()) {
    if (reported.size() >= 64) return fail(429, "too many tasks");
    reported.push_back(t);
  } else {
    *it = t;
  }
  return {200, "application/json", "{\"ok\": true, \"id\": " + quote(t.id) + "}"};
}

bool TaskBoard::read_file(const std::string& text, double now) {
  json::Value v;
  if (!json::parse(text, v)) return false;
  const json::Value* list = v.kind == Kind::Array ? &v : v.get("tasks");
  if (!list || list->kind != Kind::Array) return false;
  from_file.clear();
  for (auto& item : list->a) {
    TaskInfo t;
    if (!task_from_json(item, t)) continue;
    if (t.id.empty()) t.id = t.title;
    t.id = "file:" + t.id;
    if (t.name.empty()) t.name = "Claude";
    t.source = "file";
    t.seen_ms = now;
    if (t.kind.empty()) t.kind = kind_of(t.title + " " + t.says);
    from_file.push_back(t);
    if (from_file.size() >= 64) break;
  }
  return true;
}

void TaskBoard::tick(double now) {
  reported.erase(std::remove_if(reported.begin(), reported.end(),
                                [&](const TaskInfo& t) {
                                  double age = now - t.seen_ms;
                                  return age > kForgetMs || (done_state(t.state) && age > kDoneMs);
                                }),
                 reported.end());
}

std::vector<TaskInfo> TaskBoard::all() const {
  std::vector<TaskInfo> out = reported;
  out.insert(out.end(), from_file.begin(), from_file.end());
  return out;
}

}  // namespace fi

namespace fi {

LookExtras look_extras(const std::string& text) {
  LookExtras x;
  std::istringstream in(text);
  std::string line;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    std::istringstream ls(line);
    std::string key, rest;
    ls >> key;
    std::getline(ls >> std::ws, rest);
    if (key == "accent") {
      std::string h = rest.substr(0, rest.find(' '));
      if (!h.empty() && h[0] == '#') h = h.substr(1);
      if (h.size() == 6 && h.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos) x.accent = "#" + h;
    } else if (key == "motto") {
      x.motto = rest.substr(0, 120);
    } else if (key == "pace") {
      try {
        x.pace = std::clamp(std::stof(rest), 0.8f, 2.0f);
      } catch (...) {
      }
    } else if (key == "hangout") {
      std::string k = to_lower(rest.substr(0, rest.find(' ')));
      auto& ks = task_kinds();
      if (k != "claude" && std::find(ks.begin(), ks.end(), k) != ks.end()) x.hangout = k;
    }
  }
  return x;
}

bool read_crew(const std::string& text, double now, std::vector<TaskInfo>& out) {
  json::Value v;
  if (!json::parse(text, v)) return false;
  const json::Value* agents = v.get("agents");
  if (!agents || agents->kind != json::Value::Kind::Array) return false;
  for (auto& a : agents->a) {
    std::string id = a.str("id");
    if (id.empty() || id.find_first_of("\\/:*?\"<>|") != std::string::npos) continue;
    std::string state = to_lower(a.str("state", "idle"));
    if (state == "offline") continue;
    std::string doing = a.str("doing"), goal = a.str("goal"), role = a.str("role");
    if (doing.rfind("idle", 0) == 0 || doing.rfind("Idle", 0) == 0) {
      if (state == "working") state = "idle";
    }
    TaskInfo t;
    t.id = "sb:" + id;
    t.name = a.str("name", id);
    t.title = !doing.empty() && state != "idle" ? doing : !goal.empty() ? goal : role;
    if (t.title.size() > 160) t.title = t.title.substr(0, 157) + "...";
    t.state = state;
    t.says = doing;
    t.kind = kind_of(goal + " " + role);
    t.source = "switchboard";
    t.look = id;
    t.seen_ms = now;
    std::string acc = a.str("accent");
    if (acc.size() == 7 && acc[0] == '#') t.accent = acc;
    if (const json::Value* ts = a.get("tasks"); ts && ts->kind == json::Value::Kind::Array) {
      int n = 0;
      for (auto& k : ts->a)
        if (!done_state(k.str("state"))) ++n;
      if (n) t.says += (t.says.empty() ? "" : "\n") + std::to_string(n) + (n == 1 ? " task open" : " tasks open");
    }
    out.push_back(t);
  }
  return true;
}

bool is_tfc(const TaskInfo& t) {
  std::string s = " " + to_lower(t.where + " " + t.name + " " + t.title) + " ";
  for (char& c : s)
    if (!std::isalnum((unsigned char)c)) c = ' ';
  return s.find(" tfc ") != std::string::npos;
}

}  // namespace fi
