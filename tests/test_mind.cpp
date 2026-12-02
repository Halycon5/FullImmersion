// The mind space's core: the map file read and written, stars placed, links toggled, the door's routes.
#include "core/mind.h"
#include <cmath>
#include <cstdio>

using namespace fi;

static int g_failed = 0, g_checks = 0;
#define CHECK(cond)                                               \
  do {                                                            \
    ++g_checks;                                                   \
    if (!(cond)) {                                                \
      ++g_failed;                                                 \
      std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
    }                                                             \
  } while (0)

static void test_words() {
  CHECK(status_of("in_progress") == StarStatus::Active);
  CHECK(status_of("In Progress") == StarStatus::Active);
  CHECK(status_of("on-hold") == StarStatus::Waiting);
  CHECK(status_of("merged") == StarStatus::Done);
  CHECK(status_of("whatever", StarStatus::Idea) == StarStatus::Idea);
  CHECK(kind_of("subtask") == StarKind::Task);
  CHECK(kind_of("goal") == StarKind::Goal);
  CHECK(link_kind_of("part of") == LinkKind::Part);
  CHECK(link_kind_of("blocked_by") == LinkKind::Needs);
  for (int s = 0; s <= int(StarStatus::Dropped); ++s) CHECK(status_of(name_of(StarStatus(s))) == StarStatus(s));
}

static float dist(const Star& a, const Star& b) { return length(a.pos - b.pos); }

static void test_file() {
  MindMap m;
  std::string err;
  CHECK(!m.from_json("[1, 2]", &err));
  CHECK(!m.from_json("{\"links\": []}", &err));
  const char* text = R"({"stars": [
    {"id": "a", "title": "Alpha", "kind": "project", "status": "active", "lon": 90, "lat": 0},
    {"title": "Beta Two!", "status": "blocked", "note": "stuck on a", "open": "C:\\x", "x": 3, "z": 4},
    {"id": "a", "title": "dup"},
    {"id": "c"}
  ], "links": [{"from": "beta-two", "to": "a", "kind": "part"}, {"from": "c", "to": "c"}]})";
  CHECK(m.from_json(text, &err));
  CHECK(m.stars.size() == 3);
  CHECK(m.find("beta-two") == 1);
  CHECK(m.stars[0].pinned && !m.stars[1].pinned);
  CHECK(m.stars[1].status == StarStatus::Blocked && m.stars[1].open == "C:\\x");
  CHECK(m.stars[2].title == "c");
  CHECK(m.links.size() == 1);  // the self-link is dropped
  // Alpha is a base, pinned to the right: on the innermost shell, that way.
  const Star& a = m.stars[0];
  CHECK(a.depth == 0 && a.parent < 0);
  CHECK(length(a.pos) >= kMindCore && length(a.pos) < kMindCore + 6);
  CHECK(a.pos.x > kMindCore * 0.99f);
  // Beta is part of Alpha: one layer out, near it.
  const Star& b = m.stars[1];
  CHECK(b.depth == 1 && b.parent == 0);
  CHECK(length(b.pos) > length(a.pos) + 10 && length(b.pos) < length(a.pos) + 21);
  CHECK(dist(a, b) < 40);
  // The same every time: no randomness between runs.
  MindMap again;
  again.from_json(text);
  CHECK(length(again.stars[1].pos - b.pos) < 1e-4f);
  // Round trip: only pinned stars keep a way round; the old x and z are gone.
  MindMap back;
  CHECK(back.from_json(m.to_json(), &err));
  CHECK(back.stars.size() == 3 && back.links.size() == 1);
  CHECK(back.to_json() == m.to_json());
  CHECK(m.to_json().find("\"x\"") == std::string::npos);
  CHECK(m.to_json().find("\"lon\": 90") != std::string::npos);
  // A loop of parts doesn't hang: it's cut where it closes.
  MindMap loop;
  CHECK(loop.from_json(R"({"stars": [{"id": "p"}, {"id": "q"}], "links": [{"from": "p", "to": "q", "kind": "part"},
                       {"from": "q", "to": "p", "kind": "part"}]})"));
  CHECK((loop.stars[0].depth == 0) != (loop.stars[1].depth == 0));
}

static void test_edits() {
  MindMap m = starter_mind();
  CHECK(m.stars.size() > 10);
  // Nothing in the middle; every star at least on the innermost shell; deeper is further out than its parent.
  for (auto& s : m.stars) {
    CHECK(length(s.pos) >= kMindCore - 0.01f);
    if (s.parent >= 0) CHECK(length(s.pos) > length(m.stars[size_t(s.parent)].pos) + 9);
  }
  CHECK(m.stars[size_t(m.find("vr-mind"))].depth == 2);
  // Stars stand clear of each other.
  for (size_t i = 0; i < m.stars.size(); ++i)
    for (size_t j = i + 1; j < m.stars.size(); ++j) CHECK(dist(m.stars[i], m.stars[j]) > 5.0f);
  CHECK(m.new_id("Mind space") == "mind-space-2");
  CHECK(m.new_id("***") == "star");
  size_t links = m.links.size();
  CHECK(m.toggle_link("tv", "shops", LinkKind::Relates));
  CHECK(m.links.size() == links + 1);
  CHECK(!m.toggle_link("shops", "tv", LinkKind::Needs));  // either way round: the same pair, taken away
  CHECK(m.links.size() == links);
  CHECK(!m.toggle_link("tv", "nobody", LinkKind::Relates));
  m.remove_star("fullimmersion");
  CHECK(m.find("fullimmersion") < 0);
  for (auto& l : m.links) CHECK(l.from != "fullimmersion" && l.to != "fullimmersion");
  CHECK(m.stars[size_t(m.find("tv"))].depth == 0);  // its parts are bases now

  // Picking, with the globe turned a quarter round.
  MindMap p;
  p.from_json(R"({"stars": [{"id": "a", "lon": 0, "lat": 0}, {"id": "b", "lon": 90, "lat": 0}]})");
  Quat q = quat_axis_angle({0, 1, 0}, kPi / 2);  // turns +x (b) to -z
  Vec3 at = rotate(q, p.stars[1].pos);
  CHECK(at.z < -kMindCore * 0.9f);
  CHECK(p.pick({{at.x, at.y, 0}, {0, 0, -1}}, q) == 1);
  CHECK(p.pick({{0, 30, 0}, {0, 1, 0}}, q) == -1);
  // Directions and back.
  float lo, la;
  lon_lat_of(dir_of(123, -40), lo, la);
  CHECK(std::fabs(lo - 123) < 0.01f && std::fabs(la + 40) < 0.01f);
}

static void test_door() {
  MindMap m;
  m.from_json(R"({"stars": [{"id": "a", "title": "A"}]})");
  bool changed = false;
  CHECK(!mind_handle(m, {"GET", "/scene", {}, "", "x"}, changed));
  auto r = mind_handle(m, {"GET", "/mind", {}, "", "x"}, changed);
  CHECK(r && r->status == 200 && r->body.find("\"a\"") != std::string::npos);
  r = mind_handle(m, {"POST", "/mind/star", {}, R"({"title": "Write tests", "status": "doing", "part_of": "a"})", "x"},
                  changed);
  CHECK(r && r->status == 200 && changed);
  CHECK(r->body.find("write-tests") != std::string::npos);
  int i = m.find("write-tests");
  CHECK(i >= 0 && m.stars[size_t(i)].status == StarStatus::Active && m.stars[size_t(i)].depth == 1);
  CHECK(m.links.size() == 1 && m.links[0].kind == LinkKind::Part);
  changed = false;
  r = mind_handle(m, {"POST", "/mind/star", {}, R"({"id": "write-tests", "status": "done"})", "x"}, changed);
  CHECK(r && r->status == 200 && changed && m.stars[size_t(m.find("write-tests"))].status == StarStatus::Done);
  CHECK(m.stars[size_t(m.find("write-tests"))].title == "Write tests");
  r = mind_handle(m, {"POST", "/mind/star", {}, R"({"title": "x", "part_of": "nope"})", "x"}, changed);
  CHECK(r && r->status == 400);
  r = mind_handle(m, {"POST", "/mind/link", {}, R"({"from": "a", "to": "write-tests", "kind": "needs"})", "x"}, changed);
  CHECK(r && r->status == 200 && m.links.size() == 1 && m.links[0].kind == LinkKind::Needs);
  r = mind_handle(m, {"POST", "/mind/link", {}, R"({"from": "a", "to": "write-tests", "remove": true})", "x"}, changed);
  CHECK(r && r->status == 200 && m.links.empty());
  r = mind_handle(m, {"POST", "/mind/remove", {}, R"({"id": "write-tests"})", "x"}, changed);
  CHECK(r && r->status == 200 && m.stars.size() == 1);
  r = mind_handle(m, {"POST", "/mind/star", {}, "not json", "x"}, changed);
  CHECK(r && r->status == 400);
}

static void test_drawing() {
  MindMap m = starter_mind();
  Scene sc = mind_scene(m, 0, 1, {}, {1, 0, 0}, {0, 1, 0});
  CHECK(!sc.indices.empty() && sc.indices.size() % 3 == 0);
  uint32_t total = 0;
  for (auto& b : sc.batches) {
    total += b.count;
    CHECK(b.texture == "white" || b.texture == "glow" || b.texture == "ring");
  }
  CHECK(total == sc.indices.size());
  bool in_range = true;
  for (uint32_t i : sc.indices) in_range &= i < sc.vertices.size();
  CHECK(in_range);
  auto lines = mind_lines(m, -1, {});
  CHECK(lines.size() > m.links.size());
  // No line passes inside the innermost shell (the centre stays clear).
  bool clear = true;
  for (auto& l : lines) clear &= length(l.from) > kMindCore * 0.95f && length(l.to) > kMindCore * 0.95f;
  CHECK(clear);
}

int main() {
  test_words();
  test_file();
  test_edits();
  test_door();
  test_drawing();
  std::printf("%d checks, %d failed\n", g_checks, g_failed);
  return g_failed ? 1 : 0;
}
