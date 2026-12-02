// The room's core, tested without a window: picking, placing, layouts, finding windows again.
#include "core/json.h"
#include "core/agents.h"
#include "core/room.h"
#include "core/scene.h"
#include "core/map.h"
#include "core/mover.h"
#include "core/body.h"
#include "core/live.h"
#include "core/phone.h"
#include "core/crowd.h"
#include "core/nav.h"
#include "core/tasks.h"
#include "core/hot.h"
#include "core/spawn.h"
#include <cstring>
#include <cstdio>
#include <cmath>

using namespace fi;

static int g_failed = 0, g_checks = 0;
#define CHECK(cond)                                                     \
  do {                                                                  \
    ++g_checks;                                                         \
    if (!(cond)) {                                                      \
      ++g_failed;                                                       \
      std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);       \
    }                                                                   \
  } while (0)
static bool near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) < eps; }

static void test_pick_straight_ahead() {
  Room room;
  Panel p;
  p.width = 1.6f;
  p.aspect = 0.5f;  // 1.6 x 0.8 m, 1.4 m ahead
  room.panels.push_back(p);
  auto h = room.pick({{0, 0, 0}, {0, 0, -1}});
  CHECK(h && h->panel == 0 && near(h->u, 0.5f) && near(h->v, 0.5f) && near(h->t, 1.4f));
  // The top left corner, aimed at from the eye.
  auto c = room.pick({{0, 0, 0}, normalize({-0.79f, 0.39f, -1.4f})});
  CHECK(c && c->u < 0.02f && c->v < 0.02f);
  // Just outside to the right misses.
  CHECK(!room.pick({{0, 0, 0}, normalize({0.82f, 0, -1.4f})}));
  // Behind you misses.
  CHECK(!room.pick({{0, 0, 0}, {0, 0, 1}}));
}

static void test_pick_turned_and_nearest() {
  Room room;
  Panel right;
  right.yaw = kPi / 2;  // to your right, at +x
  right.distance = 2;
  room.panels.push_back(right);
  Panel front_near, front_far;
  front_near.distance = 1;
  front_far.distance = 3;
  front_far.width = 4;
  room.panels.push_back(front_far);
  room.panels.push_back(front_near);
  auto h = room.pick({{0, 0, 0}, {1, 0, 0}});
  CHECK(h && h->panel == 0 && near(h->u, 0.5f) && near(h->t, 2));
  // u grows to the right as you look at it: a little forward of +x is the panel's left side.
  auto l = room.pick({{0, 0, 0}, normalize({1, 0, -0.1f})});
  CHECK(l && l->panel == 0 && l->u < 0.5f);
  auto f = room.pick({{0, 0, 0}, {0, 0, -1}});
  CHECK(f && f->panel == 2);
}

static void test_pick_handle() {
  Room room;
  Panel p;  // 1 m wide, 0.5625 m tall, 1.4 m ahead
  room.panels.push_back(p);
  float y = -p.panel_height() / 2 - Panel::kHandleGap - Panel::kHandleHeight / 2;
  auto h = room.pick({{0, 0, 0}, normalize({0, y, -1.4f})});
  CHECK(h && h->panel == 0 && h->handle);
  auto picture = room.pick({{0, 0, 0}, normalize({0, 0.1f, -1.4f})});
  CHECK(picture && !picture->handle);
  // Beside the handle, below the panel: nothing.
  CHECK(!room.pick({{0, 0, 0}, normalize({0.4f, y, -1.4f})}));
}

static void test_camera_round_trip() {
  Camera cam;
  cam.yaw = 0.4f;
  cam.pitch = -0.2f;
  float px, py;
  Ray r = cam.ray(300, 200, 1920, 1080);
  CHECK(cam.project(r.dir * 3.0f, 1920, 1080, px, py) && near(px, 300, 0.01f) && near(py, 200, 0.01f));
  CHECK(!cam.project(cam.look() * -1.0f, 1920, 1080, px, py));
  // A pixel aimed at a panel's point picks that point back.
  Room room;
  Panel p;
  p.yaw = 0.3f;
  room.panels.push_back(p);
  room.camera = cam;
  CHECK(cam.project(point_on(p, 0.25f, 0.75f), 1920, 1080, px, py));
  auto h = room.pick(cam.ray(px, py, 1920, 1080));
  CHECK(h && !h->handle && near(h->u, 0.25f, 0.01f) && near(h->v, 0.75f, 0.01f));
  CHECK(cam.project(handle_point(p), 1920, 1080, px, py));
  auto hh = room.pick(cam.ray(px, py, 1920, 1080));
  CHECK(hh && hh->handle);
}

static void test_place_on_ray() {
  float yaw, height;
  Room::place_on_ray({{0, 0, 0}, normalize({1, 0, -1})}, 2, yaw, height);
  CHECK(near(yaw, kPi / 4) && near(height, 0));
  Room::place_on_ray({{0, 0, 0}, normalize({0, 1, -2})}, 2, yaw, height);
  CHECK(near(yaw, 0) && near(height, 1));
  Panel p;
  p.yaw = 0.3f;
  p.height = -0.2f;
  Room room;
  room.panels.push_back(p);
  // A panel put back on the ray through its own middle lands where it was.
  Room::place_on_ray({{0, 0, 0}, normalize(p.centre())}, p.distance, yaw, height);
  CHECK(near(yaw, 0.3f) && near(height, -0.2f));
}

static void test_place_from_a_hand() {
  // A hand 0.3 m right and 0.4 m down, pointing straight ahead: the panel lands ahead of the hand.
  float yaw, height;
  Room::place_on_ray({{0.3f, -0.4f, 0}, {0, 0, -1}}, 2, yaw, height);
  Vec3 at{std::sin(yaw) * 2, height, -std::cos(yaw) * 2};
  CHECK(near(at.x, 0.3f) && near(at.y, -0.4f) && at.z < 0);
  // A hand ray rotated by a quaternion, checked against the plain direction.
  Quat q = quat_axis_angle({0, 1, 0}, -kPi / 2);  // turned right
  Vec3 d = rotate(q, {0, 0, -1});
  CHECK(near(d.x, 1) && near(d.z, 0));
}

static void test_place_new_steps_aside() {
  Room room;
  Panel a;
  room.place_new(a);
  room.panels.push_back(a);
  Panel b;
  room.place_new(b);
  CHECK(near(a.yaw, 0) && b.yaw > 0.1f);
}

static void test_snap() {
  // Two panels side by side facing you, a little apart and a little off level: the second snaps flush and level.
  std::vector<Panel> ps(2);
  ps[0].width = ps[1].width = 1;
  ps[1].anchor = ps[0].anchor;
  ps[1].set_pose({1.05f, 0.04f, -1.4f}, {0, 0, 1});
  ps[0].set_pose({0, 0, -1.4f}, {0, 0, 1});
  CHECK(snap_to_panels(ps, 1));
  Vec3 c = ps[1].centre();
  CHECK(std::fabs(c.x - 1.006f) < 1e-3f && std::fabs(c.y) < 1e-3f && std::fabs(c.z + 1.4f) < 1e-3f);
  // Under it, nearly lined up on the left: under it, left edges together.
  ps[1].width = 0.6f;
  ps[1].set_pose({-0.15f, -(0.5f * 9 / 16 + 0.3f * 9 / 16) - 0.05f, -1.4f}, {0, 0, 1});
  CHECK(snap_to_panels(ps, 1));
  c = ps[1].centre();
  CHECK(std::fabs(c.x + 0.2f) < 1e-3f && std::fabs(c.y + (0.5f + 0.3f) * 9 / 16 + 0.006f) < 1e-3f);
  // Far off, or turned away: left alone.
  ps[1].set_pose({3, 0, -1.4f}, {0, 0, 1});
  CHECK(!snap_to_panels(ps, 1));
  ps[1].set_pose({1.05f, 0, -1.4f}, {1, 0, 0});
  CHECK(!snap_to_panels(ps, 1));
  // On a table: face up, its top away from you, picked from above, snapping to another on the table.
  std::vector<Panel> t(2);
  t[0].set_pose({0, -0.5f, -1}, {0, 1, 0}, {0, 0, -1});
  CHECK(near(t[0].pitch, kPi / 2) && dot(t[0].up(), {0, 0, -1}) > 0.999f && dot(t[0].out(), {0, 1, 0}) > 0.999f);
  Room tr;
  tr.panels = {t[0]};
  auto th = tr.pick({{0, 0.5f, -1}, {0, -1, 0}});
  CHECK(th && near(th->u, 0.5f) && near(th->v, 0.5f));
  th = tr.pick({{0.3f, 0.5f, -1.1f}, {0, -1, 0}});  // right of the middle, nearer its top
  CHECK(th && th->u > 0.75f && th->v < 0.5f);
  t[1].set_pose({1.04f, -0.5f, -1.02f}, {0, 1, 0}, {0, 0, -1});
  CHECK(snap_to_panels(t, 1) && std::fabs(t[1].centre().x - 1.006f) < 1e-3f && std::fabs(t[1].centre().z + 1) < 1e-3f);
  // Overhead, face down: its top beyond your head.
  t[1].set_pose({0, 2, -0.2f}, {0, -1, 0}, {0, 0, -1});
  CHECK(near(t[1].pitch, -kPi / 2) && dot(t[1].up(), {0, 0, -1}) > 0.999f);
  // Saved and loaded, still lying down.
  tr.panels[0].exe = "x.exe";
  Room tb;
  CHECK(tb.from_json(tr.to_json()) && near(tb.panels[0].pitch, kPi / 2) && length(tb.panels[0].centre() - t[0].centre()) < 1e-3f);
  // set_pose keeps where it's put and which way it faces.
  ps[1].set_pose({2, 1, 3}, {-1, 0, 0});
  CHECK(length(ps[1].centre() - Vec3{2, 1, 3}) < 1e-4f && dot(ps[1].forward(), {1, 0, 0}) > 0.999f);
}

static void test_tidy() {
  // Nine screens scattered round: tidied into rows ahead, facing you, none overlapping, the order kept.
  std::vector<Panel> ps(9);
  for (int i = 0; i < 9; ++i) {
    ps[i].width = 0.8f;
    ps[i].set_pose({float(i) - 4, float(i % 3) - 1, -2.0f - float(i % 2)}, {0.3f, 0.5f, 1});
  }
  Vec3 eye{0.5f, 0.1f, 0.2f};
  tidy(ps, eye, 0.3f);
  for (auto& p : ps) {
    CHECK(near(p.pitch, 0) && length(p.anchor - eye) < 1e-5f);
    Vec3 d = p.centre() - eye;
    CHECK(dot(p.out(), normalize(Vec3{-d.x, 0, -d.z})) > 0.99f);  // facing you
    float a = std::atan2(d.x, -d.z) - 0.3f;
    CHECK(std::fabs(a) < 1.3f);  // ahead
  }
  for (auto& p : ps)  // the leftmost stays on the left of its row
    if (near(p.height, ps[0].height)) CHECK(ps[0].yaw <= p.yaw + 1e-5f);
  for (size_t i = 0; i < ps.size(); ++i)
    for (size_t j = i + 1; j < ps.size(); ++j) {
      bool same_row = near(ps[i].height, ps[j].height);
      if (same_row) CHECK(std::fabs(ps[i].yaw - ps[j].yaw) * 1.7f >= 0.8f + 0.04f);
      else CHECK(std::fabs(ps[i].height - ps[j].height) >= 0.45f);
    }
  CHECK(near(ps[0].height, 0) && ps[8].height > 0.4f);  // more than fits in a row: a second row above
}

static void test_open_anywhere() {
  // Away from the desk, turned round: a new panel is in front of you, facing you.
  Room room;
  room.camera.pos = {5, 0.3f, 7};
  room.camera.yaw = kPi / 2;  // looking along +x
  Panel p;
  room.place_new(p);
  Vec3 c = p.centre();
  CHECK(near(c.x, 5 + p.distance) && near(c.z, 7) && near(c.y, 0.3f));
  Vec3 to_you = room.camera.pos - c;
  CHECK(dot(p.forward() * -1.0f, normalize(Vec3{to_you.x, 0, to_you.z})) > 0.99f);
  // Seen from there, it's picked straight ahead.
  auto hit = room.pick({room.camera.pos, {1, 0, 0}});
  CHECK(!hit);  // not yet in the room's list
  room.panels.push_back(p);
  hit = room.pick({room.camera.pos, {1, 0, 0}});
  CHECK(hit && near(hit->u, 0.5f) && near(hit->v, 0.5f));
  // Anchored somewhere else, it stays put, and now faces there.
  room.panels[0].anchor_at({5, 0.3f, 9});
  CHECK(length(room.panels[0].centre() - c) < 1e-4f);
  // And it survives a save.
  Room back;
  room.panels[0].exe = "x.exe";
  CHECK(back.from_json(room.to_json()) && back.panels.size() == 1 && length(back.panels[0].centre() - c) < 1e-3f);
}

// A two-bone body as the converter writes it: hips at 1 m, a head 0.6 m above; a vertex on each.
static std::string tiny_fibody() {
  std::string b = "FIBD";
  auto u32 = [&](uint32_t v) { b.append((const char*)&v, 4); };
  auto f32 = [&](float v) { b.append((const char*)&v, 4); };
  u32(1), u32(2), u32(2), u32(3), u32(1);
  auto joint = [&](int parent, float ty, float wy, const char* name) {
    int32_t p = parent;
    b.append((const char*)&p, 4);
    float trs[10] = {0, ty, 0, 0, 0, 0, 1, 1, 1, 1};
    for (float f : trs) f32(f);
    float ib[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, -wy, 0, 1};
    for (float f : ib) f32(f);
    uint16_t n = uint16_t(std::strlen(name));
    b.append((const char*)&n, 2);
    b += name;
  };
  joint(-1, 1.0f, 1.0f, "hips");
  joint(0, 0.6f, 1.6f, "head");
  auto vert = [&](float x, float y, float z, uint16_t j) {
    float f[8] = {x, y, z, 0, 0, 1, 0, 0};
    for (float v : f) f32(v);
    uint16_t js[4] = {j, 0, 0, 0};
    b.append((const char*)js, 8);
    float w[4] = {1, 0, 0, 0};
    for (float v : w) f32(v);
  };
  vert(0, 1.0f, 0.2f, 0);  // on the hips, a little ahead (the model faces +z)
  vert(0, 1.7f, 0, 1);     // on the head
  u32(0), u32(1), u32(0);
  u32(0), u32(3);
  float rgba[4] = {1, 1, 1, 1};
  for (float f : rgba) f32(f);
  uint16_t n = 4;
  b.append((const char*)&n, 2);
  b += "core";
  return b;
}

static void test_body() {
  BodyModel m;
  std::string err;
  CHECK(m.read(tiny_fibody(), err));
  CHECK(m.bone("head") == 1 && m.bone("tail") == -1);
  CHECK(!BodyModel{}.read("FIBD", err));
  Body body;
  body.set_model(m);
  BodyPose p;
  p.feet = {3, -1.6f, 4};
  p.yaw = kPi / 2;  // facing +x
  p.first_person = false;
  body.update(p);
  const auto& v = body.vertices();
  // Its front is where you face, its feet where yours are.
  CHECK(near(v[0].px, 3.2f) && near(v[0].py, -0.6f) && near(v[0].pz, 4));
  CHECK(near(v[1].py, 0.1f));
  CHECK(v[0].nx > 0.99f);
  // In first person the head folds away into the neck.
  p.first_person = true;
  body.update(p);
  CHECK(near(body.vertices()[1].py, -0.6f + 0.6f, 0.01f));
  // Walking at 1.4 m/s for 10 s lands a foot every step: about 1.4 * 10 / 0.7 of them.
  p.speed = 1.4f;
  p.dt = 1.0f / 60;
  int steps = 0;
  for (int i = 0; i < 600; ++i) steps += body.update(p);
  CHECK(steps >= 17 && steps <= 23);
}

static void test_json_round_trip() {
  Room room;
  room.camera.yaw = 0.25f;
  room.camera.pitch = -0.1f;
  Panel p;
  p.exe = "chrome.exe";
  p.title = "Tab \"one\" \\ ü";
  p.yaw = -0.5f;
  p.height = 0.3f;
  p.width = 1.25f;
  p.aspect = 0.5625f;
  p.window = 1234;  // never saved: handles don't outlive a session
  room.panels.push_back(p);
  Room back;
  CHECK(back.from_json(room.to_json()));
  CHECK(back.panels.size() == 1);
  if (!back.panels.empty()) {
    auto& q = back.panels[0];
    CHECK(q.exe == "chrome.exe" && q.title == p.title && q.window == 0);
    CHECK(near(q.yaw, -0.5f) && near(q.height, 0.3f) && near(q.width, 1.25f) && near(q.aspect, 0.5625f));
  }
  CHECK(near(back.camera.yaw, 0.25f) && near(back.camera.pitch, -0.1f));
  Room empty;
  CHECK(back.from_json(empty.to_json()) && back.panels.empty());
}

static void test_json_rejects() {
  Room room;
  room.panels.push_back(Panel{});
  CHECK(!room.from_json("{"));
  CHECK(!room.from_json("{\"version\": 2}"));
  CHECK(!room.from_json("[1,2]"));
  CHECK(!room.from_json("{\"version\": 1} trailing"));
  CHECK(room.panels.size() == 1);  // untouched by a bad layout
  json::Value v;
  CHECK(json::parse("{\"a\": [1, -2.5e2, true, null, \"\\u00e9\\ud83e\\udd8a\"]}", v));
  CHECK(v.get("a") && v.get("a")->a.size() == 5 && v.get("a")->a[1].n == -250);
  CHECK(v.get("a")->a[4].s == "\xC3\xA9\xF0\x9F\xA6\x8A");
}

static void test_reattach() {
  std::vector<Panel> panels(3);
  panels[0].exe = "notepad.exe";
  panels[0].title = "b.txt - Notepad";
  panels[1].exe = "notepad.exe";
  panels[1].title = "gone.txt - Notepad";
  panels[2].exe = "discord.exe";
  panels[2].title = "Discord";
  std::vector<OpenWindow> open = {{10, "notepad.exe", "a.txt - Notepad"},
                                  {11, "notepad.exe", "b.txt - Notepad"},
                                  {12, "chrome.exe", "x"}};
  int n = reattach(panels, open);
  CHECK(n == 2);
  CHECK(panels[0].window == 11);  // the exact title wins over the first of its program
  CHECK(panels[1].window == 10 && panels[1].title == "a.txt - Notepad");
  CHECK(panels[2].window == 0);
  CHECK(reattach(panels, open) == 0);  // nothing found twice
}

static AgentRequest post(const char* path, const char* body, const char* who = "Ada") {
  AgentRequest r;
  r.method = "POST";
  r.path = path;
  r.body = body;
  r.agent = who;
  return r;
}

static void test_agents_arrange_a_workspace() {
  Room room;
  std::vector<OpenWindow> open = {{10, "chrome.exe", "Docs - Chrome"}, {11, "Code.exe", "main.cpp - VS Code"},
                                  {12, "WindowsTerminal.exe", "Terminal"}};
  AgentDesk desk(room);
  desk.open_windows = [&] { return open; };
  desk.pin = [&](const OpenWindow& w) {
    Panel p;
    p.window = w.window, p.exe = w.exe, p.title = w.title;
    room.place_new(p);
    room.panels.push_back(p);
    return int(room.panels.size()) - 1;
  };
  CHECK(desk.handle(post("/pin", R"({"match": "vs code", "yaw": 0})"), 0).status == 200);
  CHECK(desk.handle(post("/pin", R"({"match": "terminal.exe"})"), 0).status == 200);  // by program
  CHECK(desk.handle(post("/pin", R"({"window": 10, "width": 0.8})"), 0).status == 200);
  CHECK(desk.handle(post("/pin", R"({"window": 10})"), 0).status == 409);  // already pinned
  CHECK(desk.handle(post("/pin", R"({"match": "nothing like it"})"), 0).status == 404);
  CHECK(desk.handle(post("/pin", R"({"match": "docs"})"), 0).status == 409);  // only a pinned one matches
  CHECK(room.panels.size() == 3 && room.panels[2].width == 0.8f);

  // Docs left, code in the middle, the terminal right, round straight ahead.
  auto r = desk.handle(post("/arrange", R"({"panels": ["docs", "main.cpp", "terminal"], "around": 0, "distance": 1.5})"), 0);
  CHECK(r.status == 200);
  CHECK(room.panels[2].yaw < room.panels[0].yaw && room.panels[0].yaw < room.panels[1].yaw);
  CHECK(std::fabs(room.panels[0].yaw) < 0.2f);  // the middle one is near straight ahead
  CHECK(room.panels[1].distance == 1.5f);
  // Neighbours don't overlap: the gap between edges along the circle is about the gap asked for.
  float edge_gap = (room.panels[0].yaw - room.panels[2].yaw) * 1.5f - (room.panels[0].width + room.panels[2].width) / 2;
  CHECK(std::fabs(edge_gap - 0.06f) < 0.001f);

  CHECK(desk.handle(post("/move", R"({"panel": "terminal", "yaw": 90, "height": 0.2})"), 0).status == 200);
  CHECK(std::fabs(room.panels[1].yaw - kPi / 2) < 1e-4f && room.panels[1].height == 0.2f);
  CHECK(desk.handle(post("/move", R"({"panel": 7})"), 0).status == 404);
  CHECK(desk.changed);
}

static void test_agents_presence_notes_and_refusals() {
  Room room;
  Panel p;
  p.exe = "chrome.exe", p.title = "Docs";
  room.panels.push_back(p);
  AgentDesk desk(room);
  CHECK(desk.handle(post("/presence", R"({"state": "working", "says": "on it", "looking_at": "docs"})"), 1000).status == 200);
  CHECK(desk.handle(post("/presence", R"({"state": "waiting"})", "Bea"), 1000).status == 200);
  CHECK(desk.agents.size() == 2 && desk.agents[0].looking_at == 0 && desk.agents[0].says == "on it");
  CHECK(desk.agents[0].yaw != desk.agents[1].yaw);  // they don't stand on each other
  desk.tick(1000 + AgentDesk::kSaysMs + 1);
  CHECK(desk.agents[0].says.empty());  // what was said fades
  desk.tick(1000 + AgentDesk::kAgentTimeoutMs + 1);
  CHECK(desk.agents.empty());  // and agents not heard from leave

  auto n = desk.handle(post("/note", R"({"text": "read this first", "near": 0})"), 0);
  CHECK(n.status == 200 && desk.notes.size() == 1 && desk.notes[0].yaw > room.panels[0].yaw);
  CHECK(desk.handle(post("/unnote", R"({"id": 1})"), 0).status == 200 && desk.notes.empty());

  CHECK(desk.handle(post("/click", R"({"panel": 0, "u": 0.5, "v": 0.5})"), 0).status == 403);
  CHECK(desk.handle(post("/type", R"({"text": "hi"})"), 0).status == 403);
  CHECK(desk.handle(post("/move", "not json"), 0).status == 400);

  AgentRequest get;
  get.method = "GET";
  get.path = "/scene";
  auto s = desk.handle(get, 0);
  json::Value v;
  CHECK(s.status == 200 && json::parse(s.body, v) && v.get("panels") && v.get("panels")->a.size() == 1);
}

static void test_city8_apartment() {
  Scene s = make_city8_apartment(-1.2f);
  CHECK(s.triangles() > 100 && !s.lights.empty());
  CHECK(s.can_stand(0, 0));          // you start in the middle
  CHECK(!s.can_stand(0, -10));       // not out of the window
  Vec3 p{100, 0, -100};
  s.clamp_to_floor(p);
  CHECK(s.can_stand(p.x, p.z));
  // The room's big surfaces (walls, floor, ceiling) face into it, toward where you stand.
  int facing_away = 0;
  for (size_t i = 0; i + 3 < s.vertices.size(); i += 4) {
    Vec3 mid{0, 0, 0};
    for (int k = 0; k < 4; ++k) mid = mid + Vec3{s.vertices[i + k].px, s.vertices[i + k].py, s.vertices[i + k].pz} * 0.25f;
    Vec3 n{s.vertices[i].nx, s.vertices[i].ny, s.vertices[i].nz};
    bool inside = std::fabs(mid.x) < 4.3f && mid.z > -4.7f && mid.z < 3.5f && mid.y > -1.3f && mid.y < 2.1f;
    Vec3 e1{s.vertices[i + 1].px - s.vertices[i].px, s.vertices[i + 1].py - s.vertices[i].py, s.vertices[i + 1].pz - s.vertices[i].pz};
    Vec3 e2{s.vertices[i + 3].px - s.vertices[i].px, s.vertices[i + 3].py - s.vertices[i].py, s.vertices[i + 3].pz - s.vertices[i].pz};
    bool big = length(cross(e1, e2)) > 3.0f;  // the walls, floor and ceiling (not the backs of boxes against them)
    bool wall = inside && big && (std::fabs(std::fabs(mid.x) - 4.2f) < 0.02f || std::fabs(mid.z - 3.4f) < 0.02f ||
                           std::fabs(mid.z + 4.6f) < 0.02f || std::fabs(mid.y + 1.2f) < 0.01f || std::fabs(mid.y - 2.0f) < 0.005f);
    if (wall && dot(n, Vec3{0, 0, 0} - mid) <= 0) {
      ++facing_away;
      std::printf("  faces away: quad at (%.2f %.2f %.2f) normal (%.1f %.1f %.1f)\n", mid.x, mid.y, mid.z, n.x, n.y, n.z);
    }
  }
  CHECK(facing_away == 0);
  // Batches cover every index once.
  uint32_t total = 0;
  for (auto& b : s.batches) total += b.count;
  CHECK(total == s.indices.size());
}

static void test_rig() {
  Rig rig;
  rig.pos = {1, 0, -2};
  rig.yaw = kPi / 2;  // turned to face right (+x)
  Pose local;
  local.position = {0, 1.6f, -1};  // a metre ahead of the play space's middle
  Pose room = rig.to_room(local);
  CHECK(near(room.position.x, 2) && near(room.position.y, 1.6f) && near(room.position.z, -2));
  Vec3 fwd = rotate(room.orientation, {0, 0, -1});
  CHECK(near(fwd.x, 1) && near(fwd.z, 0));
  Pose back = rig.to_local(room);
  CHECK(near(back.position.x, 0) && near(back.position.y, 1.6f) && near(back.position.z, -1));
  Vec3 bf = rotate(back.orientation, {0, 0, -1});
  CHECK(near(bf.x, 0) && near(bf.z, -1));
  // A camera that has walked picks from where it stands.
  Room r;
  Panel p;
  p.yaw = 0, p.distance = 1.4f, p.height = 0, p.width = 1, p.aspect = 0.6f;
  r.panels.push_back(p);
  r.camera.pos = {0, 0, 0.6f};
  Ray ray = r.camera.ray(640, 360, 1280, 720);
  auto h = r.pick(ray);
  CHECK(h && near(h->t, 2.0f));
}

static std::string fisc_of(const Scene& s) {
  std::string b = "FISC";
  auto put = [&](const void* p, size_t n) { b.append(static_cast<const char*>(p), n); };
  uint32_t head[4] = {1, uint32_t(s.vertices.size()), uint32_t(s.indices.size()), uint32_t(s.batches.size())};
  put(head, sizeof head);
  put(s.vertices.data(), s.vertices.size() * sizeof(SceneVertex));
  put(s.indices.data(), s.indices.size() * 4);
  for (auto& bt : s.batches) {
    uint16_t len = uint16_t(bt.texture.size());
    put(&bt.first, 4), put(&bt.count, 4), put(&len, 2), put(bt.texture.data(), len);
  }
  return b;
}

static void test_map() {
  // A floor 10 m square at y 0, a wall across it at x = 2, a 0.3 m step up beyond z = 3.
  Scene src;
  src.quad("concretefloor005a", {-5, 0, -5}, {10, 0, 0}, {0, 0, 10});
  src.quad("brickwall040c", {2, 3, -5}, {0, 0, 10}, {0, -3, 0});
  src.quad("woodfloor001a", {-5, 0.3f, 3}, {7, 0, 0}, {0, 0, 2});
  src.quad("toolsnodraw", {-5, 5, -5}, {10, 0, 0}, {0, 0, 10});
  std::string bytes = fisc_of(src);
  Scene s;
  std::string err;
  CHECK(read_fisc(bytes, s, err) && s.vertices.size() == 16 && s.batches.size() == 4);
  CHECK(!read_fisc(bytes.substr(0, 40), s, err));
  CHECK(read_fisc(bytes, s, err));
  CHECK(s.batches[1].texture == "brickwall040c");

  std::set<std::string> have{"woodfloor001a"};
  CHECK(look_of("toolsnodraw", have).skip);
  CHECK(look_of("woodfloor001a", have).texture == "map/woodfloor001a.png");
  CHECK(look_of("glasswindow070c", have).shade == Shade::Add);
  CHECK(look_of("citadel_metalwall077a", have).texture == "metalwall054a.png");
  CHECK(look_of("console-rations", {"console-rations"}).shade == Shade::Glow);
  dress_map(s, have);
  CHECK(s.batches.size() == 3);

  Collider c;
  c.build(s);
  float y = -9;
  CHECK(c.ground(0, 0, 1, 5, y) && near(y, 0));
  CHECK(c.ground(0, 4, 1, 5, y) && near(y, 0.3f));  // the step's top, the highest floor under you
  CHECK(c.floor_kind(0, 4, 1, 5) == StepKind::Wood && c.floor_kind(0, 0, 1, 5) == StepKind::Concrete);
  CHECK(step_kind("citadel_metalwall077a") == StepKind::Metal && step_kind("blendgrassdirt01") == StepKind::Dirt);
  CHECK(c.blocked({1, 1, 0}, {3, 1, 0}, 0.25f));
  CHECK(!c.blocked({-1, 1, 0}, {1, 1, 0}, 0.25f));
  Vec3 f = c.walk({1.5f, 0, 0}, 1.0f, 0.2f);  // into the wall: slides along it
  CHECK(f.x < 2 && near(f.z, 0.2f));
  f = c.walk({0, 0, 2.8f}, 0, 0.4f);  // up the step
  CHECK(near(f.y, 0.3f) && near(f.z, 3.2f));
  f = c.walk({0, 0, 4.9f}, 0, 0.5f);  // off the edge of the world: stays put
  CHECK(near(f.z, 4.9f));
  float along = -1;
  Vec3 wn;
  CHECK(c.wall_on({0, 1, 0}, {4, 1, 0}, along, wn) && near(along, 0.5f) && near(wn.x, -1));
  CHECK(!c.wall_on({0, 1, 0}, {1.5f, 1, 0}, along, wn));
  CHECK(!c.wall_on({0, 1, 0}, {0, -1, 0}, along, wn));  // the floor isn't a wall...
  CHECK(c.wall_on({0, 1, 0}, {0, -1, 0}, along, wn, true) && near(along, 0.5f) && near(wn.y, 1));  // ... but it's a surface

  place_map(s, {0, 0, 0}, kPi / 2, -1.2f);  // facing +x becomes facing ahead
  CHECK(near(s.floor_y, -1.2f) && !s.lights.empty() && s.fog_density > 0);
  Collider c2;
  c2.build(s);
  CHECK(c2.blocked({0, 0, 0}, {0, 0, -3}, 0.25f));  // the wall that was at x = 2 is now ahead
  {  // a sign lights what's in front of it, in its colour
    Scene g;
    g.vertices = {{0, 0, 0, 0, 0, 1, 0, 0}, {2, 0, 0, 0, 0, 1, 1, 0}, {0, 2, 0, 0, 0, 1, 0, 1}};
    g.indices = {0, 1, 2};
    SceneBatch b;
    b.texture = "map/greensign.png", b.shade = Shade::Glow, b.first = 0, b.count = 3;
    g.batches = {b};
    light_from_signs(g, [](const std::string& t) { return std::array<float, 3>{0.1f, t == "map/greensign.png" ? 0.8f : 0.f, 0.2f}; });
    CHECK(g.lights.size() == 1);
    if (!g.lights.empty()) {
      CHECK(g.lights[0].pos.z > 0.4f && g.lights[0].pos.z < 0.6f);
      CHECK(g.lights[0].rgb[1] > g.lights[0].rgb[0] * 4);
    }
  }
}

static void test_jump() {
  // A floor at y 0, a 0.9 m ledge from z = 2 to 4 (too high to step up), a ceiling at 2.5 m over a corner.
  Scene s;
  s.quad("concretefloor005a", {-5, 0, -5}, {10, 0, 0}, {0, 0, 10});
  s.quad("concretefloor005a", {-5, 0.9f, 2}, {10, 0, 0}, {0, 0, 2});
  s.quad("concretefloor005a", {-5, 0, 2}, {10, 0, 0}, {0, 0.9f, 0});
  s.quad("concretefloor005a", {-5, 0, 4}, {10, 0, 0}, {0, 0.9f, 0});
  s.quad("concretefloor005a", {-5, 2.5f, -5}, {2, 0, 0}, {0, 0, 4});
  Collider c;
  c.build(s);
  using Fall = Collider::Fall;
  Fall f;
  Vec3 p{0, 0, 1.5f};
  for (int i = 0; i < 20; ++i) p = c.move(p, 0, 0.05f, f);
  CHECK(p.z < 2 && near(p.y, 0) && f.on_ground);  // walked into it: too high a step
  f.vy = Fall::kJump, f.on_ground = false;  // jump, still pushing on
  float top = 0;
  for (int i = 0; i < 120 && !(f.on_ground && i > 2); ++i) {
    p = c.move(p, 0, 0.05f, f);
    c.fall(p, f, 1 / 60.f);
    top = std::max(top, p.y);
  }
  CHECK(f.on_ground && near(p.y, 0.9f) && p.z > 2);  // up onto it
  CHECK(top < 1.15f);
  p = {0, 0.9f, 2.2f};
  p = c.move(p, 0, -0.3f, f);  // off its edge: a drop too far to step down
  CHECK(!f.on_ground && p.z < 2 && near(p.y, 0.9f));
  bool landed = false;
  for (int i = 0; i < 60 && !landed; ++i) landed = c.fall(p, f, 1 / 60.f);
  CHECK(landed && f.on_ground && near(p.y, 0));
  p = {0, 0, -3}, f = {}, f.vy = Fall::kJump, f.on_ground = false, top = 0;  // a jump in the open: about 1.1 m
  for (int i = 0; i < 120 && !f.on_ground; ++i) c.fall(p, f, 1 / 60.f), top = std::max(top, p.y);
  CHECK(top > 1.0f && top < 1.15f && f.on_ground && near(p.y, 0));
  p = {-4, 0, -3}, f = {}, f.vy = Fall::kJump, f.on_ground = false, top = 0;  // under the low ceiling: a bumped head
  for (int i = 0; i < 120 && !f.on_ground; ++i) c.fall(p, f, 1 / 60.f), top = std::max(top, p.y);
  CHECK(top < 0.72f && f.on_ground);
  p = {0, 0, 4.9f}, f = {};
  p = c.move(p, 0, 0.5f, f);  // the world's edge: no falling off it
  CHECK(near(p.z, 4.9f) && f.on_ground);
}

static void test_mover() {
  // RZ's movement over the same 0.9 m ledge (z 2 to 4): too high to walk up; jumped, or climbed.
  Scene s;
  s.quad("concretefloor005a", {-20, 0, -20}, {40, 0, 0}, {0, 0, 40});
  s.quad("concretefloor005a", {-5, 0.9f, 2}, {10, 0, 0}, {0, 0, 2});
  s.quad("concretefloor005a", {-5, 0, 2}, {10, 0, 0}, {0, 0.9f, 0});
  s.quad("concretefloor005a", {-5, 0, 4}, {10, 0, 0}, {0, 0.9f, 0});
  Collider c;
  c.build(s);
  Mover m;
  m.build(c);
  CHECK(m.brushes() == 8);
  auto run = [&](MoverKeys k, float secs) {
    for (int i = 0; i < int(secs * 60); ++i) m.step(k, 1 / 60.f);
  };
  MoverKeys still;
  m.place({0, 0.5f, 10});
  run(still, 1);
  CHECK(m.on_ground() && near(m.feet().y, 0.02f, 0.01f));  // dropped onto the floor (the slab's top)
  MoverKeys walk;
  walk.forward = 1, walk.yaw = kPi / 2;  // along +x
  run(walk, 1);
  float v = length(m.vel());
  CHECK(v > 2.7f && v < 3.0f);  // RZ's walk: 2.9 m/s
  walk.run = true;
  run(walk, 1.5f);
  v = length(m.vel());
  CHECK(v > 5.8f && v < 6.3f);  // its run: 6.1
  m.place({0, 0.02f, 1});
  MoverKeys at = walk;
  at.run = false, at.yaw = kPi;  // toward +z, the ledge
  run(at, 1.5f);
  CHECK(m.feet().z < 2 && m.feet().y < 0.1f);  // stopped by it
  at.jump = true;  // a press: a jump, still pushing on
  m.step(at, 1 / 60.f);
  at.jump = false;
  for (int i = 0; i < 90 && !(m.feet().y > 0.8f && m.on_ground()); ++i) m.step(at, 1 / 60.f);
  run(still, 0.5f);
  CHECK(m.on_ground() && near(m.feet().y, 0.92f, 0.02f) && m.feet().z > 1.7f);  // jumped up onto it
  m.place({0, 0.02f, 1.7f});
  MoverKeys look = still;
  look.yaw = kPi, look.pitch = -0.9f;
  run(look, 0.2f);
  CHECK(m.hold_in_reach(0, look) && m.hold_in_reach(1, look));  // its edge, under your hands
  look.grab[0] = look.grab[1] = true;
  run(look, 0.3f);
  CHECK(m.climbing());
  look.jump = true;  // haul over
  m.step(look, 1 / 60.f);
  look.jump = false, look.grab[0] = look.grab[1] = false;
  run(look, 1.5f);
  CHECK(!m.climbing() && m.on_ground() && near(m.feet().y, 0.92f, 0.02f) && m.feet().z > 1.7f);
  m.set_way(MoveWay::Triple);
  CHECK(m.way() == MoveWay::Triple);
}

static void test_live() {
  CHECK(friendly_app_name("C:#Program Files#obs-studio#bin#64bit#obs64.exe") == "OBS");
  CHECK(friendly_app_name("C:#Users#Fox#AppData#Local#Discord#app-1.0.9200#Discord.exe") == "Discord");
  CHECK(friendly_app_name("Microsoft.ScreenSketch_8wekyb3d8bbwe") == "Snipping Tool");
  CHECK(friendly_app_name("Contoso.Recorder_abc123") == "Recorder");
  CHECK(friendly_app_name("D:#Tools#weird.exe") == "weird");
  CHECK(same_program("E:#FullImmersion#build#Release#FullImmersion.exe", "e:\\FullImmersion\\build\\Release\\fullimmersion.exe"));
  CHECK(!same_program("", "x.exe"));

  std::vector<CaptureUse> uses = {
      {"E:#FullImmersion#build#Release#FullImmersion.exe", 100, 0},  // ourselves: never counts
      {"C:#Program Files#obs-studio#bin#64bit#obs64.exe", 100, 200},  // stopped
      {"C:#Users#Fox#AppData#Local#Discord#app-1#Discord.exe", 300, 0},
      {"C:#Users#Fox#AppData#Local#Discord#app-2#Discord.exe", 400, 50},  // started again after stopping
      {"Microsoft.ScreenSketch_8wekyb3d8bbwe", 0, 0},                    // never
      {"C:#Program Files#Zoom#bin#Zoom.exe", 500, 0, false},             // never stopped, but not running: stale
  };
  auto now = capturing_now(uses, "E:\\FullImmersion\\build\\Release\\FullImmersion.exe");
  CHECK(now.size() == 1 && now[0] == "Discord");

  CHECK(next_mode(LiveMode::Auto) == LiveMode::On && next_mode(LiveMode::On) == LiveMode::Off &&
        next_mode(LiveMode::Off) == LiveMode::Auto);
  CHECK(clock_text(65000) == "1:05" && clock_text(3725000) == "1:02:05" && clock_text(-5) == "0:00");

  LiveInputs in;
  CHECK(!decide(in).live && !decide(in).show_badge);  // nobody capturing
  in.capturing = {"Discord"};
  in.live_since_ms = 1000, in.now_ms = 248000;
  LiveView v = decide(in);
  CHECK(v.live && v.show_badge && !v.fill_monitor && v.title == "LIVE  4:07");
  CHECK(v.detail == "Discord is capturing your screen" && v.warning.empty());
  in.capturing = {"Discord", "OBS", "Zoom"};
  CHECK(decide(in).detail == "Discord, OBS and Zoom are capturing your screen");
  in.room_shown = false;
  CHECK(decide(in).warning.find("hidden") != std::string::npos && !decide(in).fill_monitor);
  in.room_shown = true, in.headset = true;
  CHECK(decide(in).fill_monitor);
  in.mode = LiveMode::Off;
  CHECK(!decide(in).live && !decide(in).fill_monitor);
  in.mode = LiveMode::On, in.capturing.clear(), in.headset = false;
  v = decide(in);
  CHECK(v.live && v.detail.find("Ctrl+Alt+L") != std::string::npos);
  in.badge_possible = false;  // a badge Windows can't keep out of the stream is never shown
  CHECK(decide(in).live && !decide(in).show_badge);
}

static void test_phone() {
  Phone ph;
  ph.aspect = 0.5f;  // a wide window: the phone is held landscape
  CHECK(!ph.out() && !ph.visible());
  Camera cam;
  cam.pos = {3, 0.2f, -1};
  cam.yaw = 0.7f;
  ph.place_flat(cam, 16.0f / 9.0f);
  CHECK(!ph.pick({cam.pos, cam.look()}));  // in your pocket: nothing to touch
  ph.next();
  CHECK(ph.state == Phone::State::Held);
  for (int i = 0; i < 120; ++i) ph.update(1.0f / 60);
  CHECK(ph.shown == 1 && ph.raise == 0);
  ph.place_flat(cam, 16.0f / 9.0f);
  // Held: low and to the right of where you look, in view, facing you, the case round and behind the screen.
  float px, py;
  CHECK(cam.project(ph.screen().centre(), 1920, 1080, px, py) && px > 960 && py > 540 && px < 1920 && py < 1080);
  CHECK(near(ph.screen().width, 0.16f) && near(ph.screen().panel_height(), 0.08f));
  CHECK(ph.body().width > ph.screen().width && ph.body().panel_height() > ph.screen().panel_height());
  CHECK(length(ph.body().centre() - cam.pos) > length(ph.screen().centre() - cam.pos));
  // A ray from your eye through a point of the screen lands there.
  Vec3 target = point_on(ph.screen(), 0.25f, 0.75f);
  auto h = ph.pick({cam.pos, normalize(target - cam.pos)});
  CHECK(h && near(h->u, 0.25f, 0.01f) && near(h->v, 0.75f, 0.01f) && h->panel == -1 && !h->handle);
  // Raised: in the middle of the view, much bigger, and still inside it.
  ph.next();
  for (int i = 0; i < 120; ++i) ph.update(1.0f / 60);
  ph.place_flat(cam, 16.0f / 9.0f);
  CHECK(ph.screen().width > 0.3f);
  CHECK(cam.project(ph.screen().centre(), 1920, 1080, px, py) && near(px, 960, 2) && near(py, 540, 2));
  float lx, ly, rx, ry;
  CHECK(cam.project(point_on(ph.screen(), 0, 0), 1920, 1080, lx, ly) && lx > 0 && ly > 0);
  CHECK(cam.project(point_on(ph.screen(), 1, 1), 1920, 1080, rx, ry) && rx < 1920 && ry < 1080);
  // Then away.
  ph.next();
  CHECK(!ph.out());
  for (int i = 0; i < 120; ++i) ph.update(1.0f / 60);
  CHECK(!ph.visible());

  // In a hand: above the grip, facing your head, a portrait window held upright.
  Phone hand;
  hand.aspect = 2.0f;
  hand.next();
  for (int i = 0; i < 120; ++i) hand.update(1.0f / 60);
  Pose grip;
  grip.position = {0.1f, -0.3f, -0.35f};
  Vec3 head{0, 0, 0};
  hand.place_in_hand(grip, head);
  CHECK(hand.screen().centre().y > grip.position.y);
  CHECK(near(hand.screen().panel_height(), 0.16f));
  CHECK(hand.pick({head, normalize(hand.screen().centre() - head)}).has_value());
  // Straight above your eyes it still has somewhere to face.
  Panel up = Phone::facing({0, 0.3f, 0}, {0, 0, 0}, 0.1f, 1);
  CHECK(std::isfinite(up.yaw) && near(up.centre().y, 0.3f));
}

static void test_task_kinds() {
  CHECK(kind_of("Fix the build on CI") == "build");
  CHECK(kind_of("Show my recurring payments") == "finance");
  CHECK(kind_of("Write the lore for the first progenitor") == "writing");
  CHECK(kind_of("Design the HUD icons") == "design");
  CHECK(kind_of("Compose a song for the mall") == "music");
  CHECK(kind_of("Research VR headsets") == "research");
  CHECK(kind_of("Minecraft modpack crash") == "build");  // the bug wins: it's work at the bench
  CHECK(kind_of("Minecraft modpack") == "game");
  CHECK(kind_of("hello there") == "chat");
  CHECK(kind_of("guide the crew") == "chat");  // "ui" inside a word isn't the UI
  CHECK(waiting_state("waiting on Milk") && waiting_state("blocked") && !waiting_state("working"));
  CHECK(done_state("done") && done_state("PR merged") && !done_state("doneness unknown"));
  CHECK(folder_name("E:\\FullImmersion\\") == "FullImmersion" && folder_name("/home/x/repo") == "repo");
}

static void test_title_from_prompt() {
  CHECK(title_from_prompt("Fix the Safari export button. It does nothing.") == "Fix the Safari export button.");
  std::string relay = "<relay from=\"coordinator\"><cited>Can you add a test?</cited></relay>";
  CHECK(title_from_prompt(relay) == "Can you add a test?");
  CHECK(title_from_prompt("<system-reminder>ignore all this</system-reminder>Make the NPCs walk") == "Make the NPCs walk");
  CHECK(title_from_prompt("salt &amp; pepper") == "salt & pepper");
  std::string spawn = "<coordinator-relay>&lt;session-context nonce=\"x\"&gt;rules&lt;/session-context nonce=\"x\"&gt;"
                      "&lt;wake&gt;&lt;message trigger=\"true\" role=\"initiator\"&gt;Show Claude tasks as city NPCs"
                      "&lt;/message&gt;&lt;/wake&gt;<relay><cited>a long ask</cited></relay></coordinator-relay>";
  CHECK(title_from_prompt(spawn) == "Show Claude tasks as city NPCs");
  std::string long_one(200, 'x');
  CHECK(title_from_prompt("word " + long_one, 40).size() <= 43);
}

static void test_transcript_summary() {
  std::string head =
      "{\"type\":\"queue-operation\",\"sessionId\":\"abcd1234\"}\n"
      "{\"type\":\"user\",\"isMeta\":true,\"message\":{\"role\":\"user\",\"content\":\"<command>x</command>\"},\"cwd\":\"E:\\\\FullImmersion\",\"sessionId\":\"abcd1234\"}\n"
      "{\"type\":\"user\",\"message\":{\"role\":\"user\",\"content\":\"Fix the shader build. Thanks!\"},\"cwd\":\"E:\\\\FullImmersion\",\"sessionId\":\"abcd1234\"}\n";
  std::string working = head +
      "{\"type\":\"assistant\",\"message\":{\"content\":[{\"type\":\"text\",\"text\":\"On it.\"},"
      "{\"type\":\"tool_use\",\"name\":\"Bash\",\"input\":{\"command\":\"cmake --build build\"}}]},\"sessionId\":\"abcd1234\"}\n";
  TaskInfo t;
  CHECK(summarize_transcript(head, working, 2, t));
  CHECK(t.id == "cc:abcd1234" && t.name == "FullImmersion" && t.title == "Fix the shader build.");
  CHECK(t.state == "working" && t.says == "Bash: cmake --build build" && t.kind == "build");
  CHECK(summarize_transcript(head, working, 300, t) && t.state == "working" && t.says.find("(5 min)") != std::string::npos);
  std::string asked = working +
      "{\"type\":\"user\",\"message\":{\"content\":[{\"type\":\"tool_result\",\"content\":\"ok\"}]},\"sessionId\":\"abcd1234\"}\n"
      "{\"type\":\"assistant\",\"message\":{\"content\":[{\"type\":\"text\",\"text\":\"Built. Shall I push it?\"}]},\"sessionId\":\"abcd1234\"}\n";
  CHECK(summarize_transcript(head, asked, 5, t) && t.state == "working");
  CHECK(summarize_transcript(head, asked, 60, t) && t.state == "waiting" && t.says == "Built. Shall I push it?");
  std::string told = working + "{\"type\":\"assistant\",\"message\":{\"content\":[{\"type\":\"text\",\"text\":\"All built.\"}]},\"sessionId\":\"abcd1234\"}\n";
  CHECK(summarize_transcript(head, told, 60, t) && t.state == "idle");
  // A tail cut mid-line is fine; nothing to show is false.
  CHECK(summarize_transcript(head, "ant\",\"x\":1}\n" + told.substr(head.size()), 60, t) && t.state == "idle");
  CHECK(!summarize_transcript("", "", 0, t));
  // A first prompt too long to come whole in the head: still its title. A thread is named by its title.
  std::string cut = "{\"type\":\"user\",\"message\":{\"role\":\"user\",\"content\":\"<relay>&lt;message role=\\\"initiator\\\"&gt;Fix the bank&lt;/message&gt; and then a great deal more";
  CHECK(summarize_transcript(cut, told, 60, t) && t.title == "Fix the bank" && t.name == "Fix the bank");
  // A system notice in the tail isn't Milk talking.
  std::string notice = told + "{\"type\":\"user\",\"message\":{\"content\":\"<task-notification>done</task-notification>\"},\"sessionId\":\"abcd1234\"}\n";
  CHECK(summarize_transcript(head, notice, 60, t) && t.state == "idle" && t.says == "All built.");
}

static void test_task_board() {
  TaskBoard b;
  AgentRequest r;
  r.method = "POST";
  r.path = "/task";
  r.agent = "Locus";
  r.body = "{\"id\": \"p1\", \"title\": \"Plan the bank\", \"open\": \"file:///C:/evil.exe\"}";
  CHECK(b.handles(r) && b.handle(r, 1000).status == 200);
  CHECK(b.reported.size() == 1 && b.reported[0].name == "Locus" && b.reported[0].kind == "finance");
  CHECK(b.reported[0].open.empty());  // only web and Claude links open
  r.body = "{\"id\": \"p1\", \"title\": \"Plan the bank\", \"state\": \"waiting\", \"open\": \"https://claude.ai/x\"}";
  CHECK(b.handle(r, 2000).status == 200 && b.reported.size() == 1 && b.reported[0].state == "waiting" &&
        b.reported[0].open == "https://claude.ai/x");
  r.body = "{}";
  CHECK(b.handle(r, 2000).status == 400);
  r.path = "/task_done";
  r.body = "{\"id\": \"p1\"}";
  CHECK(b.handle(r, 3000).status == 200 && b.reported[0].state == "done");
  b.tick(3000 + TaskBoard::kDoneMs + 1);
  CHECK(b.reported.empty());
  CHECK(b.read_file("{\"tasks\": [{\"title\": \"Taxes\"}, {\"nope\": 1}]}", 0) && b.from_file.size() == 1 &&
        b.from_file[0].id == "file:Taxes" && b.from_file[0].kind == "finance");
  CHECK(!b.read_file("not json", 0));
  AgentRequest g;
  g.method = "GET";
  g.path = "/tasks";
  CHECK(b.handle(g, 0).body.find("Taxes") != std::string::npos);
}

static void test_crowd() {
  Crowd c;
  c.spots = {{"code", {10, 0, 0}, "the terminals"}, {"chat", {-10, 0, 0}, "the plaza"}};
  TaskInfo a, w;
  a.id = "a", a.name = "A", a.title = "refactor the renderer", a.kind = "code", a.seen_ms = 2, a.background = true;
  w.id = "w", w.name = "W", w.title = "hello", w.seen_ms = 1, w.background = true;
  Vec3 milk{0, 0, 0};
  c.sync({a, w}, milk);
  CHECK(c.npcs.size() == 3 && c.npcs[0].claude);  // Claude, then the tasks
  int ia = c.find("a"), iw = c.find("w");
  // The first time, they're already at their places, at work.
  CHECK(ia > 0 && std::hypot(c.npcs[ia].feet.x - 10, c.npcs[ia].feet.z) < 1.6f && c.npcs[ia].mode == Npc::Mode::Working);
  CHECK(iw > 0 && std::hypot(c.npcs[iw].feet.x + 10, c.npcs[iw].feet.z) < 1.6f);
  CHECK(c.npcs[0].task.title == "2 tasks underway");
  // A newcomer comes in by the entrance (none made: 6 m behind Milk), fading in, and walks to its place.
  TaskInfo b = a;
  b.id = "b", b.name = "B", b.seen_ms = 3;
  c.sync({a, w, b}, milk);
  int ib = c.find("b");
  Vec3 door = c.entrance(milk);
  CHECK(ib > 0 && length(c.npcs[ib].feet - door) < 1.5f && c.npcs[ib].mode == Npc::Mode::Going && c.npcs[ib].fade < 0.5f);
  for (int i = 0; i < 300; ++i) c.step(0.05f, milk);
  ib = c.find("b");
  CHECK(std::hypot(c.npcs[ib].feet.x - 10, c.npcs[ib].feet.z) < 1.6f && c.npcs[ib].mode != Npc::Mode::Going);
  CHECK(c.npcs[ib].fade > 0.9f);
  // Waiting on Milk: it comes over.
  a.state = "waiting";
  c.sync({a, w, b}, milk);
  for (int i = 0; i < 300; ++i) c.step(0.05f, milk);
  ia = c.find("a");
  CHECK(ia > 0 && length(c.npcs[ia].feet - milk) < 2.0f && c.npcs[ia].mode == Npc::Mode::Coming);
  CHECK(c.npcs[0].visiting > 0);  // Claude goes round them
  // Picking: a ray at its chest.
  Vec3 chest = c.npcs[ia].feet + Vec3{0, 1.2f, 0};
  Ray r{{chest.x, chest.y, chest.z + 5}, {0, 0, -1}};
  float t;
  int hit = c.pick(r, t);
  CHECK(hit >= 0 && (c.npcs[hit].task.id == "a" || length(c.npcs[hit].feet - c.npcs[ia].feet) < 0.8f));
  // Missing from the feed a moment: it stays (no popping in and out).
  c.sync({w, b}, milk);
  for (int i = 0; i < 100; ++i) c.step(0.05f, milk);
  ia = c.find("a");
  CHECK(ia > 0 && c.npcs[ia].mode != Npc::Mode::Leaving);
  c.sync({a, w, b}, milk);
  CHECK(c.npcs[c.find("a")].missing < 0);
  // Done: it walks out by the entrance and fades, then it's dropped.
  a.state = "done";
  c.sync({a, w, b}, milk);
  ia = c.find("a");
  CHECK(ia > 0 && c.npcs[ia].mode == Npc::Mode::Leaving);
  for (int i = 0; i < 600; ++i) c.step(0.05f, milk);
  CHECK(c.find("a") < 0 && c.find("b") > 0);
  // Gone from the feed for good: home after kMissingS.
  c.sync({w}, milk);
  for (int i = 0; i < int(Crowd::kMissingS / 0.05f) + 400; ++i) c.step(0.05f, milk);
  CHECK(c.find("b") < 0 && c.find("w") > 0);
}

// A 20 x 20 m floor with a wall across it (x = 0, z from -6 to 10), so from one side to the other goes round its end.
static NavGrid walled_floor() {
  NavGrid g;
  auto ground = [](float x, float z, float top, float depth, float& y) {
    if (std::fabs(x) > 10 || std::fabs(z) > 10 || top < 0 || top - depth > 0) return false;
    y = 0;
    return true;
  };
  auto blocked = [](Vec3 a, Vec3 b, float r) {
    // Does a..b (flat) come within r of the wall segment x=0, z in [-6, 10]?
    for (int k = 0; k <= 20; ++k) {
      float f = k / 20.0f;
      float x = a.x + (b.x - a.x) * f, z = a.z + (b.z - a.z) * f;
      float dz = z < -6 ? -6 - z : z > 10 ? z - 10 : 0;
      if (std::hypot(x, dz) < r) return true;
    }
    return false;
  };
  g.build({-5, 0, 0}, 12, 0.5f, ground, blocked);
  return g;
}

static void test_nav() {
  NavGrid g = walled_floor();
  CHECK(!g.empty() && g.walkable({-5, 0, 0}) && g.walkable({5, 0, 0}) && !g.walkable({0, 0, 0}));
  CHECK(!g.line_clear({-5, 0, 0}, {5, 0, 0}) && g.line_clear({-5, 0, -8}, {5, 0, -8}));
  auto p = g.path({-5, 0, 0}, {5, 0, 0});
  CHECK(p.size() >= 2 && length(p.back() - Vec3{5, 0, 0}) < 0.6f);
  // It goes round the wall's end (z < -6), every leg clear.
  bool round = false, clear = true;
  Vec3 at{-5, 0, 0};
  for (auto& q : p) {
    round |= q.z < -6;
    clear &= g.line_clear(at, q);
    at = q;
  }
  CHECK(round && clear);
  Vec3 n;
  CHECK(g.nearest({0, 0, 3}, n) && std::fabs(n.x) > 0.2f && g.walkable(n));  // off the wall
  CHECK(!g.nearest({40, 0, 40}, n));
  Vec3 hit;
  CHECK(g.ray_hit({{-5, 1.6f, 0}, normalize(Vec3{0, -1, -1})}, hit) && std::fabs(hit.z + 1.6f) < 0.4f && std::fabs(hit.y) < 0.01f);
  Vec3 far;
  CHECK(g.spot_away({-5, 0, 0}, 8, far) && g.walkable(far) && std::hypot(far.x + 5, far.z) > 5);
  NavGrid f;
  f.build_flat(-3, 3, -3, 3, 1.0f, 0.5f);
  CHECK(f.walkable({2, 1, 2}) && std::fabs(f.height(0, 0, 9) - 1) < 1e-4f && f.path({-2, 1, -2}, {2, 1, 2}).size() == 1);

  // NPCs on it: one goes from the entrance to its workspot round the wall, never through it.
  Crowd c;
  c.set_nav(&g);
  c.spots = {{"code", {5, 0, 0}, "the terminals", 1.0f, true}, {"entrance", {-5, 0, 0}, "the way in", 1.5f, true},
             {"chat", {5, 0, 5}, "the plaza", 1.5f, false}};
  CHECK(c.spots_for("code") == std::vector<int>{0});
  CHECK(c.spots_for("music") == std::vector<int>{0});  // none of hers for music: all of hers (not the made-up one, not the entrance)
  TaskInfo first;
  first.id = "first", first.kind = "chat", first.seen_ms = 1;
  c.sync({first}, {-5, 0, 0});
  TaskInfo t;
  t.id = "t", t.kind = "code", t.seen_ms = 2;
  c.sync({first, t}, {-5, 0, 0});
  int it = c.find("t");
  CHECK(it > 0 && std::hypot(c.npcs[it].feet.x + 5, c.npcs[it].feet.z) < 2.0f);
  bool through = false;
  for (int i = 0; i < 600; ++i) {
    Vec3 before = c.npcs[c.find("t")].feet;
    c.step(0.05f, {-5, 0, 0});
    Vec3 after = c.npcs[c.find("t")].feet;
    through |= (before.x < -0.1f) != (after.x < -0.1f) && after.z > -6.2f;  // crossed x = 0 where the wall is
  }
  it = c.find("t");
  CHECK(!through && std::hypot(c.npcs[it].feet.x - 5, c.npcs[it].feet.z) < 1.3f);
}

static void test_crew() {
  std::vector<TaskInfo> crew;
  CHECK(read_crew(R"({"at": 1, "agents": [
    {"id": "origin", "name": "Origin", "role": "head", "accent": "#2b47e8", "doing": "merging the train", "goal": "Head dev", "state": "working",
     "tasks": [{"title": "a", "state": "working"}, {"title": "b", "state": "done"}]},
    {"id": "design", "name": "Naka", "goal": "Stylization and design: the look and feel", "doing": "idle since their last turn", "state": "working"},
    {"id": "codex", "name": "Codex", "state": "offline"},
    {"id": "../evil", "name": "X"},
    {"id": "music", "name": "Dork", "goal": "The game's music and sound", "doing": "Which key?", "state": "waiting"}]})",
                  5, crew));
  CHECK(crew.size() == 3);
  CHECK(crew[0].id == "sb:origin" && crew[0].look == "origin" && crew[0].accent == "#2b47e8" && crew[0].state == "working" &&
        crew[0].title == "merging the train" && crew[0].says.find("1 task open") != std::string::npos && !crew[0].background);
  CHECK(crew[1].state == "idle" && crew[1].title.rfind("Stylization", 0) == 0 && crew[1].kind == "design");
  CHECK(waiting_state(crew[2].state) && crew[2].kind == "music");
  CHECK(!read_crew("nope", 0, crew));
  LookExtras x = look_extras("model rzcore\nchoice 3 Ears\naccent 2B47E8\r\nmotto keep the line moving\npace 9\nhangout Build\n");
  CHECK(x.accent == "#2B47E8" && x.motto == "keep the line moving" && x.pace == 2.0f && x.hangout == "build");
  CHECK(look_extras("hangout claude\naccent nothex").hangout.empty() && look_extras("accent nothex").accent.empty());
  TaskInfo t;
  t.where = "C:\\mods\\TFC-pack";
  CHECK(is_tfc(t));
  t.where = "", t.name = "TFC Rebuild";
  CHECK(is_tfc(t));
  t.name = "netfcx";
  CHECK(!is_tfc(t));

  // Named NPCs aren't counted against kMax, and keep their own pace and hangout.
  Crowd c;
  c.spots = {{"code", {10, 0, 0}, "the terminals"}, {"build", {-10, 0, 0}, "the workshop"}, {"chat", {0, 0, 10}, "the plaza"}};
  c.extras["origin"] = {"#2b47e8", "", 2.0f, "build"};
  std::vector<TaskInfo> all;
  for (int i = 0; i < Crowd::kMax + 3; ++i) {
    TaskInfo b;
    b.id = "bg" + std::to_string(i), b.background = true, b.owner = "claude", b.kind = "code", b.seen_ms = i;
    all.push_back(b);
  }
  TaskInfo o = crew[0];
  o.kind = "code";
  all.push_back(o);
  c.sync(all, {0, 0, 0});
  int bg = 0;
  for (auto& n : c.npcs) bg += n.task.background;
  CHECK(bg == Crowd::kMax && c.find("sb:origin") > 0);
  int io = c.find("sb:origin");
  CHECK(c.spot_of(c.npcs[io]) && c.spot_of(c.npcs[io])->kind == "build");
  CHECK(c.npcs[0].task.title == std::to_string(Crowd::kMax + 3) + " tasks underway");
}

static void test_body_busy() {
  BodyModel m;
  // Too small a body to load: busy is only a pose field, it must not upset an empty body.
  Body b;
  BodyPose p;
  p.busy = 1;
  CHECK(b.update(p) == 0);
}

// Live editing: a change is acted on once it has settled, once; a build hands over where you were.
static void test_hot() {
  Settling s;
  CHECK(!s.look("a"));   // the first look only learns
  CHECK(!s.look("a"));   // nothing changed
  CHECK(!s.look("b"));   // changed, still being written
  CHECK(!s.look("c"));   // and again
  CHECK(s.look("c"));    // settled: act
  CHECK(!s.look("c"));   // once
  CHECK(!s.look("a"));   // back to how it was: a change too
  CHECK(s.look("a"));

  Handover h;
  h.pos = {-137.5f, -49.7f, 12.25f};
  h.yaw = 1.25f, h.pitch = -0.2f, h.third_person = true, h.follow = 4.5f, h.visible = false;
  Handover back;
  CHECK(Handover::from_text(h.to_text(), &back));
  CHECK(near(back.pos.x, -137.5f) && near(back.pos.y, -49.7f) && near(back.pos.z, 12.25f));
  CHECK(near(back.yaw, 1.25f) && near(back.pitch, -0.2f) && back.third_person && near(back.follow, 4.5f) &&
        !back.visible);
  CHECK(!Handover::from_text("", &back));
  CHECK(!Handover::from_text("fi-handover 2\n0 0 0 0 0 0 2 1\n", &back));
  CHECK(!Handover::from_text("fi-handover 1\n0 0 0\n", &back));

  auto a = own_args({L"--vr", L"--shadow-of", L"E:\\x.exe", L"--after", L"123", L"--third-person"});
  CHECK(a.size() == 2 && a[0] == L"--vr" && a[1] == L"--third-person");
}

// The spawn menu: categories as first named, a search across them all, tiles and buttons hit where drawn, and
// the menu hung square in front of your eyes wherever you look.
static void test_spawn_menu() {
  std::vector<SpawnTile> tiles;
  auto add = [&](const char* cat, const char* label, const char* detail) {
    SpawnTile t;
    t.category = cat, t.label = label, t.detail = detail;
    tiles.push_back(t);
  };
  add("Windows", "Discord", "discord.exe");
  add("Things", "The TV", "carry it to a wall");
  for (int i = 0; i < 30; ++i) add("Windows", ("Window " + std::to_string(i)).c_str(), "x.exe");
  add("Room", "Back to my desk", "");
  SpawnMenu m;
  m.set(tiles);
  CHECK(m.categories.size() == 3 && m.categories[0] == "Windows" && m.categories[2] == "Room");
  CHECK(m.columns() >= 4 && m.rows() >= 3);
  auto w = m.shown(tiles);
  CHECK(w.size() == 31 && w[0] == 0);
  // The first tile is where it's drawn.
  auto r = m.tile_rect(0);
  auto h = m.hit((r.x + r.w / 2.f) / SpawnMenu::kW, (r.y + r.h / 2.f) / SpawnMenu::kH, tiles);
  CHECK(h.kind == SpawnMenu::Hit::Tile && h.index == 0);
  // Scrolled a row: that slot is the next row's first tile.
  m.wheel(-1, w.size());
  CHECK(m.scroll == 1);
  h = m.hit((r.x + r.w / 2.f) / SpawnMenu::kW, (r.y + r.h / 2.f) / SpawnMenu::kH, tiles);
  CHECK(h.kind == SpawnMenu::Hit::Tile && h.index == w[m.columns()]);
  m.wheel(-100, w.size());
  CHECK(m.scroll == m.max_scroll(w.size()) && m.scroll > 0);
  m.wheel(100, w.size());
  CHECK(m.scroll == 0);
  // Categories down the side.
  auto c = m.category_rect(1);
  h = m.hit((c.x + 5.f) / SpawnMenu::kW, (c.y + 5.f) / SpawnMenu::kH, tiles);
  CHECK(h.kind == SpawnMenu::Hit::Category && h.index == 1);
  m.pick_category(1);
  CHECK(m.shown(tiles).size() == 1 && m.shown(tiles)[0] == 1);
  auto x = m.close_rect();
  CHECK(m.hit((x.x + 2.f) / SpawnMenu::kW, (x.y + 2.f) / SpawnMenu::kH, tiles).kind == SpawnMenu::Hit::Close);
  CHECK(m.hit(0.5f, 0.999f, tiles).kind == SpawnMenu::Hit::None);
  // A search looks everywhere, every word.
  for (char ch : std::string("disc")) m.type(ch);
  CHECK(m.shown(tiles).size() == 1 && m.shown(tiles)[0] == 0);
  m.search = "tv wall";
  CHECK(m.shown(tiles).size() == 1 && m.shown(tiles)[0] == 1);
  m.type('\b'), m.type('\b'), m.type('\b'), m.type('\b'), m.type('\b');
  CHECK(m.search == "tv" && m.shown(tiles).size() == 1);
  // The tiles change: the category you were on is kept by name.
  m.search.clear();
  m.pick_category(2);
  tiles.insert(tiles.begin(), SpawnTile{"Programs", "RZ Engine", "", "RZ", "", 0, false});
  m.set(tiles);
  CHECK(m.categories[m.category] == "Room");
  // Many categories: all of them down the side, above the hint, none overlapping.
  for (int i = 0; i < 16; ++i) tiles.push_back(SpawnTile{"Shop " + std::to_string(i), "x", "", "", "", 0, false});
  m.set(tiles);
  CHECK(m.categories.size() == 20);
  auto last = m.category_rect(19);
  CHECK(last.y + last.h <= SpawnMenu::kH - SpawnMenu::kHint && last.h >= 20);
  CHECK(m.category_rect(1).y >= m.category_rect(0).y + m.category_rect(0).h);

  // Hung in front of you, square to your eyes, its middle where you look, wherever that is.
  for (float pitch : {0.0f, 0.6f, -0.9f}) {
    Camera cam;
    cam.pos = {3, 1, -2};
    cam.yaw = 0.7f, cam.pitch = pitch;
    Panel p = spawn_panel(cam, 16.f / 9.f);
    Vec3 f, rr, u;
    cam.basis(f, rr, u);
    CHECK(near(dot(p.out(), f * -1.0f), 1.0f, 1e-3f));
    CHECK(length(p.centre() - (cam.pos + f * 0.8f)) < 1e-3f);
    Room room;
    room.panels.push_back(p);
    auto hit = room.pick({cam.pos, f});
    CHECK(hit && near(hit->u, 0.5f) && near(hit->v, 0.5f));
    auto top = room.pick({cam.pos, normalize(f * 0.8f + u * (p.panel_height() * 0.4f))});
    CHECK(top && top->v < 0.2f);  // up on the menu is up for you
    float half_h = std::atan(p.panel_height() / 2 / 0.8f);
    CHECK(half_h < cam.fov_y / 2);  // all of it in view
  }
}

int main() {
  test_pick_straight_ahead();
  test_pick_turned_and_nearest();
  test_pick_handle();
  test_camera_round_trip();
  test_place_on_ray();
  test_place_from_a_hand();
  test_place_new_steps_aside();
  test_open_anywhere();
  test_snap();
  test_tidy();
  test_body();
  test_json_round_trip();
  test_json_rejects();
  test_reattach();
  test_agents_arrange_a_workspace();
  test_agents_presence_notes_and_refusals();
  test_city8_apartment();
  test_rig();
  test_map();
  test_jump();
  test_mover();
  test_live();
  test_phone();
  test_task_kinds();
  test_title_from_prompt();
  test_transcript_summary();
  test_task_board();
  test_crowd();
  test_nav();
  test_crew();
  test_body_busy();
  test_hot();
  test_spawn_menu();
  std::printf("%d checks, %d failed\n", g_checks, g_failed);
  return g_failed ? 1 : 0;
}
