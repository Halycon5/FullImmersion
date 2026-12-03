// The radios' core, tested without a window: stations and radio.json, what the player is handed, the sign-in's
// cookies.txt, the face's buttons, and where the radios stand.
#include "core/radio.h"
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

static void test_lines() {
  CHECK(play_url("liked-music", RadioKind::Music) == "https://music.youtube.com/playlist?list=LM");
  CHECK(play_url(" Recommended ", RadioKind::Video) == "ytdl://:ytrec");
  CHECK(play_url("subscriptions", RadioKind::Video) == "ytdl://:ytsubs");
  CHECK(play_url("search:green day", RadioKind::Music) == "https://music.youtube.com/search?q=green%20day#songs");
  CHECK(play_url("search:rimworld", RadioKind::Video) == "ytdl://ytsearch20:rimworld");
  CHECK(play_url("new: d&d 5e ", RadioKind::Video) ==
        "https://www.youtube.com/results?search_query=d%26d%205e&sp=CAI%253D");
  CHECK(play_url("mix:DmosSTWbp1M", RadioKind::Music) == "https://www.youtube.com/watch?v=DmosSTWbp1M&list=RDDmosSTWbp1M");
  CHECK(play_url("mix:not an id", RadioKind::Music).empty() && play_url("mix:abc", RadioKind::Music).empty());
  CHECK(play_url("search:", RadioKind::Music).empty());
  CHECK(play_url("https://www.youtube.com/playlist?list=PL123", RadioKind::Video) ==
        "https://www.youtube.com/playlist?list=PL123");
  CHECK(play_url("https://bad link", RadioKind::Video).empty());
  CHECK(play_url("what is this", RadioKind::Music).empty());
  CHECK(needs_sign_in("liked-music") && needs_sign_in("watch-later") && !needs_sign_in("search:green day"));
  CHECK(!needs_sign_in("https://music.youtube.com/playlist?list=LM"));  // a link is tried as it is
}

static void test_stations() {
  RadioStations d = default_stations();
  CHECK(!d.music.empty() && !d.video.empty());
  CHECK(needs_sign_in(d.music[0]));  // her likes first
  // Signed out, the first station with something to play is one made from searches.
  int m = next_station(d, RadioKind::Music, -1, false);
  CHECK(m >= 0 && !needs_sign_in(d.music[m]));
  CHECK(next_station(d, RadioKind::Music, -1, true) == 0);
  int v = next_station(d, RadioKind::Video, -1, false);
  CHECK(v >= 0 && !needs_sign_in(d.video[v]));
  // Round and round: from the last back to the first that plays.
  CHECK(next_station(d, RadioKind::Music, int(d.music.size()) - 1, true) == 0);
  CHECK(next_station(d, RadioKind::Music, int(d.music.size()) - 1, false) == m);
  RadioStations none;
  CHECK(next_station(none, RadioKind::Music, -1, true) == -1);
  // A mixed station keeps its searches when signed out.
  RadioStation mixed{"Mix", {"liked-music", "search:femtanyl"}};
  CHECK(!needs_sign_in(mixed));
  CHECK(station_urls(mixed, RadioKind::Music, false).size() == 1 && station_urls(mixed, RadioKind::Music, true).size() == 2);

  // radio.json there and back.
  RadioStations back;
  std::string err;
  CHECK(parse_stations(stations_to_json(d), back, err));
  CHECK(back.music.size() == d.music.size() && back.video.size() == d.video.size());
  CHECK(back.music[2].name == d.music[2].name && back.music[2].play == d.music[2].play);
  CHECK(parse_stations(R"({"music": [{"name": "One", "play": "search:x"}, {"play": ["search:y"]}, {"name": "empty"}]})",
                       back, err));
  CHECK(back.music.size() == 2 && back.music[0].play.size() == 1 && back.music[1].name == "search:y" && back.video.empty());
  CHECK(!parse_stations("{\"music\": 3}", back, err) && !err.empty());
  CHECK(!parse_stations("not json", back, err));
}

static void test_cookies() {
  std::vector<WebCookie> c = {
      {".youtube.com", "/", "SAPISID", "abc", true, false, 1900000000.5},
      {".youtube.com", "/", "LOGIN_INFO", "xyz", true, false, 1900000000},
      {"www.youtube.com", "/", "PREF", "f6=40000000", false, true, 0},
      {".google.com", "/", "SID", "g", false, false, 1900000000},
      {".claude.ai", "/", "sessionKey", "nope", true, false, 1900000000},
      {".youtube.com", "/", "BAD", "tab\there", false, false, 0},
  };
  CHECK(youtube_signed_in(c));
  std::string txt = netscape_cookies(c);
  CHECK(txt.rfind("# Netscape HTTP Cookie File", 0) == 0);
  CHECK(txt.find(".youtube.com\tTRUE\t/\tTRUE\t1900000000\tSAPISID\tabc\n") != std::string::npos);
  CHECK(txt.find("www.youtube.com\tFALSE\t/\tFALSE\t0\tPREF\tf6=40000000\n") != std::string::npos);
  CHECK(txt.find("SID\tg") != std::string::npos);
  CHECK(txt.find("claude") == std::string::npos && txt.find("BAD") == std::string::npos);  // only YouTube's and Google's
  CHECK(youtube_signed_in(txt));
  std::vector<WebCookie> out = {{".youtube.com", "/", "PREF", "x", false, false, 0}};
  CHECK(!youtube_signed_in(out) && !youtube_signed_in(netscape_cookies(out)));
  std::vector<WebCookie> fake = {{".notyoutube.com", "/", "SAPISID", "a", true, false, 0},
                                 {".notyoutube.com", "/", "LOGIN_INFO", "b", true, false, 0}};
  CHECK(!youtube_signed_in(fake) && netscape_cookies(fake).find("SAPISID") == std::string::npos);
  CHECK(is_youtube_host("https://music.youtube.com/") && is_youtube_host("https://www.youtube.com/watch?v=1"));
  CHECK(is_youtube_host("https://youtube.com") && !is_youtube_host("https://accounts.google.com/x"));
  CHECK(!is_youtube_host("https://youtube.com.evil.example/") && !is_youtube_host("https://notyoutube.com/"));
}

static void test_face() {
  using P = RadioHit::Part;
  CHECK(radio_hit(0.1f, 0.1f, false).part == P::Power);  // off: anywhere switches it on
  CHECK(radio_hit(0.1f, 0.1f, true).part == P::None);    // on: the grille is just a grille
  CHECK(radio_hit(1.5f, 0.5f, false).part == P::None);
  for (int i = 0; i < 5; ++i) {
    int x0, y0, x1, y1;
    radio_button_rect(i, x0, y0, x1, y1);
    CHECK(x1 > x0 && y1 > y0 && x1 <= kRadioW && y1 <= kRadioH);
    CHECK(int(radio_hit((x0 + x1) / 2.f / kRadioW, (y0 + y1) / 2.f / kRadioH, true).part) == i + 1);
  }
  int dx0, dy0, dx1, dy1, gx0, gy0, gx1, gy1;
  radio_display_rect(dx0, dy0, dx1, dy1);
  radio_grille_rect(gx0, gy0, gx1, gy1);
  CHECK(gx1 < dx0 && dy1 < kRadioH);
}

static void test_spots() {
  RadioSpot m = default_radio_spot(RadioKind::Music), v = default_radio_spot(RadioKind::Video);
  CHECK(m.centre.x < 0 && v.centre.x > 0);
  CHECK(dot(m.out, Vec3{0, 0, 0} - m.centre) > 0 && dot(v.out, Vec3{0, 0, 0} - v.centre) > 0);  // turned to you
  Panel p = radio_panel(m);
  CHECK(near(p.centre().x, m.centre.x) && near(p.centre().y, m.centre.y) && near(p.centre().z, m.centre.z));
  CHECK(dot(p.out(), m.out) > 0.99f && near(p.panel_height(), m.width * kRadioH / kRadioW));

  float desk[4] = {1, 2, 3, 90}, other[4] = {5, 2, 3, 90};
  RadioState s;
  s.spot[1] = RadioSpot{{2, 0.5f, -3}, {0, 0, 1}, 0.8f};
  s.station[0] = 3, s.station[1] = 1, s.volume[0] = 40;
  std::string text = radio_state_text(desk, s);
  RadioState back = radio_state_from_text(text, desk);
  CHECK(!back.spot[0] && back.spot[1] && near(back.spot[1]->centre.x, 2) && near(back.spot[1]->width, 0.8f));
  CHECK(back.station[0] == 3 && back.station[1] == 1 && near(back.volume[0], 40) && near(back.volume[1], 70));
  RadioState moved = radio_state_from_text(text, other);  // another desk: where they stood is forgotten
  CHECK(!moved.spot[1] && moved.station[0] == 3);
  RadioState junk = radio_state_from_text("desk 1 2 3 90\nvideo 1 1 1 0 0 0.6\nmusic-volume 400\n", desk);
  CHECK(!junk.spot[1] && near(junk.volume[0], 100));  // no way to face; volume kept in range
}

int main() {
  test_lines();
  test_stations();
  test_cookies();
  test_face();
  test_spots();
  std::printf("%d checks, %d failed\n", g_checks, g_failed);
  return g_failed ? 1 : 0;
}
