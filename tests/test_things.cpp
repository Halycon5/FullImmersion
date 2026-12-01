// Things (programs as objects in the city), tested without a window.
#include "core/things.h"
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
static bool near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) < eps; }
static bool near3(Vec3 a, Vec3 b, float eps = 1e-3f) { return near(a.x, b.x, eps) && near(a.y, b.y, eps) && near(a.z, b.z, eps); }

static void test_parse_and_round_trip() {
  std::vector<Thing> t;
  std::string err;
  std::vector<std::string> warn;
  const char* text = R"({"things": [
    {"name": "Prism", "run": "C:\\P\\prismlauncher.exe", "args": "-l \"My World\"", "colour": "#3FA34D", "size": 2,
     "at": {"map": [-130, -49.7, -250, 90]}},
    {"run": "E:\\RZ\\run_rz-engine.bat", "keep_open": false, "at": {"desk": [0.5, -1.6, -2, 180]}},
    {"name": "nothing"},
    {"name": "Loose", "run": "notepad.exe"}
  ]})";
  CHECK(parse_things(text, t, err, &warn));
  CHECK(t.size() == 3 && warn.size() == 1);
  if (t.size() == 3) {
    CHECK(t[0].in_map && near(t[0].at.x, -130) && near(t[0].facing, 90) && t[0].colour == 0x3FA34D);
    CHECK(near(t[0].width(), 0.6f) && t[0].item.args == "-l \"My World\"");
    CHECK(!t[1].in_map && t[1].item.name == "Run rz-engine" && !t[1].item.keep_open && !t[1].settle);
    CHECK(t[2].settle && !t[2].in_map);
  }
  std::vector<Thing> back;
  CHECK(parse_things(things_to_json(t), back, err));
  CHECK(back.size() == t.size());
  if (back.size() == 3) {
    CHECK(back[0].item.run == t[0].item.run && back[0].item.args == t[0].item.args);
    CHECK(near(back[0].size, 2) && back[0].colour == t[0].colour && back[0].in_map);
    CHECK(near3(back[1].at, t[1].at) && near(back[1].facing, 180) && !back[1].item.keep_open);
    CHECK(back[2].settle && !back[0].settle);  // one never put anywhere stays unplaced
  }
  CHECK(parse_things(things_to_json({}), back, err) && back.empty());
  CHECK(!parse_things("{", back, err));
}

static void test_files() {
  Thing a = thing_for_file("C:\\Users\\me\\AppData\\Local\\Programs\\PrismLauncher\\prismlauncher.exe");
  CHECK(a.item.name == "Prismlauncher" && a.item.run.size() > 10);
  Thing b = thing_for_file("E:\\RZ Engine Optimized\\run_game.bat");
  CHECK(b.item.name == "Run game");
  Thing c = thing_for_file("C:\\Desktop\\Prism Launcher.lnk");
  CHECK(c.item.name == "Prism Launcher" && c.item.run == "C:\\Desktop\\Prism Launcher.lnk");
  CHECK(colour_for("Prism") == colour_for("Prism") && colour_for("Prism") != colour_for("RZ Engine"));
  uint32_t k = colour_for("anything");
  CHECK(((k >> 16) & 255) <= 255 && k <= 0xFFFFFF);
}

static void test_pose() {
  Vec3 spawn{-137.5f, -49.7f, -251};
  float yaw = 60 * kPi / 180, floor = -1.6f;
  Thing t;
  Vec3 bottom{1.2f, floor + 0.9f, -2.5f};  // on a table
  Vec3 out = normalize(Vec3{-1, 0, 1});
  set_thing_pose(t, bottom, out, true, spawn, yaw, floor);
  CHECK(t.in_map);
  ThingPose p = thing_pose(t, true, spawn, yaw, floor);
  CHECK(near3(p.bottom, bottom, 1e-2f) && near3(p.out, out, 1e-3f));
  // Without the map: kept round the desk.
  set_thing_pose(t, bottom, out, false, spawn, yaw, floor);
  CHECK(!t.in_map);
  p = thing_pose(t, false, spawn, yaw, floor);
  CHECK(near3(p.bottom, bottom) && near3(p.out, out));
  // A new one with no place: on the floor.
  Thing n;
  n.settle = true;
  n.at = {0.3f, 0, -1.2f};
  CHECK(near(thing_pose(n, false, spawn, yaw, floor).bottom.y, floor));
}

static void test_faces() {
  Thing t;
  ThingPose p{{0, 0, -2}, {0, 0, 1}};  // two metres ahead, its front looking back at you
  auto f = faces_of(t, p);
  CHECK(f[0].face == Face::Front && near3(f[0].out, {0, 0, 1}));
  CHECK(near(f[0].centre.z, -2 + Thing::kDepth / 2) && near(f[0].centre.y, Thing::kHeight / 2));
  CHECK(near(f[0].width, Thing::kWidth) && near(f[0].height, Thing::kHeight));
  CHECK(near3(f[1].out, {0, 0, -1}));
  // The spine is on your left as you face the front: -x when you look along -z.
  CHECK(f[2].face == Face::Left && near3(f[2].out, {-1, 0, 0}) && near(f[2].centre.x, -Thing::kWidth / 2));
  CHECK(near(f[2].width, Thing::kDepth));
  CHECK(near3(f[3].out, {1, 0, 0}));
  CHECK(near3(f[4].out, {0, 1, 0}) && near(f[4].centre.y, Thing::kHeight) && near3(f[4].toward, {0, 0, -1}));
  // Every face sits on the case's outside: its centre is half the case away along its normal.
  for (auto& r : f) {
    Vec3 mid = p.bottom + Vec3{0, Thing::kHeight / 2, 0};
    float half = r.face == Face::Top ? Thing::kHeight / 2 : r.face == Face::Front || r.face == Face::Back ? Thing::kDepth / 2 : Thing::kWidth / 2;
    CHECK(near(dot(r.centre - mid, r.out), half));
  }
}

int main() {
  test_parse_and_round_trip();
  test_files();
  test_pose();
  test_faces();
  std::printf("%d checks, %d failed\n", g_checks, g_failed);
  return g_failed ? 1 : 0;
}
