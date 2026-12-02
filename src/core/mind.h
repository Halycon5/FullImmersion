// The mind space: Milk's second mind. Her projects, their subtasks, her goals and ideas are stars on a globe round
// an empty centre (kept free: things go there later). A project's base sits on the innermost shell, at least
// kMindCore from the centre; each layer deeper (a subtask of it, a subtask of that ...) sits further out by a
// semi-random step, near what it's part of, so families grow outward like branches and the layers read as depth.
// Links (part of, needs, leads to, relates) are drawn as arcs between them, through the space. Home (with the
// room's keyboard) or Ctrl+Alt+Home flies her there; the globe turns slowly.
//
// The map is a file anyone can write: %APPDATA%\FullImmersion\mind.json. Milk edits it in the space itself (drag
// a star round its shell, Ctrl+drag one star onto another to link them, right-click for the rest) or in a text
// editor; agents write the file too, or go through the door (GET /mind, POST /mind/star, /mind/link,
// /mind/remove). The app reads the file again whenever it changes on disk.
//
//   {"stars": [{"id": "fullimmersion", "title": "FullImmersion", "kind": "project", "status": "active",
//               "note": "My second brain", "open": "https://..."}, ...],
//    "links": [{"from": "tv", "to": "fullimmersion", "kind": "part"}, ...]}
//
// Where a star sits is worked out from the links: how deep it is (its "part" chain) sets how far out, and what it's
// part of sets which way. "lon" and "lat" (degrees round the centre: lon 0 ahead, 90 to the right; lat up) pin
// it a particular way instead; dragging a star writes them.
//
// No platform, no GPU: tested on its own.
#pragma once
#include "core/agents.h"
#include "core/scene.h"
#include "core/vec.h"
#include <optional>
#include <string>
#include <vector>

namespace fi {

enum class StarKind { Project, Task, Goal, Idea };
enum class StarStatus { Idea, Planned, Active, Waiting, Blocked, Done, Dropped };
// part: `from` is part of `to` (a subtask of its project). needs: `from` can't go on until `to` is done.
// leads: `from` leads to `to` (towards a goal). relates: they touch, no direction.
enum class LinkKind { Part, Needs, Leads, Relates };

const char* name_of(StarKind k);
const char* name_of(StarStatus s);
const char* name_of(LinkKind k);
// Lenient: "in progress", "doing" and "wip" are active; "todo" is planned; "paused" and "on hold" are waiting;
// "complete" and "merged" are done; "cancelled" is dropped. Unknown words give the fallback.
StarKind kind_of(const std::string& s, StarKind fallback = StarKind::Task);
StarStatus status_of(const std::string& s, StarStatus fallback = StarStatus::Planned);
LinkKind link_kind_of(const std::string& s, LinkKind fallback = LinkKind::Relates);

// Colours in linear light, 0..1 (a little over for what shines).
void status_rgb(StarStatus s, float rgb[3]);
void link_rgb(LinkKind k, float rgb[3]);
uint32_t status_srgb(StarStatus s);  // 0xRRGGBB, for the cards
float star_radius(StarKind k);       // metres
constexpr float kMindCore = 34.0f;   // the innermost shell: nothing nearer the centre than this

struct Star {
  std::string id;     // short and unique; links use it
  std::string title;
  StarKind kind = StarKind::Task;
  StarStatus status = StarStatus::Planned;
  std::string note;   // a line or two under the title
  std::string open;   // a link, file or folder that opens when she double-clicks it
  float lon = 0, lat = 0;  // degrees, when pinned
  bool pinned = false;     // its way round the centre was set (dragged, or given); else worked out
  // Worked out by MindMap::layout (not saved):
  Vec3 pos;           // round the centre (the origin), before the globe turns
  int depth = 0;      // 0: a base (nothing it's part of); 1: part of a base ...
  int parent = -1;    // the star it's part of
};

struct StarLink {
  std::string from, to;
  LinkKind kind = LinkKind::Relates;
};

// Directions and degrees: lon 0 is -z (ahead), lon 90 is +x; lat 90 is +y.
Vec3 dir_of(float lon_deg, float lat_deg);
void lon_lat_of(Vec3 dir, float& lon_deg, float& lat_deg);

struct MindMap {
  std::vector<Star> stars;
  std::vector<StarLink> links;

  int find(const std::string& id) const;  // -1 if none
  std::string to_json() const;             // one star or link a line, for people and agents to edit by hand
  bool from_json(const std::string& text, std::string* err = nullptr);  // false (and nothing changed) if it isn't one
  // Every star's depth, parent and place (see the top of this file). Call after any change.
  void layout();
  std::string new_id(const std::string& title) const;  // from the title, made unique
  // A link between two stars (either way round counts as the same pair): added, or taken away if it's there.
  // Returns true if it's there now.
  bool toggle_link(const std::string& from, const std::string& to, LinkKind kind);
  void remove_star(const std::string& id);  // and its links
  // The star a ray meets first (its glow, a little bigger than the star), the globe turned by `spin`, or -1.
  int pick(const Ray& ray, Quat spin = {}, float* t = nullptr) const;
  float outer() const;  // the farthest star from the centre (kMindCore if none)
  float shell_of(int i) const { return length(stars[size_t(i)].pos); }
};

// The space's geometry, the globe turned by `spin` and seen with the camera's right and up (stars face you): each
// star shaped by its kind and coloured by its status, its glow, and a ring round the one hovered and the one
// chosen. Textures: "white", "glow", "ring" (the renderer makes those).
Scene mind_scene(const MindMap& m, int hovered, int chosen, Quat spin, Vec3 cam_right, Vec3 cam_up);

// A line to draw as a beam, brighter towards `to`.
struct MindLine {
  Vec3 from, to;
  float width = 0.1f;
  float rgba[4] = {1, 1, 1, 1};
};
// The links as arcs through the space (a few segments each, stopping at the stars' edges), and faint rings
// marking the innermost shell.
std::vector<MindLine> mind_lines(const MindMap& m, int hovered, Quat spin);

// The door's routes, for agents:
//   GET  /mind                       the map (as the file has it)
//   POST /mind/star   {id?, title, kind?, status?, note?, open?, lon?, lat?, part_of?}   adds one, or changes the
//                     one with that id (only the fields given). part_of makes it a part of that star (one layer
//                     further out, beside it).
//   POST /mind/link   {from, to, kind?, remove?}   links two stars (or takes the link away)
//   POST /mind/remove {id}           takes a star away, with its links
// Returns nothing for any other path. `changed` is set when the map changed (save it).
std::optional<AgentReply> mind_handle(MindMap& m, const AgentRequest& req, bool& changed);

// A first map, for when there's no file yet: what FullImmersion is made of, as it stood on 2026-12-01.
MindMap starter_mind();

}  // namespace fi
