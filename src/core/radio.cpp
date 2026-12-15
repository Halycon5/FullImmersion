#include "core/radio.h"
#include "core/json.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace fi {

namespace {

std::string lower(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}
bool starts(const std::string& s, const char* p) { return lower(s).rfind(p, 0) == 0; }
std::string trim(const std::string& s) {
  size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
  return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

// The words of a line naming her own YouTube, and what yt-dlp calls each.
struct Own {
  const char* word;
  const char* url;
};
constexpr Own kOwn[] = {
    {"liked-music", "https://music.youtube.com/playlist?list=LM"},
    {"supermix", "https://music.youtube.com/playlist?list=RDTMAK5uy_kset8DisdE7LSD4TNjEVvrKRTmG7a56sY"},
    {"recommended", "ytdl://:ytrec"},
    {"subscriptions", "ytdl://:ytsubs"},
    {"watch-later", "ytdl://:ytwatchlater"},
    {"liked-videos", "https://www.youtube.com/playlist?list=LL"},
    {"history", "ytdl://:ythis"},
};

void add_list(std::ostringstream& o, const std::vector<RadioStation>& list) {
  o << "[";
  for (size_t i = 0; i < list.size(); ++i) {
    o << (i ? ",\n    " : "\n    ") << "{\"name\": " << json::quote(list[i].name) << ", \"play\": [";
    for (size_t k = 0; k < list[i].play.size(); ++k) o << (k ? ", " : "") << json::quote(list[i].play[k]);
    o << "]}";
  }
  o << "\n  ]";
}

bool read_list(const json::Value* v, std::vector<RadioStation>& out, const char* which, std::string& err) {
  out.clear();
  if (!v) return true;
  if (v->kind != json::Value::Kind::Array) {
    err = std::string("radio.json's \"") + which + "\" isn't a [...] list";
    return false;
  }
  for (auto& o : v->a) {
    if (o.kind != json::Value::Kind::Object) continue;
    RadioStation s;
    s.name = trim(o.str("name"));
    if (const json::Value* p = o.get("play")) {
      if (p->kind == json::Value::Kind::String) s.play.push_back(trim(p->s));
      else if (p->kind == json::Value::Kind::Array)
        for (auto& x : p->a)
          if (x.kind == json::Value::Kind::String && !trim(x.s).empty()) s.play.push_back(trim(x.s));
    }
    if (s.play.empty()) continue;
    if (s.name.empty()) s.name = s.play[0];
    out.push_back(std::move(s));
  }
  return true;
}

// Words for a link's query: letters and digits as they are, the rest %XX (UTF-8 bytes).
std::string query_words(const std::string& w) {
  std::string out;
  const char* hex = "0123456789ABCDEF";
  for (unsigned char c : w) {
    if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') out += char(c);
    else if (c == ' ') out += "%20";
    else out += '%', out += hex[c >> 4], out += hex[c & 15];
  }
  return out;
}
bool video_id(const std::string& id) {
  return id.size() == 11 && std::all_of(id.begin(), id.end(), [](unsigned char c) { return std::isalnum(c) || c == '-' || c == '_'; });
}

bool host_ends(const std::string& host, const std::string& domain) {
  return host == domain || (host.size() > domain.size() && host.compare(host.size() - domain.size(), domain.size(), domain) == 0 &&
                            host[host.size() - domain.size() - 1] == '.');
}

}  // namespace

RadioStations default_stations() {
  RadioStations s;
  s.music = {
      {"My likes", {"liked-music"}},
      {"My supermix", {"supermix"}},
      // YouTube's own radio from a song: what plays next is like it. (Searching for "femtanyl" finds fentanyl.)
      {"Femtanyl & friends", {"mix:DmosSTWbp1M", "mix:5pXmU9bdyrw"}},  // ALL THE TIME; Sewerslvt, Pretty Cvnt
      {"LAPFOX & Halley Labs", {"mix:H85vAfi_Kho", "mix:j9X-8cli1HM"}},  // I Still See Your Face...; LAB RAT
      {"Hyperpop", {"mix:VTgJWG-z0qg"}},                                 // 100 gecs, money machine
      {"Green Day", {"mix:gS86jipcKzw"}},                                // Basket Case
  };
  s.video = {
      {"For me", {"recommended"}},
      {"My subscriptions", {"subscriptions"}},
      {"Watch later", {"watch-later"}},
      {"RimWorld", {"new:rimworld"}},
      {"Making games", {"new:unreal engine 5", "new:comfyui"}},
      {"Tabletop", {"new:d&d 5e"}},
  };
  return s;
}

bool parse_stations(const std::string& text, RadioStations& out, std::string& err) {
  json::Value root;
  if (!json::parse(text, root) || root.kind != json::Value::Kind::Object) {
    err = "radio.json isn't a JSON object (a missing comma or quote?)";
    return false;
  }
  RadioStations got;
  if (!read_list(root.get("music"), got.music, "music", err) || !read_list(root.get("video"), got.video, "video", err))
    return false;
  out = std::move(got);
  return true;
}

std::string stations_to_json(const RadioStations& s) {
  std::ostringstream o;
  o << "{\n  \"music\": ";
  add_list(o, s.music);
  o << ",\n  \"video\": ";
  add_list(o, s.video);
  o << "\n}\n";
  return o.str();
}

bool needs_sign_in(const std::string& play) {
  std::string p = lower(trim(play));
  for (auto& o : kOwn)
    if (p == o.word) return true;
  return false;
}

bool needs_sign_in(const RadioStation& s) {
  return !s.play.empty() && std::all_of(s.play.begin(), s.play.end(), [](auto& p) { return needs_sign_in(p); });
}

std::string play_url(const std::string& play, RadioKind kind) {
  std::string p = trim(play);
  if (p.empty()) return {};
  std::string l = lower(p);
  for (auto& o : kOwn)
    if (l == o.word) return o.url;
  auto words = [&](size_t from) { return trim(p.substr(from)); };
  if (starts(p, "mix:")) {
    std::string id = words(4);
    return video_id(id) ? "https://www.youtube.com/watch?v=" + id + "&list=RD" + id : std::string();
  }
  if (starts(p, "search:")) {
    if (words(7).empty()) return {};
    if (kind == RadioKind::Music) return "https://music.youtube.com/search?q=" + query_words(words(7)) + "#songs";
    return "ytdl://ytsearch20:" + words(7);
  }
  if (starts(p, "new:"))  // the search, newest first (sp: YouTube's "upload date" sort)
    return words(4).empty() ? std::string()
                            : "https://www.youtube.com/results?search_query=" + query_words(words(4)) + "&sp=CAI%253D";
  if (starts(p, "https://") || starts(p, "http://") || starts(p, "ytdl://")) {
    if (std::any_of(p.begin(), p.end(), [](unsigned char c) { return c <= ' '; }) && !starts(p, "ytdl://")) return {};
    return p;
  }
  return {};
}

std::vector<std::string> station_urls(const RadioStation& s, RadioKind kind, bool signed_in) {
  std::vector<std::string> out;
  for (auto& p : s.play) {
    if (!signed_in && needs_sign_in(p)) continue;
    std::string u = play_url(p, kind);
    if (!u.empty()) out.push_back(u);
  }
  return out;
}

int next_station(const RadioStations& s, RadioKind kind, int from, bool signed_in) {
  const auto& list = s.of(kind);
  int n = int(list.size());
  for (int k = 1; k <= n; ++k) {
    int i = ((from < 0 ? -1 : from) + k) % n;
    if (i < 0) i += n;
    if (!station_urls(list[i], kind, signed_in).empty()) return i;
  }
  return -1;
}

std::string netscape_cookies(const std::vector<WebCookie>& cookies) {
  std::ostringstream o;
  o << "# Netscape HTTP Cookie File\n# Written by FullImmersion from its YouTube sign-in, for yt-dlp.\n\n";
  for (auto& c : cookies) {
    std::string host = lower(c.domain);
    std::string bare = !host.empty() && host[0] == '.' ? host.substr(1) : host;
    if (!host_ends(bare, "youtube.com") && !host_ends(bare, "google.com")) continue;
    if (c.name.empty() || c.name.find_first_of("\t\r\n") != std::string::npos ||
        c.value.find_first_of("\t\r\n") != std::string::npos)
      continue;
    bool sub = !host.empty() && host[0] == '.';
    long long exp = c.session || c.expires <= 0 ? 0 : (long long)std::floor(c.expires);
    o << host << '\t' << (sub ? "TRUE" : "FALSE") << '\t' << (c.path.empty() ? "/" : c.path) << '\t'
      << (c.secure ? "TRUE" : "FALSE") << '\t' << exp << '\t' << c.name << '\t' << c.value << '\n';
  }
  return o.str();
}

bool youtube_signed_in(const std::vector<WebCookie>& cookies) {
  bool sid = false, login = false;
  for (auto& c : cookies) {
    std::string bare = lower(c.domain);
    if (!bare.empty() && bare[0] == '.') bare = bare.substr(1);
    if (!host_ends(bare, "youtube.com") || c.value.empty()) continue;
    if (c.name == "SAPISID" || c.name == "__Secure-3PAPISID") sid = true;
    if (c.name == "LOGIN_INFO") login = true;
  }
  return sid && login;
}

bool youtube_signed_in(const std::string& txt) {
  std::vector<WebCookie> got;
  std::istringstream in(txt);
  std::string line;
  while (std::getline(in, line)) {
    if (line.empty() || line[0] == '#') continue;
    std::vector<std::string> f;
    size_t a = 0;
    for (size_t b; (b = line.find('\t', a)) != std::string::npos; a = b + 1) f.push_back(line.substr(a, b - a));
    f.push_back(line.substr(a));
    if (f.size() < 7) continue;
    WebCookie c;
    c.domain = f[0], c.name = f[5], c.value = trim(f[6]);
    got.push_back(c);
  }
  return youtube_signed_in(got);
}

bool is_youtube_host(const std::string& url) {
  std::string u = lower(url);
  for (const char* p : {"https://", "http://"})
    if (u.rfind(p, 0) == 0) {
      std::string host = u.substr(std::char_traits<char>::length(p));
      host = host.substr(0, host.find_first_of("/?#:"));
      return host_ends(host, "youtube.com");
    }
  return false;
}

// --- the face ---
namespace {
constexpr int kGrilleX0 = 36, kGrilleX1 = 330, kTop = 70, kBottom = kRadioH - 36;
constexpr int kDispX0 = 370, kDispX1 = kRadioW - 36, kDispY0 = 70, kDispY1 = 270;
constexpr int kBtnY0 = 300, kBtnY1 = kRadioH - 36;
}  // namespace

void radio_grille_rect(int& x0, int& y0, int& x1, int& y1) { x0 = kGrilleX0, y0 = kTop, x1 = kGrilleX1, y1 = kBottom; }
void radio_display_rect(int& x0, int& y0, int& x1, int& y1) { x0 = kDispX0, y0 = kDispY0, x1 = kDispX1, y1 = kDispY1; }
void radio_button_rect(int i, int& x0, int& y0, int& x1, int& y1) {
  int w = (kDispX1 - kDispX0) / 5;
  x0 = kDispX0 + i * w + 6, x1 = kDispX0 + (i + 1) * w - 6;
  y0 = kBtnY0, y1 = kBtnY1;
}

RadioHit radio_hit(float u, float v, bool on) {
  RadioHit h;
  if (u < 0 || v < 0 || u > 1 || v > 1) return h;
  if (!on) {  // off: anywhere on it switches it on
    h.part = RadioHit::Part::Power;
    return h;
  }
  float x = u * kRadioW, y = v * kRadioH;
  for (int i = 0; i < 5; ++i) {
    int x0, y0, x1, y1;
    radio_button_rect(i, x0, y0, x1, y1);
    if (x >= x0 - 6 && x <= x1 + 6 && y >= y0 - 6 && y <= y1 + 6) {
      h.part = RadioHit::Part(i + 1);
      return h;
    }
  }
  return h;
}

RadioSpot default_radio_spot(RadioKind k) {
  RadioSpot s;
  float side = k == RadioKind::Music ? -1.f : 1.f;
  s.centre = {side * 1.25f, -0.45f, -1.1f};
  s.out = normalize(Vec3{-s.centre.x, 0, -s.centre.z});  // turned to the desk
  return s;
}

Panel radio_panel(const RadioSpot& s) {
  Panel p;
  p.exe = "radio";
  p.width = s.width;
  p.aspect = float(kRadioH) / float(kRadioW);
  p.set_pose(s.centre, s.out);
  return p;
}

std::string radio_state_text(const float desk[4], const RadioState& s) {
  std::ostringstream o;
  char buf[200];
  std::snprintf(buf, sizeof buf, "desk %.3f %.3f %.3f %.3f\n", desk[0], desk[1], desk[2], desk[3]);
  o << buf;
  const char* names[kRadioCount] = {"music", "video"};
  for (int i = 0; i < kRadioCount; ++i) {
    if (const auto& p = s.spot[i]) {
      std::snprintf(buf, sizeof buf, "%s %.4f %.4f %.4f %.4f %.4f %.3f\n", names[i], p->centre.x, p->centre.y,
                    p->centre.z, p->out.x, p->out.z, p->width);
      o << buf;
    }
    std::snprintf(buf, sizeof buf, "%s-station %d\n%s-volume %.0f\n", names[i], s.station[i], names[i], s.volume[i]);
    o << buf;
  }
  return o.str();
}

RadioState radio_state_from_text(const std::string& text, const float desk[4]) {
  RadioState s;
  std::istringstream in(text);
  std::string line;
  bool same_desk = false;
  while (std::getline(in, line)) {
    std::istringstream l(line);
    std::string w;
    if (!(l >> w)) continue;
    if (w == "desk") {
      float d[4];
      if (l >> d[0] >> d[1] >> d[2] >> d[3]) {
        same_desk = true;
        for (int i = 0; i < 4; ++i)
          if (std::fabs(d[i] - desk[i]) > 0.01f) same_desk = false;
      }
      continue;
    }
    for (int i = 0; i < kRadioCount; ++i) {
      std::string name = i == 0 ? "music" : "video";
      if (w == name && same_desk) {
        RadioSpot p;
        if (l >> p.centre.x >> p.centre.y >> p.centre.z >> p.out.x >> p.out.z) {
          if (!(l >> p.width)) p.width = 0.6f;
          p.out.y = 0;
          if (length(p.out) > 0.5f && p.width >= 0.15f && p.width <= 4) {
            p.out = normalize(p.out);
            s.spot[i] = p;
          }
        }
      } else if (w == name + "-station") {
        int st;
        if (l >> st) s.station[i] = std::max(-1, st);
      } else if (w == name + "-volume") {
        float v;
        if (l >> v) s.volume[i] = std::clamp(v, 0.f, 100.f);
      }
    }
  }
  return s;
}

}  // namespace fi
