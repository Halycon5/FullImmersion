// Shops, tested without a window: the list, the board's lines, how things open, where boards stand.
#include "core/shops.h"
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

static void test_parse() {
  std::vector<Shop> s;
  std::string err;
  std::vector<std::string> warn;
  const char* text = R"({"shops": [
    {"name": "Workshop", "sign": "dev", "accent": "#112233", "where": {"desk": [30, 4]},
     "items": [{"name": "VS", "run": "devenv.exe", "args": "/nosplash", "admin": true},
               {"run": "C:\\tools\\thing.exe"},
               {"name": "nothing"}]},
    {"sign": "no name"},
    {"name": "Kiosk", "where": {"map": [1, 2, 3, 90]}, "scripts": "C:\\s"},
    {"name": "Odd", "where": {"nowhere": 1}}
  ]})";
  CHECK(parse_shops(text, s, err, &warn));
  CHECK(s.size() == 3);
  CHECK(warn.size() == 3);  // the line with nothing to run, the shop with no name, the odd place
  if (s.size() == 3) {
    CHECK(s[0].accent == 0x112233);
    CHECK(s[0].where.kind == ShopPlace::Kind::Desk && near(s[0].where.yaw, 30) && near(s[0].where.distance, 4));
    CHECK(s[0].items.size() == 2);
    CHECK(s[0].items[0].admin && s[0].items[0].args == "/nosplash" && s[0].items[0].keep_open);
    CHECK(s[0].items[1].name == "thing.exe");  // named after its file
    CHECK(s[1].where.kind == ShopPlace::Kind::Map && near(s[1].where.z, 3) && near(s[1].where.facing, 90));
    CHECK(s[1].scripts == "C:\\s");
    CHECK(s[2].where.kind == ShopPlace::Kind::Desk);
  }
  CHECK(!parse_shops("{not json", s, err));
  CHECK(!parse_shops(R"({"stores": []})", s, err));
  CHECK(parse_shops(R"([{"name": "Bare list"}])", s, err) && s.size() == 1);
}

static void test_round_trip() {
  auto a = starter_shops();
  CHECK(a.size() == 5);
  a[1].where.kind = ShopPlace::Kind::Map;
  a[1].where.x = -137.5f, a[1].where.y = -49.7f, a[1].where.z = -251, a[1].where.facing = 240;
  a[0].items[0].keep_open = false;
  a[0].items[1].pin = false;
  ShopItem f;
  f.name = "from folder", f.run = "x.ps1", f.from_folder = true;
  a[1].items.push_back(f);
  std::vector<Shop> b;
  std::string err;
  CHECK(parse_shops(shops_to_json(a), b, err));
  CHECK(b.size() == a.size());
  if (b.size() == a.size()) {
    for (size_t i = 0; i < a.size(); ++i) {
      CHECK(b[i].name == a[i].name && b[i].sign == a[i].sign && b[i].accent == a[i].accent);
      CHECK(b[i].scripts == a[i].scripts);
    }
    CHECK(b[1].where.kind == ShopPlace::Kind::Map && near(b[1].where.x, -137.5f) && near(b[1].where.facing, 240));
    CHECK(b[1].items.size() == a[1].items.size() - 1);  // folder lines aren't written back
    CHECK(!b[0].items[0].keep_open && b[0].items[0].pin && !b[0].items[1].pin);
    CHECK(b[0].items[0].run == "E:\\VS\\Common7\\IDE\\devenv.exe");  // backslashes survive
  }
}

static void test_folder_and_launch() {
  auto items = items_from_folder("C:\\s", {"b_thing.ps1", "readme.txt", "A-one.bat", "x.py", "y.JS", "z.exe"}, 3);
  CHECK(items.size() == 3);
  if (items.size() == 3) {
    CHECK(items[0].name == "A one" && items[0].run == "C:\\s\\A-one.bat" && items[0].from_folder);
    CHECK(items[1].name == "b thing");
  }
  CHECK(extension_of("C:\\a.b\\file") == "");
  CHECK(extension_of("C:\\a\\Run.PS1") == ".ps1");
  CHECK(!is_script("https://x.com/a.js"));

  ShopItem i;
  i.args = "-Fast";
  Launch l = launch_for(i, "C:\\my scripts\\go.ps1");
  CHECK(l.file == "powershell.exe");
  CHECK(l.params == "-NoLogo -NoExit -ExecutionPolicy Bypass -File \"C:\\my scripts\\go.ps1\" -Fast");
  CHECK(l.dir == "C:\\my scripts" && l.verb == "open");
  i.args.clear();
  i.keep_open = false;
  l = launch_for(i, "C:\\s\\b.bat");
  CHECK(l.file == "cmd.exe" && l.params == "/c \"\"C:\\s\\b.bat\"\"");
  i.keep_open = true;
  l = launch_for(i, "C:\\s\\x.py");
  CHECK(l.params == "/k \"py \"C:\\s\\x.py\"\"");
  i.admin = true;
  i.args = "/nosplash";
  l = launch_for(i, "devenv.exe");
  CHECK(l.file == "devenv.exe" && l.params == "/nosplash" && l.verb == "runas" && l.dir.empty());
  l = launch_for(ShopItem{}, "steam://open/games");
  CHECK(l.file == "steam://open/games" && l.params.empty());
}

static void test_board_rows() {
  size_t rows = 4;
  float h = float(BoardLayout::height(rows));
  CHECK(BoardLayout::row_at(10 / h, rows) == -1);  // the header
  CHECK(BoardLayout::row_at((BoardLayout::kHeader + 5) / h, rows) == 0);
  CHECK(BoardLayout::row_at((BoardLayout::kHeader + BoardLayout::kRow * 3 + 70) / h, rows) == 3);
  CHECK(BoardLayout::row_at((h - 5) / h, rows) == -1);  // the footer
  CHECK(BoardLayout::row_at(1.0f, 0) == -1);
  CHECK(BoardLayout::height(100) == BoardLayout::height(BoardLayout::kMaxRows));
}

static void test_places() {
  Vec3 spawn{-137.5f, -49.7f, -251};
  float yaw = 60 * kPi / 180, floor = -1.6f;
  // The spawn itself is the desk's floor.
  Vec3 d = map_to_room(spawn, spawn, yaw, floor);
  CHECK(near(d.x, 0) && near(d.y, floor) && near(d.z, 0));
  // There and back.
  Vec3 p{-120, -48, -260};
  Vec3 q = room_to_map(map_to_room(p, spawn, yaw, floor), spawn, yaw, floor);
  CHECK(near(q.x, p.x, 1e-2f) && near(q.y, p.y, 1e-2f) && near(q.z, p.z, 1e-2f));
  // A step along the spawn's facing in the map is straight ahead (-z) in the room.
  Vec3 ahead = map_to_room({spawn.x + std::sin(yaw) * 5, spawn.y, spawn.z - std::cos(yaw) * 5}, spawn, yaw, floor);
  CHECK(near(ahead.x, 0, 1e-3f) && near(ahead.z, -5, 1e-3f));

  // Round the desk: 90 degrees, 5 m: to the right, facing back to the desk.
  ShopPlace w;
  w.yaw = 90, w.distance = 5;
  BoardPose b = board_pose(w, true, spawn, yaw, floor);
  CHECK(near(b.centre.x, 5) && near(b.centre.z, 0) && near(b.centre.y, floor + kBoardRaise));
  CHECK(near(b.out.x, -1) && near(b.out.z, 0));

  // Put here and found there again: the board ahead of you, facing you.
  Vec3 feet{3, floor, -2};
  float face = 0.7f;
  ShopPlace m = place_here(feet, face, true, spawn, yaw, floor);
  CHECK(m.kind == ShopPlace::Kind::Map);
  BoardPose back = board_pose(m, true, spawn, yaw, floor);
  Vec3 want = feet + Vec3{std::sin(face), 0, -std::cos(face)} * 2.5f;
  CHECK(near(back.centre.x, want.x, 1e-2f) && near(back.centre.z, want.z, 1e-2f));
  CHECK(near(back.centre.y, floor + kBoardRaise, 1e-2f));
  CHECK(near(back.out.x, -std::sin(face), 1e-3f) && near(back.out.z, std::cos(face), 1e-3f));
  // Without the map, a map place still stands round the desk, near where it would be.
  BoardPose flat = board_pose(m, false, spawn, yaw, floor);
  CHECK(near(flat.centre.y, floor + kBoardRaise));
  float flat_dir = std::atan2(flat.centre.x, -flat.centre.z), real_dir = std::atan2(want.x, -want.z);
  CHECK(near(flat_dir, real_dir, 1e-2f));
  // No map: placed round the desk.
  ShopPlace dsk = place_here(feet, face, false, spawn, yaw, floor);
  CHECK(dsk.kind == ShopPlace::Kind::Desk);
  BoardPose db = board_pose(dsk, false, spawn, yaw, floor);
  CHECK(near(db.centre.x, want.x, 1e-2f) && near(db.centre.z, want.z, 1e-2f));
}

int main() {
  test_parse();
  test_round_trip();
  test_folder_and_launch();
  test_board_rows();
  test_places();
  std::printf("%d checks, %d failed\n", g_checks, g_failed);
  return g_failed ? 1 : 0;
}
