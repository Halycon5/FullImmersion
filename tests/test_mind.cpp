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

static void test_file() {
  MindMap m;
  std::string err;
  CHECK(!m.from_json("[1, 2]", &err));
  CHECK(!m.from_json("{\"links\": []}", &err));
  const char* text = R"({"stars": [
    {"id": "a", "title": "Alpha", "kind": "project", "status": "active", "x": 1.5, "z": -2},
    {"title": "Beta Two!", "status": "blocked", "note": "stuck on a", "open": "C:\\x"},
    {"id": "a", "title": "dup"},
    {"id": "c"}
  ], "links": [{"from": "beta-two", "to": "a", "kind": "part"}, {"from": "c", "to": "c"}]})";
  CHECK(m.from_json(text, &err));
  CHECK(m.stars.size() == 3);
  CHECK(m.find("beta-two") == 1);
  CHECK(m.stars[0].placed && m.stars[0].x == 1.5f && m.stars[0].z == -2);
  CHECK(!m.stars[1].placed);
  CHECK(m.stars[1].status == StarStatus::Blocked && m.stars[1].open == "C:\\x");
  CHECK(m.stars[2].title == "c");
  CHECK(m.links.size() == 1);  // the self-link is dropped
  CHECK(m.place_unplaced() == 2);
  // Beta is part of Alpha: it sits near it.
  float dx = m.stars[1].x - m.stars[0].x, dz = m.stars[1].z - m.stars[0].z;
  float d = std::sqrt(dx * dx + dz * dz);
  CHECK(d > 6 && d < 16);
  // Round trip.
  MindMap back;
  CHECK(back.from_json(m.to_json(), &err));
  CHECK(back.stars.size() == 3 && back.links.size() == 1);
  CHECK(back.stars[1].placed && std::fabs(back.stars[1].x - m.stars[1].x) < 0.01f);
  CHECK(back.stars[1].note == "stuck on a");
  CHECK(back.to_json() == m.to_json());
}

static void test_edits() {
  MindMap m = starter_mind();
  CHECK(m.stars.size() > 10);
  for (auto& s : m.stars) CHECK(s.placed);
  // Every pair of stars has room for their labels.
  for (size_t i = 0; i < m.stars.size(); ++i)
    for (size_t j = i + 1; j < m.stars.size(); ++j) {
      float dx = m.stars[i].x - m.stars[j].x, dz = m.stars[i].z - m.stars[j].z;
      CHECK(std::sqrt(dx * dx + dz * dz) > 7.0f);
    }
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

  // Picking from above.
  MindMap p;
  p.from_json(R"({"stars": [{"id": "a", "x": 0, "z": 0}, {"id": "b", "x": 20, "z": 0}]})");
  CHECK(p.pick({{20, 30, 0.2f}, {0, -1, 0}}) == 1);
  CHECK(p.pick({{10, 30, 0}, {0, -1, 0}}) == -1);
}

static void test_door() {
  MindMap m;
  m.from_json(R"({"stars": [{"id": "a", "title": "A", "x": 0, "z": 0}]})");
  bool changed = false;
  CHECK(!mind_handle(m, {"GET", "/scene", {}, "", "x"}, changed));
  auto r = mind_handle(m, {"GET", "/mind", {}, "", "x"}, changed);
  CHECK(r && r->status == 200 && r->body.find("\"a\"") != std::string::npos);
  r = mind_handle(m, {"POST", "/mind/star", {}, R"({"title": "Write tests", "status": "doing", "part_of": "a"})", "x"},
                  changed);
  CHECK(r && r->status == 200 && changed);
  CHECK(r->body.find("write-tests") != std::string::npos);
  int i = m.find("write-tests");
  CHECK(i >= 0 && m.stars[size_t(i)].status == StarStatus::Active && m.stars[size_t(i)].placed);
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
  Scene sc = mind_scene(m, 0, 1);
  CHECK(!sc.indices.empty() && sc.indices.size() % 3 == 0);
  uint32_t total = 0;
  for (auto& b : sc.batches) {
    total += b.count;
    CHECK(b.texture == "white" || b.texture == "glow" || b.texture == "ring");
  }
  CHECK(total == sc.indices.size());
  for (uint32_t i : sc.indices) CHECK(i < sc.vertices.size());
  auto lines = mind_lines(m, -1);
  CHECK(lines.size() == m.links.size());
  for (auto& l : lines) CHECK(l.from.y == kStarHeight && l.to.y == kStarHeight);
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
