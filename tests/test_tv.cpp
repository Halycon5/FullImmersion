// The TV's core, tested without a window: which media to show, its window, the video inside it, the wall.
#include "core/tv.h"
#include "core/scene.h"
#include <cmath>
#include <cstdio>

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

using S = MediaSession;

static void test_pick() {
  std::vector<S> s;
  CHECK(pick_session(s, "") == -1);
  s.push_back({"Spotify.exe", "A song", "Someone", S::Status::Playing, S::Kind::Music});
  CHECK(pick_session(s, "") == -1);  // music isn't for the TV
  s.push_back({"Chrome", "A video", "", S::Status::Paused, S::Kind::Unknown});
  CHECK(pick_session(s, "") == 1);  // paused, but nothing else to show
  s.push_back({"vlc.exe", "film.mkv", "", S::Status::Playing, S::Kind::Video});
  CHECK(pick_session(s, "Chrome") == 2);  // playing beats paused
  s[2].status = S::Status::Paused;
  CHECK(pick_session(s, "Chrome") == 1);  // both paused: what's showing stays
  CHECK(pick_session(s, "vlc.exe") == 2);
  s[1].status = S::Status::Playing;
  s[2].status = S::Status::Playing;
  CHECK(pick_session(s, "Chrome") == 2);  // a video beats something that may be one
  s[2].kind = S::Kind::Unknown;
  CHECK(pick_session(s, "Chrome") == 1 && pick_session(s, "vlc.exe") == 2);  // a tie keeps the TV on its show
  std::vector<S> yt = {{"Chrome", "A video", "", S::Status::Playing, S::Kind::Music}};
  CHECK(pick_session(yt, "") == 0 && is_browser("MSEdge") && !is_browser("Spotify.exe"));  // Chrome says music
}

static void test_match() {
  CHECK(exe_hint("Chrome") == "chrome" && exe_hint("MSEdge") == "msedge" && exe_hint("308046B0AF4A39CB") == "firefox");
  CHECK(exe_hint("vlc.exe") == "vlc" && exe_hint("C:\\Program Files\\mpv\\mpv.exe") == "mpv");
  CHECK(exe_hint("Microsoft.ZuneVideo_8wekyb3d8bbwe!Microsoft.ZuneVideo") == "applicationframehost");
  std::vector<OpenWindow> w = {
      {1, "chrome.exe", "Inbox - Gmail - Google Chrome"},
      {2, "Code.exe", "tv.cpp - FullImmersion"},
      {3, "chrome.exe", "(2) Lofi beats to code to - YouTube - Google Chrome"},
      {4, "vlc.exe", "film.mkv - VLC media player"},
  };
  CHECK(match_window({"Chrome", "Lofi beats to code to", "", S::Status::Playing}, w) == 3);  // the tab's window
  CHECK(match_window({"Chrome", "Something in another tab", ""}, w) == 1);  // the app's first window
  CHECK(match_window({"vlc.exe", "film.mkv", ""}, w) == 4);
  CHECK(match_window({"308046B0AF4A39CB", "Nope", ""}, w) == 0);  // no Firefox open
  CHECK(match_window({"Unknown.App", "tv.cpp", ""}, w) == 2);  // the title alone
}

// A window 160 x 90 cells with a video at cells (32..127, 18..71): 96 x 54, 16:9.
static std::vector<uint8_t> frame(int t, bool spinner) {
  std::vector<uint8_t> g(160 * 90, 200);
  for (int y = 18; y < 72; ++y)
    for (int x = 32; x < 128; ++x) g[y * 160 + x] = uint8_t((x * 7 + y * 13 + t * 37) % 251);
  if (spinner) g[5 * 160 + 150] = uint8_t(t % 2 ? 0 : 255);
  return g;
}

static void test_motion() {
  MotionMap m;
  CHECK(m.rect(16.0f / 9).whole());  // nothing seen yet
  for (int t = 0; t < 20; ++t) m.add(frame(t, true));
  UvRect r = m.rect(16.0f / 9);
  CHECK(near(r.u0, 32 / 160.0f) && near(r.u1, 128 / 160.0f) && near(r.v0, 18 / 90.0f) && near(r.v1, 72 / 90.0f));
  // A still band across the video's top (a black letterbox): rounded back out to 16:9.
  MotionMap m2;
  for (int t = 0; t < 20; ++t) {
    auto g = frame(t, false);
    for (int y = 18; y < 24; ++y)
      for (int x = 32; x < 128; ++x) g[y * 160 + x] = 0;
    m2.add(g);
  }
  r = m2.rect(16.0f / 9);
  float shape = (r.u1 - r.u0) * 16.0f / 9 / (r.v1 - r.v0);
  CHECK(near(shape, 16.0f / 9, 0.02f) && near(r.u0, 0.2f) && near(r.u1, 0.8f));
  // Everything moving (fullscreen video, or a page scrolled): the whole window.
  MotionMap m3;
  for (int t = 0; t < 20; ++t) {
    std::vector<uint8_t> g(160 * 90);
    for (size_t i = 0; i < g.size(); ++i) g[i] = uint8_t((i * 3 + t * 50) % 256);
    m3.add(g);
  }
  CHECK(m3.rect(16.0f / 9).whole());
  // Only a spinner: not enough to crop to.
  MotionMap m4;
  for (int t = 0; t < 20; ++t) {
    std::vector<uint8_t> g(160 * 90, 100);
    g[5 * 160 + 150] = uint8_t(t % 2 ? 0 : 255);
    m4.add(g);
  }
  CHECK(m4.rect(16.0f / 9).whole());
  m.reset();
  CHECK(m.samples() == 0 && m.rect(1.7f).whole());
  // Grey cells from pixels: white is bright, black dark.
  std::vector<uint32_t> px(320 * 180, 0xFFFFFFFF);
  for (int y = 0; y < 90; ++y)
    for (int x = 0; x < 320; ++x) px[y * 320 + x] = 0xFF000000;
  auto g = grey_cells(px, 320, 180, 16, 9);
  CHECK(g.size() == 144 && g[0] == 0 && g[143] == 255);
}

// A 12 m square room, walls 3.6 m high, your eyes 1.6 m over the floor at its middle.
static Scene room(bool pillar, bool clutter = false) {
  Scene s;
  s.box("floor", {-7, -1.8f, -7}, {7, -1.6f, 7});
  s.box("wall", {-6.2f, -1.6f, -6.2f}, {6.2f, 2, -6});  // ahead
  s.box("wall", {-6.2f, -1.6f, 6}, {6.2f, 2, 6.2f});    // behind
  s.box("wall", {-6.2f, -1.6f, -6}, {-6, 2, 6});        // left
  s.box("wall", {6, -1.6f, -6}, {6.2f, 2, 6});          // right
  if (pillar) s.box("wall", {4.5f, -1.6f, -0.3f}, {5, 2, 0.3f});  // in front of the right wall
  if (clutter) {
    s.box("pipe", {5.85f, -1.6f, -0.05f}, {6, 2, 0.05f});  // a pipe up the middle of the right wall
    s.box("glasswindow", {-5.9f, -1.6f, -6}, {-5.88f, 2, 6});  // a pane of glass before the left: not a wall
  }
  return s;
}

static void test_wall() {
  Collider c;
  Scene s = room(false);
  c.build(s);
  auto spot = find_wall_for_tv(c, {0, 0, 0});
  CHECK(spot.has_value());
  if (spot) {
    CHECK(near(std::fabs(spot->centre.x), 5.88f, 0.01f));  // a side wall (the panels are ahead), square on
    CHECK(near(spot->out.x, spot->centre.x > 0 ? -1.f : 1.f) && spot->width >= 2.4f && spot->width <= 4.8f);
    Panel frame, screen, stand;
    tv_panels(*spot, 9.0f / 16, frame, screen, stand);
    CHECK(stand.width == 0);  // on a wall
    CHECK(near(length(screen.centre() - spot->centre), 0, 1e-3f));
    CHECK(dot(screen.forward(), spot->out) < -0.99f);  // its picture faces out, towards you
    CHECK(frame.width > screen.width && length(frame.centre() - spot->centre) > 0.01f);
  }
  // A pillar hides the right wall: the left one it is.
  Collider c2;
  Scene s2 = room(true);
  c2.build(s2);
  auto left = find_wall_for_tv(c2, {0, 0, 0});
  CHECK(left && left->centre.x < 0);
  // Pointing: onto the wall behind you; at the floor or the open sky, nothing.
  auto behind = wall_on_ray(c, {{0, 0, 0}, {0, 0, 1}});
  CHECK(behind && near(behind->centre.z, 5.88f, 0.01f) && near(behind->out.z, -1));
  auto stand = wall_on_ray(c, {{0, 0, 0}, normalize({0, -1, -1})});  // the floor 1.6 m ahead: on a stand
  CHECK(stand && near(stand->centre.z, -1.6f, 0.1f) && near(stand->out.z, 1) && stand->centre.y > -0.6f);
  CHECK(!wall_on_ray(c, {{0, 0, 0}, normalize({0, -1, 0.001f})}));  // straight down: nowhere to face
  CHECK(!wall_on_ray(c, {{0, 0, 0}, {0, 1, 0}}));
  // A pipe on the right wall rules it out; glass on the left is looked through.
  Scene s3 = room(false, true);
  for (auto& b : s3.batches)
    if (b.texture == "glasswindow") b.shade = Shade::Glow;
  Collider c3 = solid_walls(s3);
  auto spot3 = find_wall_for_tv(c3, {0, 0, 0});
  CHECK(spot3 && spot3->centre.x < -5.8f);
  Collider c4;
  c4.build(s3);  // all of it, glass too: the pane would carry the TV
  auto spot4 = find_wall_for_tv(c4, {0, 0, 0});
  CHECK(spot4 && spot4->centre.x > -5.8f && spot4->centre.x < 0);
  // An open square, its walls 40 m off: a TV on a stand a few metres away beats a speck on a far wall.
  Scene open;
  open.box("floor", {-41, -1.8f, -41}, {41, -1.6f, 41});
  open.box("wall", {40, -1.6f, -40}, {40.2f, 6, 40});
  Collider co;
  co.build(open);
  auto st = find_wall_for_tv(co, {0, 0, 0});
  CHECK(st && length(st->centre) < 6 && near(st->centre.y, -0.6f + 2.4f * 9 / 32, 0.01f));
  CHECK(st && dot(st->out, normalize(Vec3{-st->centre.x, 0, -st->centre.z})) > 0.99f);  // facing you
  if (st) {
    Panel frame, screen, stand;
    tv_panels(*st, 9.0f / 16, frame, screen, stand);
    float foot = stand.centre().y - stand.panel_height() / 2;
    CHECK(stand.width > 0 && near(foot, -1.6f, 0.01f));  // down to the floor
  }
  // Too near a corner for a 2.4 m screen.
  CHECK(!wall_on_ray(c, {{0, 0, 0}, normalize({5.5f, 0, -6})}));
}

static void test_text() {
  float desk[4] = {-137.5f, -49.7f, -251.0f, 60};
  TvSpot s{{3, 0.2f, -4}, {0, 0, 1}, 2.4f, 1.0f};
  auto back = tv_spot_from_text(tv_spot_text(desk, s), desk);
  CHECK(back && near(back->centre.x, 3) && near(back->centre.z, -4) && near(back->out.z, 1) && near(back->width, 2.4f));
  CHECK(back && near(back->stand, 1));
  float other[4] = {0, 0, 0, 0};
  CHECK(!tv_spot_from_text(tv_spot_text(desk, s), other));  // hung for another desk
  CHECK(!tv_spot_from_text("nonsense", desk));
}

static void test_remote() {
  std::vector<S> s;
  CHECK(pick_remote_session(s, "", "") == -1);
  s.push_back({"Spotify.exe", "A song", "Someone", S::Status::Playing, S::Kind::Music});
  CHECK(pick_remote_session(s, "", "") == 0);  // music too: the remote drives what the TV won't show
  s.push_back({"Chrome", "A video", "", S::Status::Paused, S::Kind::Unknown});
  CHECK(pick_remote_session(s, "Chrome", "") == 1);  // what's on the TV first, even paused
  CHECK(pick_remote_session(s, "", "Chrome") == 0);  // else what plays
  s[0].status = S::Status::Paused;
  CHECK(pick_remote_session(s, "", "Chrome") == 1 && pick_remote_session(s, "", "Spotify.exe") == 0);
  s.push_back({"vlc.exe", "film", "", S::Status::Playing, S::Kind::Video});
  s[0].status = S::Status::Playing;
  CHECK(pick_remote_session(s, "", "Spotify.exe") == 0 && pick_remote_session(s, "", "vlc.exe") == 2);

  // The parts of the remote.
  auto at = [](int x, int y) { return remote_hit((x + 0.5f) / kRemoteW, (y + 0.5f) / kRemoteH); };
  CHECK(at(600, 30).part == RemoteHit::Part::None);  // the title
  int x0, y0, x1, y1;
  for (int i = 0; i < 6; ++i) {
    remote_button_rect(i, x0, y0, x1, y1);
    CHECK(at((x0 + x1) / 2, (y0 + y1) / 2).part == RemoteHit::Part(i + 1));
  }
  remote_button_rect(2, x0, y0, x1, y1);
  CHECK(at((x0 + x1) / 2, (y0 + y1) / 2).part == RemoteHit::Part::TogglePlay);
  remote_bar_rect(x0, y0, x1, y1);
  RemoteHit h = at(x0 + (x1 - x0) / 4, (y0 + y1) / 2);
  CHECK(h.part == RemoteHit::Part::Progress && near(h.fraction, 0.25f, 0.01f));
  CHECK(at(x1 + 20, (y0 + y1) / 2).part == RemoteHit::Part::None);
  CHECK(media_clock_text(75) == "1:15" && media_clock_text(3725) == "1:02:05" && media_clock_text(-3) == "0:00" && media_clock_text(0.4) == "0:00");
}

int main() {
  test_remote();
  test_pick();
  test_match();
  test_motion();
  test_wall();
  test_text();
  std::printf("%d checks, %d failed\n", g_checks, g_failed);
  return g_failed ? 1 : 0;
}
