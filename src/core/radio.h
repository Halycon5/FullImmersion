// The radios: two in the room you just switch on. One plays music from Milk's YouTube Music (her likes, her
// supermix) or, until she signs in, stations made from what she loves; the other plays videos from her YouTube
// (what it recommends her, her subscriptions) on the TV. Nothing runs in a browser: the app plays them itself
// (libmpv, with yt-dlp finding the streams; see src/app/radio.h).
//
// Here, the parts with no platform: the stations and radio.json, the cookies.txt yt-dlp reads her sign-in from,
// the radio's face (what a point on it is) and where the radios stand. Milk's stations, in
// %APPDATA%\FullImmersion\radio\radio.json:
//
//   {"music": [{"name": "My likes", "play": ["liked-music"]},
//              {"name": "Femtanyl & friends", "play": ["mix:DmosSTWbp1M", "search:sewerslvt"]}, ...],
//    "video": [{"name": "For me", "play": ["recommended"]}, ...]}
//
// What a station plays (one or more, mixed): a YouTube or YouTube Music link (a playlist, a channel, a video), or
//   liked-music, supermix                      her YouTube Music likes and her supermix (signed in)
//   recommended, subscriptions, watch-later, liked-videos, history   her YouTube (signed in)
//   mix:<video id>                             YouTube's radio from that song or video: more like it
//   search:<words>                             the top results for the words (music: YouTube Music's songs)
//   new:<words>                                the newest uploads for the words
#pragma once
#include "core/room.h"
#include "core/vec.h"
#include <optional>
#include <string>
#include <vector>

namespace fi {

enum class RadioKind { Music = 0, Video = 1 };
// Where the spawn menu's "Sign in to YouTube" opens: Google's sign-in, back to YouTube Music after.
inline constexpr const char* kYoutubeSignIn =
    "https://accounts.google.com/ServiceLogin?service=youtube&continue=https%3A%2F%2Fmusic.youtube.com%2F";
constexpr int kRadioCount = 2;

struct RadioStation {
  std::string name;
  std::vector<std::string> play;  // what it plays, as above
};
struct RadioStations {
  std::vector<RadioStation> music, video;
  const std::vector<RadioStation>& of(RadioKind k) const { return k == RadioKind::Music ? music : video; }
};

RadioStations default_stations();
bool parse_stations(const std::string& text, RadioStations& out, std::string& err);
std::string stations_to_json(const RadioStations& s);

// Whether a station's line needs her signed in (her likes, her feed); a search doesn't.
bool needs_sign_in(const std::string& play);
bool needs_sign_in(const RadioStation& s);  // all of its lines do: nothing to play without
// What the player is given for a line: a link, or "ytdl://..." for what only yt-dlp knows ("ytdl://:ytrec",
// "ytdl://ytsearch20:rimworld"). Empty: a line it doesn't understand.
std::string play_url(const std::string& play, RadioKind kind);
// The lines of a station the radio can play now (signed in or not), as play_url()s, in order.
std::vector<std::string> station_urls(const RadioStation& s, RadioKind kind, bool signed_in);
// The next station after `from` (-1: the first) that has something to play now; -1 if none has.
int next_station(const RadioStations& s, RadioKind kind, int from, bool signed_in);

// A cookie from the sign-in page (Edge's cookie manager), for cookies.txt.
struct WebCookie {
  std::string domain, path = "/", name, value;
  bool secure = false, session = false;
  double expires = 0;  // seconds since 1970 (session cookies: none)
};
// The Netscape cookies.txt that yt-dlp reads (--cookies): YouTube's and Google's cookies only.
std::string netscape_cookies(const std::vector<WebCookie>& cookies);
// Signed in to YouTube: the cookies hold its sign-in (SAPISID / __Secure-3PAPISID, LOGIN_INFO).
bool youtube_signed_in(const std::vector<WebCookie>& cookies);
bool youtube_signed_in(const std::string& cookies_txt);  // the same, read from a cookies.txt
bool is_youtube_host(const std::string& url);            // youtube.com, music.youtube.com, m.youtube.com, ...

// The radio's face: a picture kRadioW x kRadioH. A speaker grille on the left, a little display (the station,
// what plays, the time) on the right, and a row of buttons under the display: power, station, previous,
// play/pause, next. Off, the whole face is the power button: click it anywhere and it comes on.
constexpr int kRadioW = 960, kRadioH = 440;
struct RadioHit {
  enum class Part { None, Power, Station, Previous, TogglePlay, Next } part = Part::None;
};
RadioHit radio_hit(float u, float v, bool on);
void radio_button_rect(int i, int& x0, int& y0, int& x1, int& y1);  // button i of 5, in RadioHit's order from Power
void radio_display_rect(int& x0, int& y0, int& x1, int& y1);
void radio_grille_rect(int& x0, int& y0, int& x1, int& y1);

// Where a radio stands: its face's middle and the way it looks (flat), in the room's space, and how wide.
struct RadioSpot {
  Vec3 centre;
  Vec3 out{0, 0, 1};
  float width = 0.6f;
};
// Beside the desk, either side of where the screens are, turned to you: music on the left, video on the right.
RadioSpot default_radio_spot(RadioKind k);
Panel radio_panel(const RadioSpot& s);  // its face, as a bare panel

// radio.txt in the data folder: the desk's spot ("x y z yaw"), each radio's spot and the station it's on, so
// radios put by one desk aren't left in the air by another (their stations are kept either way).
struct RadioState {
  std::optional<RadioSpot> spot[kRadioCount];
  int station[kRadioCount] = {-1, -1};
  float volume[kRadioCount] = {70, 70};
};
std::string radio_state_text(const float desk[4], const RadioState& s);
RadioState radio_state_from_text(const std::string& text, const float desk[4]);

}  // namespace fi
