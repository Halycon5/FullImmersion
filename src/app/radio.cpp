#include "app/radio.h"
#include "app/tv.h"
#include "common/desktop.h"
#include <algorithm>
#include <chrono>
#include <cstring>
#include <fstream>
#include <random>
#include <sstream>
#include <type_traits>

namespace fi {

// --- libmpv, found at run time ---
// The few parts of libmpv's client API (mpv/client.h) and render API (mpv/render.h) the radios use. Its ABI is
// stable (client API 2.x); these are copied from its headers.
namespace mpv {
enum Format { kNone = 0, kString = 1, kFlag = 3, kInt64 = 4, kDouble = 5 };
enum EventId {
  kEventNone = 0, kShutdown = 1, kLogMessage = 2, kStartFile = 6, kEndFile = 7, kFileLoaded = 8,
  kPropertyChange = 22,
};
enum EndReason { kEof = 0, kStop = 2, kQuit = 3, kError = 4, kRedirect = 5 };
struct Event {
  int event_id;
  int error;
  uint64_t reply_userdata;
  void* data;
};
struct EventProperty {
  const char* name;
  int format;
  void* data;
};
struct EventLogMessage {
  const char* prefix;
  const char* level;
  const char* text;
  int log_level;
};
struct EventEndFile {
  int reason;
  int error;
};
enum RenderParamType { kInvalid = 0, kApiType = 1, kSwSize = 17, kSwFormat = 18, kSwStride = 19, kSwPointer = 20 };
struct RenderParam {
  int type;
  void* data;
};
constexpr uint64_t kUpdateFrame = 1;
}  // namespace mpv

struct MpvLib {
  HMODULE dll = nullptr;
  unsigned long (*client_api_version)() = nullptr;
  void* (*create)() = nullptr;
  int (*initialize)(void*) = nullptr;
  void (*terminate_destroy)(void*) = nullptr;
  int (*set_option_string)(void*, const char*, const char*) = nullptr;
  int (*command)(void*, const char**) = nullptr;
  int (*command_async)(void*, uint64_t, const char**) = nullptr;
  int (*set_property_string)(void*, const char*, const char*) = nullptr;
  int (*observe_property)(void*, uint64_t, const char*, int) = nullptr;
  mpv::Event* (*wait_event)(void*, double) = nullptr;
  void (*wakeup)(void*) = nullptr;
  const char* (*error_string)(int) = nullptr;
  int (*request_log_messages)(void*, const char*) = nullptr;
  int (*render_context_create)(void**, void*, mpv::RenderParam*) = nullptr;
  void (*render_context_set_update_callback)(void*, void (*)(void*), void*) = nullptr;
  uint64_t (*render_context_update)(void*) = nullptr;
  int (*render_context_render)(void*, mpv::RenderParam*) = nullptr;
  void (*render_context_free)(void*) = nullptr;

  bool load(const std::wstring& path, std::string& err) {
    // Its own folder first for what it needs (it's one file, but be kind to builds that aren't).
    dll = LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!dll) {
      err = "couldn't load " + narrow(path) + " (error " + std::to_string(GetLastError()) + ")";
      return false;
    }
    bool all = true;
    auto get = [&](auto& fn, const char* name) {
      fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(GetProcAddress(dll, name));
      if (!fn) {
        all = false;
        err = std::string("libmpv has no ") + name;
      }
    };
    get(client_api_version, "mpv_client_api_version");
    get(create, "mpv_create");
    get(initialize, "mpv_initialize");
    get(terminate_destroy, "mpv_terminate_destroy");
    get(set_option_string, "mpv_set_option_string");
    get(command, "mpv_command");
    get(command_async, "mpv_command_async");
    get(set_property_string, "mpv_set_property_string");
    get(observe_property, "mpv_observe_property");
    get(wait_event, "mpv_wait_event");
    get(wakeup, "mpv_wakeup");
    get(error_string, "mpv_error_string");
    get(request_log_messages, "mpv_request_log_messages");
    get(render_context_create, "mpv_render_context_create");
    get(render_context_set_update_callback, "mpv_render_context_set_update_callback");
    get(render_context_update, "mpv_render_context_update");
    get(render_context_render, "mpv_render_context_render");
    get(render_context_free, "mpv_render_context_free");
    if (all && (client_api_version() >> 16) != 2) {
      err = "libmpv's client API is " + std::to_string(client_api_version() >> 16) + ".x, not 2.x";
      all = false;
    }
    if (!all) {
      FreeLibrary(dll);
      dll = nullptr;
    }
    return all;
  }
  ~MpvLib() {
    if (dll) FreeLibrary(dll);
  }
};

namespace {

bool file_exists(const std::wstring& p) {
  DWORD a = GetFileAttributesW(p.c_str());
  return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}
std::wstring exe_dir() {
  wchar_t buf[MAX_PATH];
  DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
  std::wstring p(buf, n);
  return p.substr(0, p.find_last_of(L"\\/"));
}
// A program's file: in `dir`, beside FullImmersion.exe, or on the PATH. Empty if none.
std::wstring find_part(const std::wstring& dir, const wchar_t* name) {
  for (const std::wstring& d : {dir, exe_dir()})
    if (file_exists(d + L"\\" + name)) return d + L"\\" + name;
  wchar_t buf[MAX_PATH];
  DWORD n = SearchPathW(nullptr, name, nullptr, MAX_PATH, buf, nullptr);
  return n > 0 && n < MAX_PATH ? std::wstring(buf, n) : std::wstring();
}
std::string read_file(const std::wstring& path) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return {};
  std::stringstream ss;
  ss << f.rdbuf();
  return ss.str();
}
void write_file(const std::wstring& path, const std::string& text) {
  std::wstring tmp = path + L".tmp";
  {
    std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
    f << text;
  }
  MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
}
int64_t file_time(const std::wstring& path) {
  WIN32_FILE_ATTRIBUTE_DATA d{};
  if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &d)) return -1;
  return (int64_t(d.ftLastWriteTime.dwHighDateTime) << 32) | d.ftLastWriteTime.dwLowDateTime;
}

}  // namespace

// --- a player ---

void on_mpv_update(void* p) {  // libmpv's thread: a new picture may be ready (no mpv calls here)
  auto* pl = static_cast<Player*>(p);
  {
    std::lock_guard<std::mutex> l(pl->wake_mu_);
    pl->redraw_ = true;
  }
  pl->wake_.notify_one();
}

Player::Player(const MpvLib& lib, bool video, const std::wstring& ytdl, const std::wstring& cookies, Log log)
    : lib_(lib), video_(video), log_(std::move(log)) {
  mpv_ = lib_.create();
  if (!mpv_) return;
  auto opt = [&](const char* k, const std::string& v) {
    int e = lib_.set_option_string(mpv_, k, v.c_str());
    if (e < 0) log_(std::string("radio: mpv option ") + k + ": " + lib_.error_string(e));
  };
  opt("config", "no");
  opt("terminal", "no");
  opt("input-default-bindings", "no");
  opt("osc", "no");
  opt("idle", "yes");
  opt("loop-playlist", "inf");
  opt("ytdl", "yes");
  opt("audio-display", "no");  // a song's cover isn't a picture to show
  opt("network-timeout", "20");
  opt("demuxer-max-bytes", "64MiB");
  if (video_) {
    opt("vo", "libmpv");
    opt("ytdl-format", "bestvideo[height<=720][vcodec^=avc1]+bestaudio/best[height<=720]/best");
  } else {
    opt("vo", "null");
    opt("vid", "no");
    opt("ytdl-format", "bestaudio/best");
  }
  // (Key=value lists, whole: the "-append" forms are the command line's only.)
  if (!ytdl.empty()) opt("script-opts", "ytdl_hook-ytdl_path=" + narrow(ytdl));
  // A playlist link plays the list (a mix's too), its first hundred: YouTube's mixes and searches go on and on.
  std::string raw = "yes-playlist=,playlist-end=100";
  if (!cookies.empty() && file_exists(cookies)) raw += ",cookies=" + narrow(cookies);
  // YouTube needs yt-dlp to run its JavaScript: Deno is found by itself; Node only when asked for.
  if (find_part(L"", L"deno.exe").empty() && !find_part(L"", L"node.exe").empty()) raw += ",js-runtimes=node";
  opt("ytdl-raw-options", raw);

  if (lib_.initialize(mpv_) < 0) {
    log_("radio: libmpv wouldn't start");
    lib_.terminate_destroy(mpv_);
    mpv_ = nullptr;
    return;
  }
  lib_.request_log_messages(mpv_, "warn");
  uint64_t id = 1;
  lib_.observe_property(mpv_, id++, "media-title", mpv::kString);
  lib_.observe_property(mpv_, id++, "metadata/by-key/artist", mpv::kString);
  lib_.observe_property(mpv_, id++, "time-pos", mpv::kDouble);
  lib_.observe_property(mpv_, id++, "duration", mpv::kDouble);
  lib_.observe_property(mpv_, id++, "pause", mpv::kFlag);
  lib_.observe_property(mpv_, id++, "idle-active", mpv::kFlag);
  lib_.observe_property(mpv_, id++, "paused-for-cache", mpv::kFlag);
  lib_.observe_property(mpv_, id++, "playlist-count", mpv::kInt64);
  if (video_) {
    lib_.observe_property(mpv_, id++, "dwidth", mpv::kInt64);
    lib_.observe_property(mpv_, id++, "dheight", mpv::kInt64);
    const char* sw = "sw";
    mpv::RenderParam params[] = {{mpv::kApiType, (void*)sw}, {mpv::kInvalid, nullptr}};
    if (lib_.render_context_create(&render_, mpv_, params) < 0) {
      log_("radio: libmpv's picture maker wouldn't start (the video radio plays sound only)");
      render_ = nullptr;
    } else {
      lib_.render_context_set_update_callback(render_, on_mpv_update, this);
      renderer_ = std::thread([this] { render(); });
    }
  }
  events_ = std::thread([this] { events(); });
}

Player::~Player() {
  stop_ = true;
  if (renderer_.joinable()) {
    {
      std::lock_guard<std::mutex> l(wake_mu_);
      redraw_ = true;
    }
    wake_.notify_one();
    renderer_.join();
  }
  if (render_) lib_.render_context_free(render_);
  if (mpv_) lib_.wakeup(mpv_);
  if (events_.joinable()) events_.join();
  if (mpv_) lib_.terminate_destroy(mpv_);
}

void Player::play(const std::vector<std::string>& urls) {
  if (!mpv_ || urls.empty()) return;
  std::vector<std::string> order = urls;
  std::shuffle(order.begin(), order.end(), std::mt19937(unsigned(std::chrono::steady_clock::now().time_since_epoch().count())));
  for (size_t i = 0; i < order.size(); ++i) {
    const char* args[] = {"loadfile", order[i].c_str(), i ? "append" : "replace", nullptr};
    lib_.command_async(mpv_, 0, args);
  }
  std::lock_guard<std::mutex> l(mu_);
  st_.loading = true;
  st_.error.clear();
}

void Player::command(MediaCommand c, double seconds) {
  if (!mpv_) return;
  std::string s = std::to_string(seconds);
  const char* a[5] = {};
  switch (c) {
    case MediaCommand::TogglePlay: a[0] = "cycle", a[1] = "pause"; break;
    case MediaCommand::Stop: a[0] = "set", a[1] = "pause", a[2] = "yes"; break;  // stop keeps the station (a pause)
    case MediaCommand::Next: a[0] = "playlist-next", a[1] = "force"; break;
    case MediaCommand::Previous: a[0] = "playlist-prev", a[1] = "force"; break;
    case MediaCommand::Back: a[0] = "seek", a[1] = "-10", a[2] = "relative"; break;
    case MediaCommand::Ahead: a[0] = "seek", a[1] = "10", a[2] = "relative"; break;
    case MediaCommand::SeekTo: a[0] = "seek", a[1] = s.c_str(), a[2] = "absolute"; break;
  }
  lib_.command_async(mpv_, 0, a);
  if (c == MediaCommand::Next || c == MediaCommand::Previous) {
    std::lock_guard<std::mutex> l(mu_);
    st_.loading = true;
  }
}

void Player::volume(float v) {
  if (mpv_) lib_.set_property_string(mpv_, "volume", std::to_string(int(std::clamp(v, 0.f, 100.f))).c_str());
}

Player::State Player::state() const {
  std::lock_guard<std::mutex> l(mu_);
  return st_;
}

bool Player::frame(uint64_t& serial, std::vector<uint32_t>& px, int& w, int& h) const {
  std::lock_guard<std::mutex> l(mu_);
  if (serial_ == serial || px_.empty()) return false;
  serial = serial_;
  px = px_;
  w = pw_, h = ph_;
  return true;
}

void Player::events() {
  std::string last_error;
  while (!stop_) {
    mpv::Event* e = lib_.wait_event(mpv_, 0.5);
    if (!e || e->event_id == mpv::kEventNone) continue;
    if (e->event_id == mpv::kShutdown) break;
    std::lock_guard<std::mutex> l(mu_);
    switch (e->event_id) {
      case mpv::kPropertyChange: {
        auto* p = static_cast<mpv::EventProperty*>(e->data);
        std::string name = p->name;
        bool has = p->format != mpv::kNone && p->data;
        if (name == "media-title") st_.title = has ? *static_cast<char**>(p->data) : "";
        else if (name == "metadata/by-key/artist") st_.artist = has ? *static_cast<char**>(p->data) : "";
        else if (name == "time-pos") st_.position = has ? *static_cast<double*>(p->data) : -1, st_.read_at = now_ms();
        else if (name == "duration") st_.duration = has ? *static_cast<double*>(p->data) : 0;
        else if (name == "pause") st_.paused = has && *static_cast<int*>(p->data);
        else if (name == "idle-active") st_.idle = has && *static_cast<int*>(p->data);
        else if (name == "paused-for-cache") st_.loading = has && *static_cast<int*>(p->data);
        else if (name == "playlist-count") {
          // A station's line just became its songs: mixed in with the rest (the one playing stays).
          int64_t n = has ? *static_cast<int64_t*>(p->data) : 0;
          if (n > count_ + 1) {
            const char* shuffle[] = {"playlist-shuffle", nullptr};
            lib_.command_async(mpv_, 0, shuffle);
          }
          count_ = n;
        } else if (name == "dwidth") st_.width = has ? int(*static_cast<int64_t*>(p->data)) : 0;
        else if (name == "dheight") st_.height = has ? int(*static_cast<int64_t*>(p->data)) : 0;
        break;
      }
      case mpv::kStartFile: st_.loading = true; break;
      case mpv::kFileLoaded:
        st_.loading = false;
        st_.error.clear();
        break;
      case mpv::kEndFile: {
        auto* f = static_cast<mpv::EventEndFile*>(e->data);
        if (f && f->reason == mpv::kError) {
          st_.error = std::string("couldn't play that: ") + lib_.error_string(f->error);
          if (st_.error != last_error) log_("radio: " + st_.error);
          last_error = st_.error;
        }
        break;
      }
      case mpv::kLogMessage: {
        auto* m = static_cast<mpv::EventLogMessage*>(e->data);
        std::string text = m->text ? m->text : "";
        while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) text.pop_back();
        if (text.empty()) break;
        std::string line = std::string(m->prefix ? m->prefix : "") + ": " + text;
        if (line != last_error) log_("radio: mpv " + line);
        last_error = line;
        if (m->log_level <= 20)  // an error (fatal 10, error 20): worth the display
          st_.error = text.size() > 160 ? text.substr(0, 160) : text;
        break;
      }
      default: break;
    }
  }
}

void Player::render() {
  std::vector<uint32_t> buf;
  while (true) {
    {
      std::unique_lock<std::mutex> l(wake_mu_);
      wake_.wait(l, [&] { return redraw_; });
      redraw_ = false;
    }
    if (stop_) return;
    if (!(lib_.render_context_update(render_) & mpv::kUpdateFrame)) continue;
    int vw, vh;
    {
      std::lock_guard<std::mutex> l(mu_);
      vw = st_.width, vh = st_.height;
    }
    if (vw <= 0 || vh <= 0) vw = 1280, vh = 720;
    // At most 1280 x 720 (the TV is a few metres off); a width of 16s keeps every row aligned.
    float s = std::min(1.0f, std::min(1280.0f / vw, 720.0f / vh));
    int w = std::max(16, (int(vw * s) + 15) / 16 * 16), h = std::max(2, int(vh * s));
    buf.resize(size_t(w) * h);
    int size[2] = {w, h};
    size_t stride = size_t(w) * 4;
    const char* fmt = "bgr0";
    mpv::RenderParam params[] = {{mpv::kSwSize, size},
                                 {mpv::kSwFormat, (void*)fmt},
                                 {mpv::kSwStride, &stride},
                                 {mpv::kSwPointer, buf.data()},
                                 {mpv::kInvalid, nullptr}};
    if (lib_.render_context_render(render_, params) < 0) continue;
    for (auto& p : buf) p |= 0xff000000u;  // its 0 byte is the picture's alpha
    std::lock_guard<std::mutex> l(mu_);
    px_.swap(buf);
    pw_ = w, ph_ = h;
    ++serial_;
  }
}

// --- the radios ---

Radios::Radios(ID3D11Device* device, std::wstring dir, Log log) : device_(device), dir_(std::move(dir)), log_(std::move(log)) {
  device->GetImmediateContext(ctx_.put());
  CreateDirectoryW(dir_.c_str(), nullptr);
  load_stations();
  signed_in_ = youtube_signed_in(read_file(dir_ + L"\\cookies.txt"));
  for (int i = 0; i < kRadioCount; ++i) face_[i] = radio_panel(default_radio_spot(kind(i)));
  std::string m = missing();
  log_("radio: " + std::string(signed_in_ ? "signed in to YouTube" : "not signed in to YouTube") +
       (m.empty() ? "; players ready" : "; " + m));
}

Radios::~Radios() {
  for (auto& p : player_) p.reset();
}

std::string Radios::missing() const {
  bool mpv = !find_part(dir_, L"libmpv-2.dll").empty(), ytdl = !find_part(dir_, L"yt-dlp.exe").empty();
  if (mpv && ytdl) return {};
  if (!mpv && !ytdl) return "needs libmpv-2.dll and yt-dlp.exe";
  return mpv ? "needs yt-dlp.exe" : "needs libmpv-2.dll";
}

void Radios::load_stations() {
  std::wstring path = stations_path();
  int64_t t = file_time(path);
  if (t < 0) {  // the first time: her stations to start from
    stations_ = default_stations();
    write_file(path, stations_to_json(stations_));
    stations_time_ = file_time(path);
    return;
  }
  if (t == stations_time_) return;
  stations_time_ = t;
  std::string err;
  RadioStations got;
  if (parse_stations(read_file(path), got, err)) {
    stations_ = std::move(got);
    log_("radio: stations read (" + std::to_string(stations_.music.size()) + " music, " +
         std::to_string(stations_.video.size()) + " video)");
  } else {
    log_("radio: " + err + "; keeping the stations as they were");
    if (stations_.music.empty() && stations_.video.empty()) stations_ = default_stations();
  }
}

void Radios::place(const float desk[4]) {
  std::copy(desk, desk + 4, desk_);
  RadioState old = state_;
  state_ = radio_state_from_text(read_file(dir_ + L"\\radio.txt"), desk_);
  if (placed_)  // the stations and volumes are the live ones; only where they stand is the desk's
    for (int i = 0; i < kRadioCount; ++i) state_.station[i] = old.station[i], state_.volume[i] = old.volume[i];
  placed_ = true;
  for (int i = 0; i < kRadioCount; ++i)
    face_[i] = radio_panel(state_.spot[i] ? *state_.spot[i] : default_radio_spot(kind(i)));
}

void Radios::save_state() const {
  if (!placed_) return;
  write_file(dir_ + L"\\radio.txt", radio_state_text(desk_, state_));
}

void Radios::move_live(int which, Vec3 centre, Vec3 out) {
  out.y = 0;
  if (length(out) < 0.1f) out = face_[which].out();
  out.y = 0;
  RadioSpot s;
  s.centre = centre;
  s.out = normalize(out);
  s.width = face_[which].width;
  state_.spot[which] = s;
  face_[which] = radio_panel(s);
}

bool Radios::ensure_lib() {
  if (lib_) return true;
  std::wstring dll = find_part(dir_, L"libmpv-2.dll");
  if (dll.empty()) return false;
  if (lib_tried_ && dll == mpv_dll_) return false;
  lib_tried_ = true;
  mpv_dll_ = dll;
  auto lib = std::make_unique<MpvLib>();
  std::string err;
  if (!lib->load(dll, err)) {
    log_("radio: " + err);
    return false;
  }
  log_("radio: libmpv " + std::to_string(lib->client_api_version() >> 16) + "." +
       std::to_string(lib->client_api_version() & 0xffff) + " from " + narrow(dll));
  lib_ = std::move(lib);
  return true;
}

void Radios::start(int which) {
  player_[which].reset();
  said_[which].clear();
  video_serial_ = which == 1 ? 0 : video_serial_;
  if (!ensure_lib()) {
    said_[which] = missing().empty() ? "libmpv wouldn't load (see the log)" : missing();
    return;
  }
  ytdl_ = find_part(dir_, L"yt-dlp.exe");
  if (ytdl_.empty()) {
    said_[which] = "needs yt-dlp.exe";
    return;
  }
  RadioKind k = kind(which);
  const auto& list = stations_.of(k);
  int& st = state_.station[which];
  if (st < 0 || st >= int(list.size()) || station_urls(list[st], k, signed_in_).empty())
    st = next_station(stations_, k, st >= int(list.size()) ? -1 : st - 1, signed_in_);
  if (st < 0) {
    said_[which] = "no station to play: edit radio.json";
    return;
  }
  auto urls = station_urls(list[st], k, signed_in_);
  auto p = std::make_unique<Player>(*lib_, k == RadioKind::Video, ytdl_, signed_in_ ? dir_ + L"\\cookies.txt" : L"",
                                    log_);
  if (!p->ok()) {
    said_[which] = "the player wouldn't start (see the log)";
    return;
  }
  p->volume(state_.volume[which]);
  p->play(urls);
  player_[which] = std::move(p);
  log_("radio: " + std::string(which ? "video" : "music") + " on, " + list[st].name);
}

void Radios::switch_on(int which, bool on) {
  if (on_[which] == on) return;
  on_[which] = on;
  if (on) start(which);
  else {
    player_[which].reset();
    said_[which].clear();
    log_(std::string("radio: ") + (which ? "video" : "music") + " off");
  }
  save_state();
}

std::string Radios::station_name(int which) const {
  const auto& list = stations_.of(kind(which));
  int st = state_.station[which];
  return st >= 0 && st < int(list.size()) ? list[st].name : "";
}

std::string Radios::now_playing(int which) const {
  if (!on_[which] || !player_[which]) return "";
  auto s = player_[which]->state();
  return s.title.empty() ? station_name(which) : s.title;
}

bool Radios::take_cookies(const std::vector<WebCookie>& cookies) {
  if (!youtube_signed_in(cookies)) return false;
  write_file(dir_ + L"\\cookies.txt", netscape_cookies(cookies));
  if (!signed_in_) {
    signed_in_ = true;
    log_("radio: signed in to YouTube; the radios play your own now");
    for (int i = 0; i < kRadioCount; ++i) {  // to her own stations, the first that needs the sign-in
      state_.station[i] = next_station(stations_, kind(i), -1, true);
      if (on_[i]) start(i);
    }
    save_state();
  }
  return true;
}

std::optional<std::pair<int, RadioHit>> Radios::at(const Ray& r) const {
  Room both;
  for (auto& f : face_) both.panels.push_back(f);
  auto h = both.pick(r);
  if (!h || h->handle) return std::nullopt;
  return std::make_pair(h->panel, radio_hit(h->u, h->v, on_[h->panel]));
}

std::optional<float> Radios::distance(const Ray& r) const {
  Room both;
  for (auto& f : face_) both.panels.push_back(f);
  auto h = both.pick(r);
  if (!h || h->handle) return std::nullopt;
  return h->t;
}

void Radios::hover(const Ray* r) {
  auto h = r ? at(*r) : std::nullopt;
  for (int i = 0; i < kRadioCount; ++i) hovered_[i] = h && h->first == i ? h->second.part : RadioHit::Part::None;
}

bool Radios::click(const Ray& r) {
  auto h = at(r);
  if (!h) return false;
  int i = h->first;
  using P = RadioHit::Part;
  switch (h->second.part) {
    case P::Power: switch_on(i, !on_[i]); break;
    case P::Station: {
      int st = next_station(stations_, kind(i), state_.station[i], signed_in_);
      if (st >= 0) {
        state_.station[i] = st;
        save_state();
        if (on_[i]) start(i);
        log_("radio: " + std::string(i ? "video" : "music") + " station " + station_name(i));
      }
      break;
    }
    case P::Previous: if (player_[i]) player_[i]->command(MediaCommand::Previous); break;
    case P::TogglePlay: if (player_[i]) player_[i]->command(MediaCommand::TogglePlay); break;
    case P::Next: if (player_[i]) player_[i]->command(MediaCommand::Next); break;
    case P::None: break;
  }
  return true;
}

bool Radios::wheel(const Ray& r, int steps) {
  auto h = at(r);
  if (!h) return false;
  int i = h->first;
  state_.volume[i] = std::clamp(state_.volume[i] + 5.0f * steps, 0.f, 100.f);
  if (player_[i]) player_[i]->volume(state_.volume[i]);
  save_state();
  return true;
}

void Radios::update(Tv* tv) {
  double now = now_ms();
  if (now - stations_checked_ > 2000) {
    stations_checked_ = now;
    load_stations();
  }
  // The video radio's newest picture, to the TV.
  Player* vp = on_[1] ? player_[1].get() : nullptr;
  if (vp && vp->frame(video_serial_, video_px_, video_w_, video_h_)) {
    D3D11_TEXTURE2D_DESC d{};
    if (video_tex_) video_tex_->GetDesc(&d);
    if (!video_tex_ || int(d.Width) != video_w_ || int(d.Height) != video_h_) {
      video_tex_ = nullptr, video_srv_ = nullptr;
      D3D11_TEXTURE2D_DESC td{};
      td.Width = video_w_, td.Height = video_h_, td.MipLevels = 1, td.ArraySize = 1;
      td.Format = DXGI_FORMAT_B8G8R8A8_TYPELESS;
      td.SampleDesc.Count = 1, td.Usage = D3D11_USAGE_DEFAULT, td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
      if (SUCCEEDED(device_->CreateTexture2D(&td, nullptr, video_tex_.put()))) {
        D3D11_SHADER_RESOURCE_VIEW_DESC vd{};
        vd.Format = DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
        vd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        vd.Texture2D.MipLevels = 1;
        if (FAILED(device_->CreateShaderResourceView(video_tex_.get(), &vd, video_srv_.put()))) video_tex_ = nullptr;
      }
    }
    if (video_tex_) ctx_->UpdateSubresource(video_tex_.get(), 0, nullptr, video_px_.data(), UINT(video_w_) * 4, 0);
  }
  if (tv) {
    if (vp) {
      Tv::Own own;
      auto s = vp->state();
      own.picture = video_srv_ && video_serial_ ? video_srv_.get() : nullptr;
      own.aspect = s.width > 0 && s.height > 0 ? float(s.height) / float(s.width) : 9.0f / 16;
      own.now.app = "radio";
      own.now.title = s.title.empty() ? station_name(1) : s.title;
      own.now.artist = s.artist;
      own.now.status = s.paused ? MediaSession::Status::Paused : MediaSession::Status::Playing;
      own.now.kind = MediaSession::Kind::Video;
      own.now.position = s.position;
      own.now.duration = s.duration;
      own.read_at = s.read_at;
      own.send = [this](MediaCommand c, double secs) {  // the player then, not now (it may be switched off since)
        if (on_[1] && player_[1]) player_[1]->command(c, secs);
      };
      tv->show_own(std::move(own));
    } else {
      tv->show_own(std::nullopt);
    }
  }
  for (int i = 0; i < kRadioCount; ++i) draw_face(i);
}

void Radios::draw_face(int i) {
  bool on = on_[i];
  Player::State s;
  if (player_[i]) s = player_[i]->state();
  bool playing = on && player_[i] && !s.paused && !s.idle;
  double pos = s.position;
  if (pos >= 0 && playing && s.read_at > 0) pos += (now_ms() - s.read_at) / 1000.0;
  if (s.duration > 0) pos = std::min(pos, s.duration);
  bool video = i == 1;
  std::string name = video ? "VIDEO RADIO" : "MUSIC RADIO";
  std::string line1, line2, line3;
  if (!on) {
    line1 = video ? "Videos from your YouTube" : "Music from your YouTube Music";
    line2 = "click to switch on";
    std::string m = missing();
    line3 = !m.empty() ? m : signed_in_ ? "signed in" : "not signed in: stations from searches";
  } else if (!said_[i].empty()) {
    line1 = station_name(i);
    line2 = said_[i];
  } else {
    line1 = station_name(i);
    line2 = s.loading || (s.title.empty() && s.idle) ? "tuning in..." : s.title;
    if (!s.artist.empty() && !s.loading) line2 += "  \xC2\xB7  " + s.artist;
    if (!s.error.empty() && (s.idle || s.loading)) line2 = s.error;
    std::string times = s.duration > 0 && pos >= 0 ? media_clock_text(pos) + " / " + media_clock_text(s.duration)
                        : pos >= 0 && !s.loading ? media_clock_text(pos) : "";
    char vol[32];
    std::snprintf(vol, sizeof vol, "vol %d", int(state_.volume[i]));
    line3 = times + (times.empty() ? "" : "   ") + vol + (video && !s.loading && !s.idle ? "   on the TV" : "") +
            (s.paused ? "   paused" : "");
  }
  std::string key = std::to_string(on) + "|" + line1 + "|" + line2 + "|" + line3 + "|" + std::to_string(int(hovered_[i])) +
                    "|" + std::to_string(playing);
  if (key == drawn_[i] && face_srv_[i]) return;
  drawn_[i] = key;

  const int W = kRadioW, H = kRadioH;
  BITMAPINFO bi{};
  bi.bmiHeader.biSize = sizeof bi.bmiHeader;
  bi.bmiHeader.biWidth = W;
  bi.bmiHeader.biHeight = -H;
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  void* bits = nullptr;
  HDC dc = CreateCompatibleDC(nullptr);
  HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
  if (!bmp) {
    DeleteDC(dc);
    return;
  }
  HGDIOBJ old = SelectObject(dc, bmp);
  auto fill = [&](int x0, int y0, int x1, int y1, COLORREF c) {
    RECT r{x0, y0, x1, y1};
    HBRUSH b = CreateSolidBrush(c);
    FillRect(dc, &r, b);
    DeleteObject(b);
  };
  auto dot = [&](int cx, int cy, int rad, COLORREF c) {
    HBRUSH b = CreateSolidBrush(c);
    HPEN pen = CreatePen(PS_NULL, 0, 0);
    HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, pen);
    Ellipse(dc, cx - rad, cy - rad, cx + rad + 1, cy + rad + 1);
    SelectObject(dc, ob), SelectObject(dc, op);
    DeleteObject(b), DeleteObject(pen);
  };
  // The body: a dark violet case, its neon edge lit while it plays (music: pink-violet; video: ice blue).
  COLORREF accent = video ? RGB(120, 200, 255) : RGB(200, 140, 255);
  COLORREF dim = video ? RGB(50, 70, 95) : RGB(70, 50, 95);
  fill(0, 0, W, H, RGB(22, 17, 32));
  fill(0, 0, W, 6, on ? accent : dim);
  fill(0, H - 6, W, H, on ? accent : dim);
  SetBkMode(dc, TRANSPARENT);
  HFONT title = CreateFontW(-30, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
  HFONT big = CreateFontW(-40, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
  HFONT subf = CreateFontW(-28, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
  HFONT icons = CreateFontW(-54, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe MDL2 Assets");
  SelectObject(dc, title);
  SetTextColor(dc, on ? accent : RGB(150, 140, 170));
  RECT nr{36, 16, W - 36, 64};
  std::wstring wname = widen(name);
  DrawTextW(dc, wname.c_str(), -1, &nr, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
  // The power light, top right.
  dot(W - 52, 40, 9, playing ? RGB(120, 255, 170) : on ? RGB(255, 200, 90) : RGB(90, 40, 50));
  // The speaker grille: rows of holes, pulsing a little brighter while it plays.
  int gx0, gy0, gx1, gy1;
  radio_grille_rect(gx0, gy0, gx1, gy1);
  fill(gx0, gy0, gx1, gy1, RGB(30, 24, 44));
  for (int y = gy0 + 18; y < gy1 - 8; y += 26)
    for (int x = gx0 + 18 + ((y / 26) % 2) * 13; x < gx1 - 8; x += 26)
      dot(x, y, 6, playing ? RGB(80, 64, 110) : RGB(12, 10, 18));
  // The display: an old LCD, pale on dark.
  int dx0, dy0, dx1, dy1;
  radio_display_rect(dx0, dy0, dx1, dy1);
  fill(dx0, dy0, dx1, dy1, on ? RGB(14, 26, 30) : RGB(14, 14, 20));
  COLORREF lcd = on ? (video ? RGB(170, 225, 255) : RGB(225, 200, 255)) : RGB(120, 115, 135);
  auto line = [&](HFONT f, const std::string& t, int y0, int y1, COLORREF c) {
    SelectObject(dc, f);
    SetTextColor(dc, c);
    RECT r{dx0 + 20, y0, dx1 - 20, y1};
    std::wstring w = widen(t);
    DrawTextW(dc, w.c_str(), -1, &r, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
  };
  line(subf, line1, dy0 + 10, dy0 + 56, on ? accent : lcd);
  line(big, line2, dy0 + 60, dy0 + 128, lcd);
  line(subf, line3, dy0 + 134, dy1 - 10, on ? RGB(150, 170, 180) : RGB(110, 105, 125));
  // The buttons: power, station, previous, play/pause, next.
  const wchar_t* glyphs[5] = {L"\xE7E8", video ? L"\xE714" : L"\xE8D6", L"\xE892", playing ? L"\xE769" : L"\xE768",
                              L"\xE893"};
  SelectObject(dc, icons);
  for (int b = 0; b < 5; ++b) {
    int x0, y0, x1, y1;
    radio_button_rect(b, x0, y0, x1, y1);
    bool lit = int(hovered_[i]) == b + 1 || (!on && hovered_[i] == RadioHit::Part::Power && b == 0);
    bool live = on || b == 0;
    fill(x0, y0, x1, y1, lit ? RGB(70, 52, 104) : RGB(34, 28, 48));
    RECT r{x0, y0, x1, y1};
    SetTextColor(dc, lit ? RGB(255, 255, 255) : !live ? RGB(70, 64, 84) : b == 0 ? (on ? accent : RGB(255, 120, 140))
                                                                                  : RGB(200, 190, 220));
    DrawTextW(dc, glyphs[b], -1, &r, DT_CENTER | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
  }
  GdiFlush();
  std::vector<uint32_t> px(static_cast<uint32_t*>(bits), static_cast<uint32_t*>(bits) + size_t(W) * H);
  for (auto& p : px) p |= 0xff000000u;
  SelectObject(dc, old);
  DeleteObject(bmp);
  for (HFONT f : {title, big, subf, icons}) DeleteObject(f);
  DeleteDC(dc);

  if (!face_tex_[i]) {
    D3D11_TEXTURE2D_DESC td{};
    td.Width = W, td.Height = H, td.MipLevels = 1, td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_TYPELESS;
    td.SampleDesc.Count = 1, td.Usage = D3D11_USAGE_DEFAULT, td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(device_->CreateTexture2D(&td, nullptr, face_tex_[i].put()))) return;
    D3D11_SHADER_RESOURCE_VIEW_DESC vd{};
    vd.Format = DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    vd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    vd.Texture2D.MipLevels = 1;
    if (FAILED(device_->CreateShaderResourceView(face_tex_[i].get(), &vd, face_srv_[i].put()))) {
      face_tex_[i] = nullptr;
      return;
    }
  }
  ctx_->UpdateSubresource(face_tex_[i].get(), 0, nullptr, px.data(), W * 4, 0);
}

void Radios::add_draws(std::vector<PanelDraw>& draws) const {
  for (int i = 0; i < kRadioCount; ++i) {
    if (!face_srv_[i]) continue;
    PanelDraw d;
    d.panel = &face_[i];
    d.bare = true;
    d.picture = face_srv_[i].get();
    draws.push_back(d);
  }
}

}  // namespace fi
