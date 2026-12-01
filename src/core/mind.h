// The mind space: Milk's projects, their subtasks and her goals as stars on a huge board, linked to show how they
// relate, each coloured by how it stands. Home (with the room's keyboard) or Ctrl+Alt+Home flies her there.
//
// The map is a file anyone can write: %APPDATA%\FullImmersion\mind.json. Milk edits it in the space itself (drag
// a star, Ctrl+drag one star onto another to link them, right-click for the rest) or in a text editor; agents
// write the file too, or go through the door (GET /mind, POST /mind/star, /mind/link, /mind/remove). The app
// reads the file again whenever it changes on disk.
//
//   {"stars": [{"id": "fullimmersion", "title": "FullImmersion", "kind": "project", "status": "active",
//               "x": 0, "z": 0, "note": "My second brain", "open": "https://..."}, ...],
//    "links": [{"from": "tv", "to": "fullimmersion", "kind": "part"}, ...]}
//
// x and z are metres on the board (x right, z towards you, looking down with north up). A star with no x and z
// is placed by itself: near what it's part of, else on a ring round the middle.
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
constexpr float kStarHeight = 0.6f;  // stars float this high over the board; their labels lie on it

struct Star {
  std::string id;     // short and unique; links use it
  std::string title;
  StarKind kind = StarKind::Task;
  StarStatus status = StarStatus::Planned;
  std::string note;   // a line or two under the title
  std::string open;   // a link, file or folder that opens when she double-clicks it
  float x = 0, z = 0;
  bool placed = false;  // false: x and z weren't given; laid out by place_unplaced (and then saved)
  Vec3 core() const { return {x, kStarHeight, z}; }
};

struct StarLink {
  std::string from, to;
  LinkKind kind = LinkKind::Relates;
};

struct MindMap {
  std::vector<Star> stars;
  std::vector<StarLink> links;

  int find(const std::string& id) const;  // -1 if none
  std::string to_json() const;             // one star or link a line, for people and agents to edit by hand
  bool from_json(const std::string& text, std::string* err = nullptr);  // false (and nothing changed) if it isn't one
  // Places every star that hasn't a spot: beside what it's part of (round it, clear of its other parts), else
  // on a ring round the middle. Returns how many it placed.
  int place_unplaced();
  std::string new_id(const std::string& title) const;  // from the title, made unique
  // A link between two stars (either way round counts as the same pair): added, or taken away if it's there.
  // Returns true if it's there now.
  bool toggle_link(const std::string& from, const std::string& to, LinkKind kind);
  void remove_star(const std::string& id);  // and its links
  // The star a ray meets first (its glow, a little bigger than the star), or -1.
  int pick(const Ray& ray, float* t = nullptr) const;
  // The middle and size of everything: what a view fits to see the lot.
  void bounds(float& cx, float& cz, float& half) const;
};

// The space's geometry: the stars (each kind its shape, coloured by its status), their glow on the board, and a
// ring round the one hovered and the one chosen. Textures: "white", "glow", "ring" (the renderer makes those).
Scene mind_scene(const MindMap& m, int hovered, int chosen);

// A link as a line from star to star (stopping at their edges): to draw as a beam, brighter towards `to`.
struct MindLine {
  Vec3 from, to;
  float width = 0.1f;
  float rgba[4] = {1, 1, 1, 1};
};
std::vector<MindLine> mind_lines(const MindMap& m, int hovered);

// The door's routes, for agents:
//   GET  /mind                       the map (as the file has it)
//   POST /mind/star   {id?, title, kind?, status?, note?, open?, x?, z?, part_of?}   adds one, or changes the
//                     one with that id (only the fields given). part_of links it as a part of that star.
//   POST /mind/link   {from, to, kind?, remove?}   links two stars (or takes the link away)
//   POST /mind/remove {id}           takes a star away, with its links
// Returns nothing for any other path. `changed` is set when the map changed (save it).
std::optional<AgentReply> mind_handle(MindMap& m, const AgentRequest& req, bool& changed);

// A first map, for when there's no file yet: what FullImmersion is made of, as it stood on 2026-12-01.
MindMap starter_mind();

}  // namespace fi
