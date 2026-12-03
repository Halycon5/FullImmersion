// FullImmersion M1: the flat room. A 3D room over your monitor with your real windows pinned round you.
//
//   On a panel: your mouse and keyboard work the real window, as if it were flat on the desk.
//   Drag a panel's handle (the bar under it) to move it round you; scroll on the handle to resize it
//   (Shift+scroll: nearer or farther). Right-click the handle for the panel's menu.
//   Drag empty space to look round; scroll on empty space to zoom. Right-click empty space to pin a window.
//   Ctrl+Alt+F hides or shows the room; Ctrl+Alt+Q quits. The layout is kept in %APPDATA%\FullImmersion.
//
// M2, `FullImmersion --vr`: the same room in the headset. Each controller is a pointer.
//   Trigger on a window: the window's left button (the cursor follows that hand). A: its right button.
//   Stick on a window: scroll it. Grip on a panel (or trigger on its handle): grab it and carry it round you;
//   while holding, stick up/down pushes it away or pulls it in, left/right makes it smaller or bigger.
//   A small window on the monitor mirrors the headset; right-click it to pin a window or quit.
//
// M3: agents come in through a door on localhost (src/app/agent_door.h, src/core/agents.h). They can read the
// scene, pin, move and arrange panels, leave notes, say what they're doing and get a picture of the room. They
// show as name cards round you, with a line to what they're looking at. They can't click or type into windows.
//
// M4: surroundings and walking. The room stands in a City 8 apartment (src/core/scene.h; textures from
// assets\city8 next to or above the exe, kept out of git). The panels stay at your desk, the middle of the room.
//   Flat: drag with the middle button to walk (up is ahead); scroll on empty space to step ahead or back
//   (Ctrl+scroll zooms); double-click the floor to walk there. A window's title bar drags its panel, not the
//   window. Right-click empty space: "Back to my desk", and the surroundings.
//   Headset: the left stick walks where you look, the right stick turns you 30 degrees a flick (each only when
//   that hand isn't on a window or carrying a panel). The trigger on a title bar carries the panel.
// Going live (src/core/live.h): while something captures the screen, viewers see the room, and a "LIVE" badge
// that captures leave out shows at the top of the monitor for Milk alone. Ctrl+Alt+L goes round: automatic,
// always on, off. In the headset, the mirror fills the monitor while live, so viewers see what she sees.
// M6: Claude's tasks walk the city as sophonts (src/app/npcs.h): one for each Claude Code session on this PC,
// each agent at the door and each task reported to it, plus Claude itself going round them. Click one for its
// card; click again to open it.
// Windows slid under the pointer go back where they were when it leaves them (src/app/passthrough.h).
//
// Shops: signs round the city, each a board of programs, folders, links and scripts (src/app/shops_app.h; the
// list is %APPDATA%\FullImmersion\shops.json). Click a line (or pull the trigger on it): it opens, and its
// window comes up as a panel in front of you. Right-click empty space, Shops: put one where you stand.
#include "app/agent_door.h"
#include "app/boards_view.h"
#include "app/cards.h"
#include "app/customise.h"
#include "app/gallery.h"
#include "app/live_overlay.h"
#include "app/mind_view.h"
#include "common/capture_watch.h"
#include "core/live.h"
#include "app/npcs.h"
#include "app/passthrough.h"
#include "app/phone_screen.h"
#include "app/renderer.h"
#include "app/shops_app.h"
#include "app/live_edit.h"
#include "app/spawn_view.h"
#include "core/spawn.h"
#include "app/things_app.h"
#include <commdlg.h>
#include "app/radio.h"
#include "app/tv.h"
#include "app/web_views.h"
#include "app/xr.h"
#include "core/artifacts.h"
#include "core/map.h"
#include "core/mover.h"
#include "core/body.h"
#include "core/phone.h"
#include "core/sophont.h"
#include <mmsystem.h>
#include "common/capture.h"
#include "common/input.h"
#include <functional>
#include <set>
#include <array>
#include <cwctype>
#include <optional>
#include <windowsx.h>
#include <shellapi.h>
#include <shlobj.h>
#include <share.h>
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>

using namespace fi;

namespace {

constexpr int kHotkeyToggle = 1, kHotkeyQuit = 2, kHotkeyLook = 3, kHotkeyLive = 4, kHotkeyPhone = 5,
              kHotkeyMind = 6;
constexpr UINT kMenuPinBase = 1000, kMenuQuit = 1, kMenuHide = 2, kMenuDesk = 3, kMenuSceneCity = 4,
               kMenuSceneNone = 5, kMenuSceneFlat = 6, kMenuTv = 7, kMenuTidy = 8,
               kMenuCustomise = 9, kMenuMind = 16,
               kMenuWayBasic = 50, kMenuWaySkate = 51, kMenuWayTriple = 52;
constexpr UINT kMenuCloser = 10, kMenuFarther = 11, kMenuBigger = 12, kMenuSmaller = 13, kMenuUnpin = 14,
               kMenuNative = 15;
constexpr UINT kMenuLiveAuto = 20, kMenuLiveOn = 21, kMenuLiveOff = 22;
constexpr UINT kMenuWebReload = 30, kMenuWebBack = 31, kMenuWebCopy = 32, kMenuWebBrowser = 33, kMenuWebSize = 40;
constexpr UINT kMenuWebRecent = 2900, kMenuWebGallery = 2980, kMenuWebClip = 2981;  // + the recent link
// A web page's window, in physical pixels: wide enough for claude.ai's full layout.
constexpr int kWebW = 1280, kWebH = 860;
struct PageSize {
  int w, h;
  const wchar_t* label;
};
constexpr PageSize kPageSizes[] = {{1024, 768, L"Small page (1024 x 768)"},
                                   {1280, 860, L"Usual page (1280 x 860)"},
                                   {1600, 1000, L"Big page (1600 x 1000)"},
                                   {1920, 1080, L"Full HD page (1920 x 1080)"},
                                   {900, 1400, L"Tall page (900 x 1400)"}};
constexpr UINT kMenuShopEdit = 1990, kMenuShopScripts = 1991, kMenuShopHere = 2000;  // + the shop
constexpr UINT kMenuThingAdd = 2500, kMenuThingEdit = 2501, kMenuThingOpen = 2510, kMenuThingFace = 2511,
               kMenuThingBigger = 2512, kMenuThingSmaller = 2513, kMenuThingRemove = 2514;
constexpr UINT kMenuPicBigger = 2600, kMenuPicSmaller = 2601, kMenuPicSound = 2602, kMenuPicHydrus = 2603,
               kMenuPicRemove = 2605;
constexpr UINT kMenuSpotBase = 3000, kMenuSpotEntrance = 3090, kMenuSpotRemove = 3091, kMenuSpotShow = 3092;

std::wstring data_dir() {
  // FI_DATA_DIR: another folder for the layout, log and door (a test copy beside Milk's own).
  wchar_t own[MAX_PATH];
  DWORD n = GetEnvironmentVariableW(L"FI_DATA_DIR", own, MAX_PATH);
  if (n > 0 && n < MAX_PATH) {
    CreateDirectoryW(own, nullptr);
    return own;
  }
  PWSTR p = nullptr;
  std::wstring dir;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &p))) dir = std::wstring(p) + L"\\FullImmersion";
  CoTaskMemFree(p);
  CreateDirectoryW(dir.c_str(), nullptr);
  return dir;
}

FILE* g_log = nullptr;
void logf(const char* fmt, ...) {
  if (!g_log) return;
  SYSTEMTIME t;
  GetLocalTime(&t);
  fprintf(g_log, "%02d:%02d:%02d.%03d  ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
  va_list a;
  va_start(a, fmt);
  vfprintf(g_log, fmt, a);
  va_end(a);
  fputc('\n', g_log);
  fflush(g_log);
}

enum class Drag { None, Look, Move, Walk, Press };  // Press: on a thing, a click (open) or a drag (carry)

// Where (u, v) of a window is its title bar: the window says, as it would to the mouse. Asked with a short
// timeout, so a hung window only ever answers "no".
bool on_title_bar(HWND w, float u, float v) {
  POINT pt = uv_to_screen(w, u, v);
  DWORD_PTR r = 0;
  if (!SendMessageTimeoutW(w, WM_NCHITTEST, 0, MAKELPARAM(short(pt.x), short(pt.y)), SMTO_ABORTIFHUNG | SMTO_BLOCK,
                           30, &r))
    return false;
  return r == HTCAPTION;
}

// The boards' folders a scheduled job may write into: every local\boards beside the exe or in a folder above it,
// nearest first (a worktree inside the repo finds its own and the repo's). Only those that exist.
std::vector<std::wstring> find_local_boards() {
  std::vector<std::wstring> out;
  std::wstring d = swap::home_exe();  // the build's exe, not the copy that runs
  for (int up = 0; up < 6; ++up) {
    auto cut = d.find_last_of(L"\\/");
    if (cut == std::wstring::npos) break;
    d = d.substr(0, cut);
    DWORD at = GetFileAttributesW((d + L"\\local\\boards").c_str());
    if (at != INVALID_FILE_ATTRIBUTES && (at & FILE_ATTRIBUTE_DIRECTORY)) out.push_back(d + L"\\local\\boards");
  }
  return out;
}

// The scene's textures: assets\city8 beside the exe or in a folder above it (the repo, when built in it).
std::wstring find_assets() {
  std::wstring d = swap::home_exe();
  for (int up = 0; up < 6; ++up) {
    auto cut = d.find_last_of(L"\\/");
    if (cut == std::wstring::npos) break;
    d = d.substr(0, cut);
    std::wstring a = d + L"\\assets\\city8";
    if (GetFileAttributesW((a + L"\\labfloor02.png").c_str()) != INVALID_FILE_ATTRIBUTES) return a;
  }
  return L"";
}

struct App {
  HWND hwnd = nullptr;
  winrt::com_ptr<ID3D11Device> device;
  Renderer renderer;
  std::unique_ptr<Passthrough> pass;
  Room room;
  std::map<uint64_t, std::unique_ptr<WindowCapture>> captures;
  std::wstring layout_path;
  std::string layout_written;   // layout.json as last read or written by us: a change to it is someone else's
  bool layout_waiting = false;  // changed while a screen was held
  FileWatch watched;            // the room's files, read again when they change (live editing)
  bool dirty = false;
  double dirty_at = 0, last_reattach = 0;
  bool visible = true, running = true;

  Drag drag = Drag::None;
  int drag_panel = -1;
  // The things standing in the city that you can carry too (the TV, the boards, the shops' boards): each by a
  // handle under it, as a panel is. Gathered each frame from their owners, who move them and keep where.
  struct Movable {
    enum class Kind { Tv, Board, Shop, Thing, Picture, Radio } kind = Kind::Tv;
    std::string id;  // a board's
    int index = -1;  // a shop's (a thing's, a picture's, a radio's: 0 music, 1 video)
    Panel panel;
  };
  std::vector<Movable> movables;
  int drag_movable = -1, hover_movable = -1;
  Movable carried;  // the one being carried (a copy: movables is gathered again each frame)
  // The spawn menu (Tab, or right-click empty space): tiles of everything you can bring, each with what it does.
  bool spawn_open = false;
  SpawnMenu spawn;
  std::vector<SpawnTile> spawn_tiles;
  std::vector<std::function<void()>> spawn_acts;
  std::unique_ptr<SpawnView> spawn_view;
  Panel spawn_board;  // where it hangs, in front of your eyes (again each frame)
  SpawnMenu::Hit spawn_hover;
  POINT drag_from{};
  float drag_yaw = 0, drag_pitch = 0;
  float drag_dyaw = 0, drag_dh = 0;  // a carried panel: where it sits from the pointer
  Vec3 carry_anchor;                  // ... and round where, how far: as carried, before it's laid on anything
  float carry_dist = 1;

  // --- the surroundings and walking (M4) ---
  Scene scene;
  std::wstring asset_dir;
  float scene_floor = 1e9f;     // the floor the scene was made for
  std::optional<Vec3> walk_to;  // a spot double-clicked on the floor: on the way there
  Collider::Fall falling;       // you, off the floor (a jump, a drop): the apartment's
  Mover mover;                  // you on a map, moving as RZ Engine's player moves
  Vec3 mover_cam;               // where it last put the camera (moved since by anything else: it's put there)
  bool hand_down[2] = {false, false};  // mouselook: a mouse button holding on to a ledge (left hand, right)
  float drag_fwd = 0, drag_side = 0;   // a middle-button drag, as a stick
  double walk_to_since = 0;
  bool space_was_down = false;
  DWORD last_down_ms = 0;
  POINT last_down{-100, -100};
  double last_frame_ms = 0;
  HWND title_win = nullptr;  // the last title-bar question and its answer, so a still pointer asks once
  POINT title_at{};
  bool title_ans = false;
  Collider collider;          // the map's floors and walls (empty in the apartment: it has walk bounds)
  bool headless = false;      // --headless: no window shown, nothing saved; for agents' pictures (/look)
  double quit_at = 0;
  // Your body, and how you see it: from its eyes, or (V, or the wheel) from behind. A sophont of RZ Engine's,
  // wearing your look from RZ's settings (read again when you change it there).
  Sophont body;
  SophontLook my_look;
  Customise customise;            // the Customise window (the menu's "Customise my look"), when open
  std::wstring look_file;         // RZ's rz-settings.txt it came from, or FullImmersion's own look.txt
  FILETIME look_written{};
  double look_checked = 0;
  Vec3 body_vel;
  bool third_person = false, v_was_down = false;
  std::string spawn_pictures;  // --spawn-pictures <prefix>: the menu's pages written as PNGs at start (headless)
  // --gallery-pictures <prefix> (headless): the gallery's browser as <prefix>browser.png once Hydrus has answered,
  // then its first few files hung in front of you and the room as <prefix>room.png (for checking it unseen).
  std::string gallery_pictures;
  int gallery_step = 0;
  double gallery_step_at = 0;
  bool mouselook = false;
  float follow = 2.4f;  // how far behind you the camera is, in third person (the wheel, on nothing)  // Num-: the cursor is locked away and the mouse turns your head
  Vec3 last_feet;
  bool have_feet = false;
  float body_speed = 0;
  std::vector<std::string> steps_of[7];  // footstep sounds (WAV files' bytes), by StepKind
  int step_turn = 0;
  std::optional<std::array<float, 4>> spawn_at;  // --spawn x y z yaw: overrides map\\spawn.txt (for trying places)
  Rig rig;                    // the headset's play space in the room
  std::unique_ptr<Tv> tv;     // whatever video plays on the PC, on a wall (src/app/tv.h)
  std::unique_ptr<Radios> radios;  // the music radio and the video radio (src/app/radio.h)
  float desk_spot[4] = {};    // where the desk stands in the map: x y z yaw (degrees)
  bool snap_ready = true;     // the right stick has come back to the middle since the last turn

  std::optional<Hit> hover;  // what the cursor is on now
  std::set<uint64_t> fresh;  // windows with a new picture this frame

  // --- your phone: Discord in your hand (src/core/phone.h, src/app/phone_screen.h) ---
  Phone phone;
  std::unique_ptr<PhoneScreen> phone_screen;
  bool p_was_down = false;

  // --- agents (M3) ---
  AgentDesk desk{room};
  AgentDoor door;
  std::unique_ptr<Cards> cards;
  BoardsView boards;  // the bank and the task board, standing in the city
  std::vector<Panel> extras;  // this frame's agent cards and notes, drawn like panels
  std::vector<ID3D11ShaderResourceView*> extra_pictures;
  std::vector<Beam> agent_beams;
  Npcs npcs;  // Claude's tasks as people in the city (src/app/npcs.h)

  // --- web pages: Claude's artifacts on panels (src/app/web_views.h, src/core/artifacts.h) ---
  WebViews web;
  bool web_tried = false;  // Edge is started the first time a page is wanted, once
  double web_retry_at = 0;
  RecentLinks recent;      // artifacts.json beside the layout

  // --- the mind space: Home swaps the city for a board of stars (src/app/mind_view.h) ---
  MindView mind;
  bool home_was_down = false;

  // --- shops ---
  std::unique_ptr<ShopFront> shops;
  std::unique_ptr<ThingFront> things;  // programs and scripts as cases in the world
  // The gallery: Hydrus's feeds on a board in front of you, and what you hung from them (src/app/gallery.h).
  std::unique_ptr<Gallery> gallery;
  Panel gallery_board;
  GalleryBrowser::Hit gallery_hover;
  int press_thing = -1;                // Drag::Press: the thing pressed on
  bool map_on = false;  // RP_City8 is loaded, placed round the desk like this
  Vec3 map_spawn;
  float map_spawn_yaw = 0;

  // --- the headset (M2) ---
  bool vr = false;
  std::unique_ptr<Xr> xr;
  struct HandState {
    bool select = false, squeeze = false, alt = false;  // last frame's buttons, to see presses
    int grabbed = -1;                                   // the panel this hand carries
    int grab_movable = -1;                              // ... or a thing in the city (see Movable)
    Movable carried;
    float grab_dyaw = 0, grab_dh = 0;
    Vec3 grab_anchor;
    float grab_dist = 1;
    HWND button_down = nullptr, right_down = nullptr;  // a real window holding this hand's button
    float scroll = 0;                                   // stick scroll not sent yet, in wheel units
    std::optional<Hit> hit;
    std::optional<Hit> phone_hit;  // on the phone's screen instead
    std::optional<ShopHit> shop;  // a shop's board this hand points at, nearer than any panel
    std::optional<ThingHit> thing;  // ... or a thing (a program's case)
  } hands[2];
  int mouse_hand = 1;  // the hand the cursor follows: the last one to click (the right to begin with)
  Pose head;
  double vr_stat_at = 0, vr_cpu_ms = 0;
  int vr_frames = 0, vr_dropped = 0;

  // --- going live ---
  CaptureWatch watch;
  LiveOverlay badge;
  LiveMode live_mode = LiveMode::Auto;
  bool was_live = false;
  double live_since = 0;
  std::string toast;        // "Live badge: always on", for a moment after Ctrl+Alt+L
  double toast_until = 0;
  RECT monitor{};           // the monitor the room is on
  bool filled = false;      // headset: the mirror is filling the monitor
  RECT mirror_was{};        // ... and where it was before

  void set_live_mode(LiveMode m) {
    live_mode = m;
    toast = describe(m);
    toast_until = now_ms() + 2500;
    logf("%s", toast.c_str());
    for (const CaptureUse& u : watch.read_all())  // what Windows says, so detection can be checked from the log
      logf("  capture record: %s started %llu stopped %llu%s", u.key.c_str(), (unsigned long long)u.started,
           (unsigned long long)u.stopped, u.capturing() ? " (capturing)" : u.stopped < u.started && !u.running ? " (never stopped, not running)" : "");
  }

  // Each frame: who's capturing, the badge, and (headset) the mirror filling the monitor.
  void live_frame() {
    double now = now_ms();
    LiveInputs in;
    in.mode = live_mode;
    in.capturing = watch.poll(now);
    in.room_shown = visible;
    in.headset = vr;
    in.badge_possible = badge.possible();
    in.live_since_ms = was_live ? live_since : now;
    in.now_ms = now;
    LiveView v = decide(in);
    if (v.live != was_live) {
      if (v.live) {
        live_since = now;
        logf("live: %s", v.detail.c_str());
      } else {
        logf("live: ended after %s", clock_text(now - live_since).c_str());
      }
      was_live = v.live;
    }
    if (vr) fill_monitor(v.fill_monitor);
    RECT on = monitor;
    if (vr) {
      MONITORINFO mi{sizeof mi};
      if (GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY), &mi)) on = mi.rcMonitor;
    }
    if (now < toast_until)
      badge.set(toast, v.live ? v.detail : "Not live now", v.live ? v.warning : "", on, now);
    else
      badge.set(v.show_badge ? v.title : "", v.detail, v.warning, on, now);
  }

  // Headset: while live, the mirror covers its monitor, above everything, so a whole-screen share shows the
  // room. The cursor's hole (src/app/passthrough.h) works through it as it does through the flat room.
  void fill_monitor(bool fill) {
    if (fill == filled) return;
    filled = fill;
    UINT flags = SWP_NOACTIVATE | SWP_FRAMECHANGED | SWP_SHOWWINDOW;
    if (fill) {
      GetWindowRect(hwnd, &mirror_was);
      MONITORINFO mi{sizeof mi};
      GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY), &mi);
      RECT m = mi.rcMonitor;
      SetWindowLongW(hwnd, GWL_STYLE, WS_POPUP | WS_VISIBLE);
      SetWindowPos(hwnd, HWND_TOPMOST, m.left, m.top, m.right - m.left, m.bottom - m.top, flags);
      logf("live: the mirror fills the monitor");
    } else {
      SetWindowLongW(hwnd, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE);
      SetWindowPos(hwnd, HWND_NOTOPMOST, mirror_was.left, mirror_was.top, mirror_was.right - mirror_was.left,
                   mirror_was.bottom - mirror_was.top, flags);
      logf("live: the mirror is a window again");
    }
  }

  void touch() {
    dirty = true;
    dirty_at = now_ms();
  }

  // --- the layout ---
  void load() {
    std::ifstream f(layout_path, std::ios::binary);
    if (!f) return;
    std::stringstream ss;
    ss << f.rdbuf();
    layout_written = ss.str();
    if (room.from_json(layout_written)) logf("layout loaded: %zu panels", room.panels.size());
    else logf("layout unreadable: starting empty");
  }
  // layout.json changed by someone else (you, in an editor; an agent): its screens and scene taken, where you
  // stand kept. Not while a screen is in a hand: that waits for the next look.
  void layout_changed() {
    std::ifstream f(layout_path, std::ios::binary);
    if (!f) return;
    std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (text == layout_written) return;  // our own save
    bool held = drag_panel >= 0 || drag_movable >= 0 ||
                std::any_of(std::begin(hands), std::end(hands), [](auto& h) { return h.grabbed >= 0; });
    if (held) {
      layout_waiting = true;
      return;
    }
    layout_waiting = false;
    Room r;
    if (!r.from_json(text)) {
      logf("layout.json changed but can't be read: kept what's up");
      layout_written = text;
      return;
    }
    layout_written = text;
    room.panels = std::move(r.panels);
    std::string scene_was = room.scene;
    room.scene = r.scene;
    std::set<uint64_t> keep;
    for (auto& p : room.panels) keep.insert(p.window);
    for (auto it = captures.begin(); it != captures.end();)
      it = keep.count(it->first) ? std::next(it) : captures.erase(it);
    for (auto& a : desk.agents) a.looking_at = -1;
    for (auto& h : hands) h.grabbed = -1, h.hit.reset();
    pass->close();
    reattach(room.panels, open_windows());
    if (room.scene != scene_was) scene_floor = 1e9f, apply_scene(floor_here());
    logf("live: layout.json changed; %zu screens", room.panels.size());
  }
  void save() {
    if (headless) return;  // a look round for an agent changes nothing of yours
    std::wstring tmp = layout_path + L".tmp";
    layout_written = room.to_json();
    {
      std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
      f << layout_written;
    }
    MoveFileExW(tmp.c_str(), layout_path.c_str(), MOVEFILE_REPLACE_EXISTING);
    dirty = false;
  }

  std::vector<OpenWindow> open_windows() {
    std::vector<OpenWindow> out;
    for (auto& w : list_windows())
      if (w.hwnd != hwnd && !web.owns(w.hwnd)) out.push_back({(uint64_t)(uintptr_t)w.hwnd, narrow(w.exe), narrow(w.title)});
    return out;
  }

  // --- panels and their windows ---
  static HWND win_of(const Panel& p) { return (HWND)(uintptr_t)p.window; }

  void ready_window(HWND w) {
    if (IsIconic(w) || IsZoomed(w)) ShowWindow(w, SW_RESTORE);  // a minimised window sends no pictures
  }

  int pin(const OpenWindow& w) {
    HWND h = (HWND)(uintptr_t)w.window;
    ready_window(h);
    RECT fr = frame_bounds(h);
    float px_w = float(std::max<LONG>(1, fr.right - fr.left)), px_h = float(std::max<LONG>(1, fr.bottom - fr.top));
    Panel p;
    p.window = w.window;
    p.exe = w.exe;
    p.title = w.title;
    p.aspect = px_h / px_w;
    p.width = std::clamp(px_w / 1400.0f, 0.4f, 2.5f);
    room.place_new(p);
    room.panels.push_back(p);
    logf("pinned %s \"%s\"", p.exe.c_str(), p.title.c_str());
    touch();
    return int(room.panels.size()) - 1;
  }

  void unpin(int i) {
    if (i < 0 || i >= (int)room.panels.size()) return;
    captures.erase(room.panels[i].window);
    if (!room.panels[i].url.empty()) web.close(win_of(room.panels[i]));  // our own page: closed with its panel
    logf("unpinned %s", room.panels[i].exe.c_str());
    room.panels.erase(room.panels.begin() + i);
    for (auto& a : desk.agents) {
      if (a.looking_at == i) a.looking_at = -1;
      else if (a.looking_at > i) --a.looking_at;
    }
    for (auto& h : hands) {
      if (h.grabbed == i) h.grabbed = -1;
      else if (h.grabbed > i) --h.grabbed;
      h.hit.reset();
    }
    pass->close();
    touch();
  }

  void update_windows() {
    fresh.clear();
    for (auto& p : room.panels) {
      if (!p.window || (headless && p.url.empty())) continue;  // headless: our own web pages only, none of yours
      HWND w = win_of(p);
      if (!IsWindow(w)) {
        logf("window gone: %s", p.exe.c_str());
        captures.erase(p.window);
        p.window = 0;
        continue;
      }
      auto it = captures.find(p.window);
      if (it == captures.end()) {
        try {
          ready_window(w);
          it = captures.emplace(p.window, std::make_unique<WindowCapture>(device.get(), w, true)).first;
        } catch (winrt::hresult_error const& e) {
          logf("can't capture %s: 0x%08X", p.exe.c_str(), (unsigned)e.code().value);
          p.window = 0;
          continue;
        }
      }
      auto& cap = *it->second;
      if (cap.poll() && cap.width() && cap.height()) {
        fresh.insert(p.window);
        float a = float(cap.height()) / float(cap.width());
        if (std::fabs(a - p.aspect) > 0.002f) {
          p.aspect = a;
          touch();
        }
      }
    }
    if (!headless && now_ms() - last_reattach > 2000) {
      last_reattach = now_ms();
      bool missing = std::any_of(room.panels.begin(), room.panels.end(), [](auto& p) { return p.window == 0; });
      if (missing && reattach(room.panels, open_windows()) > 0) logf("found windows again");
    }
  }

  ID3D11ShaderResourceView* picture_of(const Panel& p) {
    auto it = captures.find(p.window);
    if (!p.window || it == captures.end() || !it->second->texture()) return nullptr;
    return it->second->srv(true);
  }

  // --- web pages ---
  bool web_ready() {
    if (!web_tried) {
      web_tried = true;
      web.start(data_dir() + L"\\web", [](const std::string& line) { logf("%s", line.c_str()); });
    }
    return web.started();
  }
  void load_recent() {
    std::ifstream f(data_dir() + L"\\artifacts.json", std::ios::binary);
    if (!f) return;
    std::stringstream ss;
    ss << f.rdbuf();
    recent.from_json(ss.str());
  }
  void save_recent() {
    if (headless) return;
    std::wstring path = data_dir() + L"\\artifacts.json", tmp = path + L".tmp";
    {
      std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
      f << recent.to_json();
    }
    MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
  }
  static int page_height(const Panel& p) { return std::clamp(int(kWebW * p.aspect + 0.5f), 400, 2400); }

  // A page on a new panel: in front of you, or (opened from another page) just to the right of that one.
  int open_web(const std::string& url, const std::string& title, int beside = -1) {
    if (!is_web_url(url) || !web_ready()) return -1;
    HWND w = web.open(url, kWebW, kWebH);
    if (!w) {
      logf("web: couldn't open a window for %s", url.c_str());
      return -1;
    }
    Panel p;
    p.window = (uint64_t)(uintptr_t)w;
    p.exe = kWebExe;
    p.url = url;
    p.title = title.empty() ? label_of({url, ""}) : title;
    p.aspect = float(kWebH) / float(kWebW);
    p.width = 1.15f;
    if (beside >= 0 && beside < (int)room.panels.size()) {
      const Panel& q = room.panels[beside];
      p.anchor = q.anchor, p.distance = q.distance, p.height = q.height, p.pitch = q.pitch;
      p.yaw = q.yaw + (q.width / 2 + p.width / 2 + 0.03f) / std::max(0.4f, q.distance);
    } else {
      room.place_new(p);
    }
    room.panels.push_back(p);
    recent.add(url, title);
    save_recent();
    logf("web: opened %s", url.c_str());
    touch();
    return int(room.panels.size()) - 1;
  }

  // What the pages did (titles, links followed, new windows asked for), and pages whose window isn't there yet
  // (a layout just loaded, or Edge closed one) opened again.
  void web_frame() {
    for (auto& e : web.take_events()) {
      uint64_t id = (uint64_t)(uintptr_t)e.window;
      int i = -1;
      for (int k = 0; k < (int)room.panels.size(); ++k)
        if (id && room.panels[k].window == id) i = k;
      switch (e.kind) {
        case WebViews::Event::Kind::Title:
          if (i >= 0 && !e.text.empty() && room.panels[i].title != e.text) {
            room.panels[i].title = e.text;
            recent.retitle(room.panels[i].url, e.text);
            save_recent();
            touch();
          }
          if (i >= 0 && radios && is_youtube_host(room.panels[i].url)) web.cookies(e.window);  // loaded: its cookies too
          break;
        case WebViews::Event::Kind::Url:
          if (i >= 0 && is_web_url(e.text) && room.panels[i].url != e.text) {
            room.panels[i].url = e.text;
            touch();
          }
          if (radios && is_youtube_host(e.text)) web.cookies(e.window);  // signed in there? the radios' sign-in
          break;
        case WebViews::Event::Kind::Cookies:
          if (radios && radios->take_cookies(e.cookies)) logf("radio: YouTube sign-in taken from the page");
          break;
        case WebViews::Event::Kind::NewWindow:
          if (i >= 0) open_web(e.text, "", i);
          break;
        case WebViews::Event::Kind::Closed:
          if (i >= 0) {
            captures.erase(id);
            room.panels[i].window = 0;
            web_retry_at = now_ms() + 3000;
          }
          break;
        case WebViews::Event::Kind::Failed: logf("web: %s", e.text.c_str()); break;
      }
    }
    if (now_ms() < web_retry_at) return;
    for (auto& p : room.panels) {
      if (p.url.empty() || (p.window && web.owns(win_of(p)))) continue;
      if (web_tried && !web.started()) return;  // Edge isn't there: the panels stay closed
      if (!web_ready()) return;
      captures.erase(p.window);
      HWND w = web.open(p.url, kWebW, page_height(p));
      if (!w) {
        web_retry_at = now_ms() + 10000;
        return;
      }
      p.window = (uint64_t)(uintptr_t)w;
      logf("web: opened %s again", p.url.c_str());
    }
  }

  std::string clipboard_text() {
    std::string out;
    if (!OpenClipboard(hwnd)) return out;
    if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
      if (auto* t = static_cast<const wchar_t*>(GlobalLock(h))) {
        out = narrow(std::wstring_view(t, wcsnlen(t, 8192)));
        GlobalUnlock(h);
      }
    }
    CloseClipboard();
    return out;
  }
  void copy_text(const std::string& text) {
    std::wstring w = widen(text);
    if (!OpenClipboard(hwnd)) return;
    EmptyClipboard();
    if (HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, (w.size() + 1) * sizeof(wchar_t))) {
      memcpy(GlobalLock(g), w.c_str(), (w.size() + 1) * sizeof(wchar_t));
      GlobalUnlock(g);
      if (!SetClipboardData(CF_UNICODETEXT, g)) GlobalFree(g);
    }
    CloseClipboard();
  }

  // --- pointing ---
  bool cursor_in_room(POINT& local) {
    GetCursorPos(&local);
    ScreenToClient(hwnd, &local);
    return local.x >= 0 && local.y >= 0 && local.x < (LONG)renderer.width() && local.y < (LONG)renderer.height();
  }
  std::optional<Hit> pick_at(POINT local) {
    return room.pick(renderer.ray_through(view_cam(), float(local.x), float(local.y)));
  }
  bool on_live_picture(const std::optional<Hit>& h) {
    return h && !h->handle && room.panels[h->panel].window && picture_of(room.panels[h->panel]);
  }

  // The mouse, as it reached the room.
  void on_mouse(UINT msg, WPARAM wp, LPARAM lp) {
    POINT local{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
    if (msg == WM_MOUSEWHEEL || msg == WM_MOUSEHWHEEL) {  // wheel positions come in screen coordinates
      ScreenToClient(hwnd, &local);
    }
    if (mind.on()) {  // the mind space has the mouse
      if (mouselook) {
        if (msg == WM_RBUTTONDOWN || msg == WM_RBUTTONUP) {  // a menu wants the cursor
          if (msg == WM_RBUTTONUP) set_mouselook(false);
          return;
        }
        local = middle();
      }
      mind.on_mouse(hwnd, msg, wp, local, renderer, [this] { take_keys(); });
      return;
    }
    if (mouselook && mover_on() && !spawn_open) {  // the mouse buttons are your hands: a ledge in reach, held, is held on to
      bool down = msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN, up = msg == WM_LBUTTONUP || msg == WM_RBUTTONUP;
      int h = msg == WM_RBUTTONDOWN || msg == WM_RBUTTONUP;
      if (up && hand_down[h]) {
        hand_down[h] = false;
        return;
      }
      if (down && !on_live_picture(pick_at(middle())) && mover.hold_in_reach(h, mover_keys())) {
        hand_down[h] = true;
        walk_to.reset();
        return;
      }
    }
    if (mouselook) {
      local = middle();  // you aim with your head; the dot is the pointer
      if (msg == WM_RBUTTONUP) set_mouselook(false);  // a menu wants the cursor
      else if (drag == Drag::None) {
        auto aimed = pick_at(local);
        if (on_live_picture(aimed) && !title_bar(win_of(room.panels[aimed->panel]), *aimed)) {
          // A window you're looking at: a click gives the cursor back, there, and goes into the window.
          if (msg != WM_LBUTTONDOWN && msg != WM_RBUTTONDOWN && msg != WM_MBUTTONDOWN) return;
          set_mouselook(false);
        }
      }
    }

    if (spawn_open && drag == Drag::None) {
      spawn_mouse(msg, wp, local);
      return;
    }
    if (gallery_open() && drag == Drag::None) {
      gallery_mouse(msg, wp, local);
      return;
    }
    if (drag == Drag::Press) {  // on a thing: a click opens it, a drag carries it
      if (msg == WM_MOUSEMOVE && (std::abs(local.x - drag_from.x) > 5 || std::abs(local.y - drag_from.y) > 5)) {
        int mi = movable_of_thing(press_thing);
        if (mi >= 0) start_carry_movable(mi, renderer.ray_through(view_cam(), float(local.x), float(local.y)));
        else drag = Drag::None, ReleaseCapture();
      } else if (msg == WM_LBUTTONUP) {
        drag = Drag::None;
        ReleaseCapture();
        if (things) things->open(press_thing);
        return;
      }
      if (drag == Drag::Press) return;
    }
    if (drag != Drag::None) {
      if (msg == WM_MOUSEMOVE) {
        if (drag == Drag::Look) {
          room.camera.yaw = drag_yaw + float(local.x - drag_from.x) * 0.0035f;
          room.camera.pitch = std::clamp(drag_pitch - float(local.y - drag_from.y) * 0.0035f, -1.45f, 1.45f);
        } else if (drag == Drag::Move && drag_panel >= 0 && drag_panel < (int)room.panels.size()) {
          carry(drag_panel, renderer.ray_through(view_cam(), float(local.x), float(local.y)));
        } else if (drag == Drag::Move && drag_movable >= 0) {
          carry_pose(carried.panel, renderer.ray_through(view_cam(), float(local.x), float(local.y)));
          move_movable(carried);
        } else if (drag == Drag::Walk) {  // like a stick: up walks ahead
          if (mover_on()) {  // (held off the middle, as far as you like: how hard you push)
            drag_fwd = std::clamp(float(drag_from.y - local.y) / 60.0f, -1.0f, 1.0f);
            drag_side = std::clamp(float(local.x - drag_from.x) / 60.0f, -1.0f, 1.0f);
          } else {
            walk_by(float(drag_from.y - local.y) * 0.006f, float(local.x - drag_from.x) * 0.006f);
            drag_from = local;
          }
        }
        touch();
      } else if (msg == WM_MOUSEWHEEL && drag == Drag::Move &&
                 ((drag_panel >= 0 && drag_panel < (int)room.panels.size()) || drag_movable >= 0)) {
        // carrying: the wheel pushes it away or brings it near
        carry_dist = std::clamp(carry_dist * std::pow(1.12f, float(GET_WHEEL_DELTA_WPARAM(wp)) / WHEEL_DELTA), 0.4f, 20.0f);
        Ray r = renderer.ray_through(view_cam(), float(local.x), float(local.y));
        if (drag_movable >= 0) {
          carry_pose(carried.panel, r);
          move_movable(carried);
        } else {
          carry(drag_panel, r);
        }
        touch();
      } else if ((msg == WM_LBUTTONUP && drag != Drag::Walk) || (msg == WM_MBUTTONUP && drag == Drag::Walk)) {
        drag = Drag::None;
        drag_fwd = drag_side = 0;
        drag_panel = -1;
        if (drag_movable >= 0) let_go_movable(carried);
        drag_movable = -1;
        ReleaseCapture();
      }
      return;
    }

    // A thing's handle (the TV, a board, a shop): press to carry it, as a panel by its handle.
    if (msg == WM_LBUTTONDOWN) {
      Ray r = renderer.ray_through(view_cam(), float(local.x), float(local.y));
      if (auto m = movable_handle(r)) {
        auto panel_hit = pick_at(local);
        if (!panel_hit || m->second < panel_hit->t) {
          pass->close();
          SetCapture(hwnd);
          drag_from = local;
          start_carry_movable(m->first, r);
          return;
        }
      }
    }

    if (auto ph = phone_pick(renderer.ray_through(view_cam(), float(local.x), float(local.y)))) {
      // On the phone: Discord's mouse. (Aiming with your head, a click gives the cursor back first.)
      bool press = msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN || msg == WM_MBUTTONDOWN;
      if (mouselook) {
        if (!press) return;
        set_mouselook(false);
      }
      if (pass->line_up(phone_window(), ph->u, ph->v)) {
        switch (msg) {
          case WM_MOUSEMOVE: pass->send_move(); break;
          case WM_MOUSEWHEEL: pass->send_wheel(GET_WHEEL_DELTA_WPARAM(wp), false); break;
          case WM_MOUSEHWHEEL: pass->send_wheel(GET_WHEEL_DELTA_WPARAM(wp), true); break;
          default: pass->send_button(msg); break;
        }
      }
      return;
    }
    auto hit = pick_at(local);
    if (auto th = thing_at(local); th && (!hit || th->t < hit->t)) {  // a thing: press to open or carry it
      auto s = shop_at(local);
      if (!s || th->t < s->t) {
        if (msg == WM_MOUSEMOVE && pass->target() && GetCapture() == nullptr) pass->close();
        if (msg == WM_LBUTTONDOWN) {
          pass->close();
          take_keys();
          SetCapture(hwnd);
          drag_from = local;
          drag = Drag::Press;
          press_thing = th->thing;
          return;
        }
        if (msg == WM_RBUTTONUP) {
          thing_menu(th->thing);
          return;
        }
        if (msg != WM_MOUSEWHEEL) return;
        hit.reset();
      }
    }
    if (auto pic = picture_at(local); pic && (!hit || pic->second < hit->t)) {  // a picture you hung
      auto s = shop_at(local);
      if (!s || pic->second < s->t) {
        if (msg == WM_MOUSEMOVE && pass->target() && GetCapture() == nullptr) pass->close();
        if (msg == WM_LBUTTONDOWN) {  // taken hold of anywhere on it, to carry
          gather_movables();
          if (int k = movable_of_picture(pic->first); k >= 0) {
            pass->close();
            SetCapture(hwnd);
            drag_from = local;
            start_carry_movable(k, renderer.ray_through(view_cam(), float(local.x), float(local.y)));
          }
          return;
        }
        if (msg == WM_RBUTTONUP) {
          picture_menu(pic->first);
          return;
        }
        if (msg == WM_MOUSEWHEEL) {
          gallery->resize(pic->first, std::pow(1.08f, float(GET_WHEEL_DELTA_WPARAM(wp)) / WHEEL_DELTA));
          return;
        }
        return;
      }
    }
    if (auto s = shop_at(local); s && (!hit || s->t < hit->t)) {  // a shop's board, in front of any panel
      if (s->row >= 0 && msg == WM_LBUTTONDOWN) {
        pass->close();
        shops->open(s->shop, s->row);
        return;
      }
      if (msg == WM_MOUSEMOVE && pass->target() && GetCapture() == nullptr) pass->close();
      hit.reset();  // the rest of it is like empty space: drag to look, right-click for the menu
    }
    bool title = false;  // on a window's title bar: the room's, to carry the panel by
    if (on_live_picture(hit)) {
      // On a window's picture: it's the window's mouse.
      HWND target = win_of(room.panels[hit->panel]);
      title = title_bar(target, *hit);
      if (!title) {
        if (pass->line_up(target, hit->u, hit->v)) {
          switch (msg) {
            case WM_MOUSEMOVE: pass->send_move(); break;
            case WM_MOUSEWHEEL: pass->send_wheel(GET_WHEEL_DELTA_WPARAM(wp), false); break;
            case WM_MOUSEHWHEEL: pass->send_wheel(GET_WHEEL_DELTA_WPARAM(wp), true); break;
            default: pass->send_button(msg); break;
          }
        }
        return;
      }
    }
    pass->close();

    switch (msg) {
      case WM_LBUTTONDOWN: {
        DWORD t = GetTickCount();
        bool twice = t - last_down_ms <= GetDoubleClickTime() && std::abs(local.x - last_down.x) <= 4 &&
                     std::abs(local.y - last_down.y) <= 4;
        last_down_ms = t, last_down = local;
        if (hit && (hit->handle || title)) {
          SetCapture(hwnd);
          drag_from = local;
          start_carry(hit->panel, renderer.ray_through(view_cam(), float(local.x), float(local.y)));
          break;
        }
        if (!hit && npcs.click(renderer.ray_through(view_cam(), float(local.x), float(local.y)))) break;
        if (!hit && tv && tv->click(renderer.ray_through(view_cam(), float(local.x), float(local.y)))) break;  // its remote
        if (!hit && radios && radios->click(renderer.ray_through(view_cam(), float(local.x), float(local.y)))) break;
        if (!hit) take_keys();
        if (twice && !hit) {  // a double-click on the floor: walk there
          if (auto p = floor_at(local)) {
            walk_to = *p;
            walk_to_since = now_ms();
            last_down_ms = 0;
            break;
          }
        }
        if (mouselook) break;  // the mouse already looks
        SetCapture(hwnd);
        drag_from = local;
        drag = Drag::Look;
        drag_yaw = room.camera.yaw;
        drag_pitch = room.camera.pitch;
        break;
      }
      case WM_MBUTTONDOWN:
        if (hit) break;
        take_keys();
        SetCapture(hwnd);
        drag_from = local;
        drag = Drag::Walk;
        break;
      case WM_MOUSEWHEEL: {
        float steps = float(GET_WHEEL_DELTA_WPARAM(wp)) / WHEEL_DELTA;
        if (hit && hit->handle) {
          Panel& p = room.panels[hit->panel];
          if (GET_KEYSTATE_WPARAM(wp) & MK_SHIFT) p.distance = std::clamp(p.distance * std::pow(0.92f, steps), 0.4f, 8.0f);
          else p.width = std::clamp(p.width * std::pow(1.08f, steps), 0.15f, 8.0f);
        } else if (GET_KEYSTATE_WPARAM(wp) & MK_CONTROL) {
          room.camera.fov_y = std::clamp(room.camera.fov_y * std::pow(0.93f, steps), 0.35f, 1.9f);
        } else if (!hit && radios && radios->wheel(renderer.ray_through(view_cam(), float(local.x), float(local.y)),
                                                   int(std::lround(steps)))) {
          // on a radio: its volume
        } else if (!hit) {  // on nothing: back out of your eyes to behind you, and further, or in again
          zoom(steps);
        }
        touch();
        break;
      }
      case WM_RBUTTONUP:
        if (hit && hit->handle) panel_menu(hit->panel);
        else open_spawn();
        break;
      default: break;
    }
  }

  // --- the surroundings and walking ---
  // "city8": RP_City8 itself (assets\\city8\\map\\rp_city8.fisc), or the small apartment if it isn't there;
  // "apartment": the small one; "none": the grid.
  void apply_scene(float floor) {
    if (room.scene == "none") {
      if (renderer.has_scene()) {
        renderer.set_scene(nullptr, L"");
        scene = Scene{};
        collider = Collider{};
        mover = Mover{};
        scene_floor = 1e9f;
        map_on = false;
        if (shops) shops->place(false, {}, 0, floor);
        if (things) things->place(false, {}, 0, floor);
        if (gallery) gallery->place(false, {}, 0, floor);
        logf("scene none");
        place_npc_spots(floor);
      }
      if (tv) tv->place(scene, desk_spot);
      if (radios) radios->place(desk_spot);
      return;
    }
    if (renderer.has_scene() && std::fabs(floor - scene_floor) < 0.01f) return;
    std::string err;
    bool map = room.scene == "city8" && load_map(floor, err);
    if (!map) {
      if (room.scene == "city8") logf("RP_City8's map: %s; the apartment instead", err.c_str());
      scene = make_city8_apartment(floor);
      collider = Collider{};
      mover = Mover{};
    }
    scene_floor = floor;
    map_on = map;
    if (shops) shops->place(map_on, map_spawn, map_spawn_yaw, floor);
    if (things) things->place(map_on, map_spawn, map_spawn_yaw, floor);
    if (gallery) gallery->place(map_on, map_spawn, map_spawn_yaw, floor);
    int missing = renderer.set_scene(&scene, asset_dir);
    logf("scene %s: %zu triangles, %zu batches, %zu lights, %d textures missing (from \"%s\")",
         map ? "RP_City8" : "apartment", scene.triangles(), scene.batches.size(), scene.lights.size(), missing,
         narrow(asset_dir).c_str());
    if (tv) tv->place(scene, desk_spot);
    if (radios) radios->place(desk_spot);
    settle();
    place_npc_spots(floor);
  }
  bool load_map(float floor, std::string& err) {
    std::wstring dir = asset_dir + L"\\map";
    std::ifstream f(dir + L"\\rp_city8.fisc", std::ios::binary);
    if (!f) {
      err = "no rp_city8.fisc";
      return false;
    }
    std::string bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (!read_fisc(bytes, scene, err)) return false;
    std::set<std::string> have;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\*.png").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
      do {
        std::string n = narrow(fd.cFileName);
        n = n.substr(0, n.size() - 4);
        std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        have.insert(n);
      } while (FindNextFileW(h, &fd));
      FindClose(h);
    }
    dress_map(scene, have);
    // Where your desk stands in the city: spawn.txt, "x y z yaw" (metres in the map's own space, degrees).
    float sx = -137.5f, sy = -49.7f, sz = -251.0f, syaw = 60;  // the neon hall by the Metropolice banner
    std::ifstream sp(dir + L"\\spawn.txt");
    if (sp) sp >> sx >> sy >> sz >> syaw;
    if (spawn_at) sx = (*spawn_at)[0], sy = (*spawn_at)[1], sz = (*spawn_at)[2], syaw = (*spawn_at)[3];
    logf("map: desk at %.1f %.1f %.1f facing %.0f", sx, sy, sz, syaw);
    desk_spot[0] = sx, desk_spot[1] = sy, desk_spot[2] = sz, desk_spot[3] = syaw;
    place_map(scene, {sx, sy, sz}, syaw * kPi / 180, floor);
    map_spawn = {sx, sy, sz};
    map_spawn_yaw = syaw * kPi / 180;
    // Its signs and screens light it, each in its own colour.
    light_from_signs(scene, [&](const std::string& tex) {
      return tex == "white" ? std::array<float, 3>{1, 1, 1} : renderer.average_colour(asset_dir, tex);
    });
    collider.build(scene);
    double t0 = now_ms();
    mover.build(collider);
    mover.set_height(my_look.height);
    logf("map: %zu brushes to move over (%.0f ms)", mover.brushes(), now_ms() - t0);
    return true;
  }
  float eye_height() const { return -scene_floor; }  // flat: the eyes stand this high over the floor
  // Onto the floor under you (after a load, or a change of scene); back to the desk if there's none.
  void settle() {
    falling = {};
    if (vr || collider.empty()) return;
    float g;
    Vec3& p = room.camera.pos;
    if (collider.ground(p.x, p.z, p.y - eye_height() + 1.0f, 60, g)) p.y = g + eye_height();
    else if (collider.ground(0, 0, 1.0f, 60, g)) p = {0, g + eye_height(), 0};
    else p = {};
    mover.place({p.x, p.y - eye_height() + 0.05f, p.z});
    mover_cam = p;
  }
  float floor_here() const {
    if (vr && xr) return xr->floor_y();
    return room.scene == "city8" ? -1.6f : -1.2f;  // walking a city: standing height
  }

  // Where Milk stands: her feet on the floor.
  Vec3 milk_feet() const {
    if (vr && xr) return {head.position.x, rig.pos.y + xr->floor_y(), head.position.z};
    if (mover_on() && length(room.camera.pos - mover_cam) < 0.01f) return mover.feet();  // (not moved since by another)
    return room.camera.pos + Vec3{0, floor_here(), 0};
  }
  bool mover_on() const { return !vr && !mover.empty(); }
  // What the keys (and a middle-button drag, and a double-click's walk) ask of your movement this frame.
  MoverKeys mover_keys() {
    MoverKeys k;
    k.yaw = room.camera.yaw, k.pitch = room.camera.pitch;
    if (visible && GetForegroundWindow() == hwnd && !spawn_open) {
      auto key = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };
      k.forward = float(key('W') || key(VK_UP)) - float(key('S') || key(VK_DOWN));
      k.side = float(key('D')) - float(key('A'));
      k.run = key(VK_SHIFT);
      k.jump = key(VK_SPACE);
      k.duck = key('C') || (key(VK_CONTROL) && !key(VK_MENU));  // (Ctrl+Alt is the room's own keys)
      for (int h = 0; h < 2; ++h) k.grab[h] = mouselook && hand_down[h] && key(h ? VK_RBUTTON : VK_LBUTTON);
    }
    k.forward += drag_fwd, k.side += drag_side;
    return k;
  }
  // A frame of moving as RZ does: the keys in, a tick or two of its movement, the camera at your eyes.
  void mover_frame(float dt) {
    for (int h = 0; h < 2; ++h)
      if (hand_down[h] && (!mouselook || !(GetAsyncKeyState(h ? VK_RBUTTON : VK_LBUTTON) & 0x8000))) hand_down[h] = false;
    MoverKeys k = mover_keys();
    bool asked = k.forward != 0 || k.side != 0 || k.jump || k.duck || k.grab[0] || k.grab[1];
    if (asked) walk_to.reset();
    if (walk_to) {  // gliding to a spot double-clicked on the floor: walking there
      Vec3 d = *walk_to - room.camera.pos;
      d.y = 0;
      if (length(d) < 0.2f || now_ms() - walk_to_since > 15000) walk_to.reset();
      else if (now_ms() - walk_to_since > 600 && length(Vec3{mover.vel().x, 0, mover.vel().z}) < 0.3f) walk_to.reset();  // in the way
      else k.forward = 1, k.yaw = std::atan2(d.x, -d.z), k.pitch = 0;
    }
    if (length(room.camera.pos - mover_cam) > 0.01f) {  // moved by something else (the desk, an agent, a load)
      mover.place({room.camera.pos.x, room.camera.pos.y - eye_height() + 0.05f, room.camera.pos.z});
    }
    Vec3 before = mover.feet();
    mover.step(k, dt);
    Vec3 f = mover.feet();
    room.camera.pos = f + Vec3{0, eye_height() * mover.eye_share(), 0};
    mover_cam = room.camera.pos;
    if (mover.take_impact() > 3.0f) play_step(f);  // a hard landing
    if (length(f - before) > 1e-4f || asked) touch();
  }
  // Where NPCs can walk, worked out again for this map (on a thread).
  void place_npc_spots(float floor) { npcs.set_map(scene, collider, floor); }

  void keep_in_room(Vec3& p) {
    if (!collider.empty()) return;  // the map's walls do it
    if (renderer.has_scene()) scene.clamp_to_floor(p);
    p.x = std::clamp(p.x, -50.0f, 50.0f);
    p.z = std::clamp(p.z, -50.0f, 50.0f);
  }
  // Flat: a step `ahead` along where you look (level) and `right` of it, in metres.
  void walk_by(float ahead, float right, bool gliding = false) {
    float sy = std::sin(room.camera.yaw), cy = std::cos(room.camera.yaw);
    float dx = sy * ahead + cy * right, dz = -cy * ahead + sy * right;
    Vec3& p = room.camera.pos;
    if (!collider.empty()) {
      // Long steps in short ones, so a wheel notch can't pass through a wall.
      int n = std::max(1, int(std::ceil(std::sqrt(dx * dx + dz * dz) / 0.2f)));
      for (int i = 0; i < n; ++i) {
        Vec3 feet = collider.move({p.x, p.y - eye_height(), p.z}, dx / n, dz / n, falling);
        p = {feet.x, feet.y + eye_height(), feet.z};
      }
    } else {
      p.x += dx, p.z += dz;
      if (falling.on_ground) p.y = 0;
      keep_in_room(p);
    }
    if (!gliding) walk_to.reset();
    touch();
  }
  // Gravity on you while you're off the floor: a jump's arc, a drop off an edge, landing.
  void fall_frame(float dt) {
    if (falling.on_ground && collider.empty()) return;
    Vec3& p = room.camera.pos;
    if (collider.empty()) {  // the apartment: a flat floor at your feet
      Vec3 feet{p.x, p.y, p.z};
      collider.fall(feet, falling, dt);
      if (feet.y <= 0) feet.y = 0, falling = {};
      p.y = feet.y;
    } else {
      Vec3 feet{p.x, p.y - eye_height(), p.z};
      collider.fall(feet, falling, dt);
      p.y = feet.y + eye_height();
      if (feet.y < -500) settle();  // fell out of the world somehow: back on a floor
    }
    if (!falling.on_ground) touch();
  }
  // Where a pixel's ray meets the floor, if it does (looking down at it, not too far off).
  std::optional<Vec3> floor_at(POINT local) {
    Ray r = renderer.ray_through(view_cam(), float(local.x), float(local.y));
    float fy = renderer.has_scene() ? room.camera.pos.y - eye_height() : -1.2f;  // the floor you stand on
    if (r.dir.y > -0.05f) return std::nullopt;
    float t = (fy - r.origin.y) / r.dir.y;
    if (t <= 0 || t > 40) return std::nullopt;
    Vec3 p = r.origin + r.dir * t;
    p.y = room.camera.pos.y;
    keep_in_room(p);
    return p;
  }
  void back_to_desk() {
    walk_to.reset();
    room.camera.pos = {};
    settle();
    rig = Rig{};
    if (xr) xr->set_rig(rig);
    touch();
    logf("back to the desk");
  }
  bool title_bar(HWND w, const Hit& h) {
    POINT pt = uv_to_screen(w, h.u, h.v);
    if (w == title_win && std::abs(pt.x - title_at.x) <= 1 && std::abs(pt.y - title_at.y) <= 1) return title_ans;
    title_win = w, title_at = pt;
    title_ans = on_title_bar(w, h.u, h.v);
    return title_ans;
  }
  // Start carrying panel `i` from the pointer's ray, keeping where on it you took hold.
  void start_carry(int i, const Ray& ray) {
    Panel& p = room.panels[i];
    p.anchor_at(room.camera.pos);  // carried, it turns to face you where you stand
    float yaw, h;
    Room::place_on_ray(ray, p.anchor, p.distance, yaw, h);
    drag_dyaw = p.yaw - yaw;
    drag_dh = p.height - h;
    carry_anchor = p.anchor;
    carry_dist = p.distance;
    drag = Drag::Move;
    drag_panel = i;
  }
  void carry(int i, const Ray& ray) {
    carry_pose(room.panels[i], ray);
    snap_to_panels(room.panels, i);
  }
  void carry_pose(Panel& p, const Ray& ray) {
    p.anchor = carry_anchor;
    p.distance = carry_dist;
    float yaw, h;
    Room::place_on_ray(ray, p.anchor, p.distance, yaw, h);
    p.yaw = yaw + drag_dyaw;
    p.height = h + drag_dh;
    p.pitch = 0;  // held, it stands up again; laid on something, it lies as that does
    lay_on(p, ray.origin);
  }

  // --- the things in the city you can carry ---
  void gather_movables() {
    movables.clear();
    if (tv)
      if (const Panel* p = tv->grab_panel()) movables.push_back({Movable::Kind::Tv, "", -1, *p});
    if (radios)
      for (int k = 0; k < kRadioCount; ++k) movables.push_back({Movable::Kind::Radio, "", k, *radios->grab_panel(k)});
    for (size_t k = 0; k < boards.shown().size() && k < boards.shown_ids().size(); ++k)
      movables.push_back({Movable::Kind::Board, boards.shown_ids()[k], -1, boards.shown()[k]});
    if (shops)
      for (int k = 0; k < (int)shops->shops().size(); ++k)
        if (const Panel* p = shops->board_panel(k)) movables.push_back({Movable::Kind::Shop, "", k, *p});
    if (things)  // carried by the case itself, not a handle (see Drag::Press)
      for (int k = 0; k < (int)things->things().size(); ++k)
        if (const Panel* p = things->front_panel(k)) movables.push_back({Movable::Kind::Thing, "", k, *p});
    if (gallery)  // by the handle under it, or the picture itself (see on_mouse)
      for (int k = 0; k < gallery->count(); ++k)
        if (const Panel* p = gallery->panel(k)) movables.push_back({Movable::Kind::Picture, "", k, *p});
  }
  int movable_of_picture(int k) const {
    for (int i = 0; i < (int)movables.size(); ++i)
      if (movables[i].kind == Movable::Kind::Picture && movables[i].index == k) return i;
    return -1;
  }
  int movable_of_thing(int k) const {
    for (int i = 0; i < (int)movables.size(); ++i)
      if (movables[i].kind == Movable::Kind::Thing && movables[i].index == k) return i;
    return -1;
  }
  // The handle a ray is on, and how far along: (index into movables, t).
  std::optional<std::pair<int, float>> movable_handle(const Ray& r) const {
    Room handles;
    for (auto& m : movables) {
      handles.panels.push_back(m.panel);
      if (m.kind == Movable::Kind::Thing) handles.panels.back().width = 0;  // no handle: never picked
    }
    auto h = handles.pick(r);
    if (h && h->handle && movables[h->panel].kind != Movable::Kind::Thing) return std::make_pair(h->panel, h->t);
    return std::nullopt;
  }
  void start_carry_movable(int k, const Ray& ray) {
    carried = movables[k];
    Panel& p = carried.panel;
    p.anchor_at(room.camera.pos);
    float yaw, h;
    Room::place_on_ray(ray, p.anchor, p.distance, yaw, h);
    drag_dyaw = p.yaw - yaw;
    drag_dh = p.height - h;
    carry_anchor = p.anchor;
    carry_dist = p.distance;
    drag = Drag::Move;
    drag_panel = -1;
    drag_movable = k;
  }
  void move_movable(const Movable& m) {
    Vec3 c = m.panel.centre(), o = m.panel.out();
    switch (m.kind) {
      case Movable::Kind::Tv: if (tv) tv->move_live(c, o); break;
      case Movable::Kind::Board: boards.move_live(m.id, c, o); break;
      case Movable::Kind::Shop: if (shops) shops->move_live(m.index, c, o); break;
      case Movable::Kind::Thing: if (things) things->move_live(m.index, c, o, vr ? head.position : room.camera.pos); break;
      case Movable::Kind::Radio: if (radios) radios->move_live(m.index, c, o); break;
      case Movable::Kind::Picture: if (gallery) gallery->move_live(m.index, c, o); break;
    }
  }
  void let_go_movable(const Movable& m) {
    switch (m.kind) {
      case Movable::Kind::Tv: if (tv) tv->let_go(); break;
      case Movable::Kind::Board: boards.let_go(m.id); break;
      case Movable::Kind::Shop: if (shops) shops->let_go(m.index); break;
      case Movable::Kind::Thing: if (things) things->let_go(m.index); break;
      case Movable::Kind::Radio: if (radios) radios->let_go(m.index); break;
      case Movable::Kind::Picture: if (gallery) gallery->let_go(m.index); break;
    }
    logf("moved %s", m.kind == Movable::Kind::Tv ? "the TV" : m.kind == Movable::Kind::Board ? m.id.c_str()
                     : m.kind == Movable::Kind::Shop ? "a shop" : m.kind == Movable::Kind::Picture ? "a picture"
                     : m.kind == Movable::Kind::Radio ? "a radio" : "a thing");
  }

  // A carried panel pushed against a wall, a table or a ceiling lies flat on it; brought up to another panel's
  // edge, it snaps to it.
  void lay(int i, Vec3 eye) {
    lay_on(room.panels[i], eye);
    snap_to_panels(room.panels, i);
  }
  void lay_on(Panel& p, Vec3 eye) {
    if (!collider.empty()) {
      Vec3 d = p.centre() - eye;
      float len = length(d);
      if (len > 0.05f) {
        Vec3 past = eye + d * ((len + 0.08f) / len);  // a little beyond it: pressed against
        float along;
        Vec3 n;
        if (collider.wall_on(eye, past, along, n, true)) p.set_pose(eye + (past - eye) * along + n * 0.012f, n, d);
      }
    }
  }

  // --- menus ---
  void room_menu() {
    POINT at{};  // where you right-clicked, before the menu takes the cursor away
    bool at_room = cursor_in_room(at);
    auto wins = open_windows();
    HMENU pinm = CreatePopupMenu();
    int n = 0;
    for (size_t i = 0; i < wins.size() && i < 200; ++i) {
      bool pinned = std::any_of(room.panels.begin(), room.panels.end(), [&](auto& p) { return p.window == wins[i].window; });
      RECT fr = frame_bounds((HWND)(uintptr_t)wins[i].window);
      if (pinned) continue;
      std::wstring label = widen(wins[i].title).substr(0, 70) + L"\t" + widen(wins[i].exe);
      if (IsIconic((HWND)(uintptr_t)wins[i].window) || fr.right - fr.left < 200) label += L" (minimised)";
      AppendMenuW(pinm, MF_STRING, kMenuPinBase + UINT(i), label.c_str());
      ++n;
    }
    if (!n) AppendMenuW(pinm, MF_STRING | MF_GRAYED, 0, L"(every window is pinned)");
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_POPUP, (UINT_PTR)pinm, L"Pin a window");
    // Claude's artifacts (any web page): the gallery, a link you copied, or one you opened lately.
    std::string copied = link_in(clipboard_text());
    HMENU webm = CreatePopupMenu();
    AppendMenuW(webm, MF_STRING, kMenuWebGallery, L"My artifacts (the claude.ai gallery)");
    if (!copied.empty())
      AppendMenuW(webm, MF_STRING, kMenuWebClip, (L"Open the link I copied: " + widen(label_of({copied, ""}, 50))).c_str());
    else
      AppendMenuW(webm, MF_STRING | MF_GRAYED, 0, L"Open the link I copied (copy an artifact's link first)");
    if (!recent.items.empty()) {
      AppendMenuW(webm, MF_SEPARATOR, 0, nullptr);
      for (size_t k = 0; k < recent.items.size(); ++k)
        AppendMenuW(webm, MF_STRING, kMenuWebRecent + UINT(k), widen(label_of(recent.items[k])).c_str());
    }
    AppendMenuW(m, MF_POPUP, (UINT_PTR)webm, L"Claude artifacts");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, kMenuDesk, L"Back to my desk");
    AppendMenuW(m, MF_STRING, kMenuCustomise, L"Customise my look...");
    if (mover_on()) {
      HMENU waym = CreatePopupMenu();
      const MoveWay ways[3] = {MoveWay::Basic, MoveWay::Skate, MoveWay::Triple};
      for (int i = 0; i < 3; ++i)
        AppendMenuW(waym, MF_STRING | (mover.way() == ways[i] ? MF_CHECKED : 0), kMenuWayBasic + UINT(i), way_name(ways[i]));
      AppendMenuW(m, MF_POPUP, (UINT_PTR)waym, L"How I move");
    }
    if (!room.panels.empty()) AppendMenuW(m, MF_STRING, kMenuTidy, L"Tidy my screens round me");
    if (!vr) AppendMenuW(m, MF_STRING, kMenuMind, L"Mind space\tHome");
    HMENU around = CreatePopupMenu();
    AppendMenuW(around, MF_STRING | (room.scene == "city8" ? MF_CHECKED : 0), kMenuSceneCity, L"City 8 (RP_City8)");
    AppendMenuW(around, MF_STRING | (room.scene == "apartment" ? MF_CHECKED : 0), kMenuSceneFlat, L"A small City 8 flat");
    AppendMenuW(around, MF_STRING | (room.scene == "none" ? MF_CHECKED : 0), kMenuSceneNone, L"Nothing (the grid)");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)around, L"Surroundings");
    HMENU shopm = CreatePopupMenu();
    if (shops) {
      for (size_t i = 0; i < shops->shops().size() && i < 200; ++i)
        AppendMenuW(shopm, MF_STRING, kMenuShopHere + UINT(i), (L"Put " + widen(shops->shops()[i].name) + L" here").c_str());
      if (!shops->shops().empty()) AppendMenuW(shopm, MF_SEPARATOR, 0, nullptr);
    }
    AppendMenuW(shopm, MF_STRING, kMenuShopEdit, L"Edit the shop list (shops.json)");
    AppendMenuW(shopm, MF_STRING, kMenuShopScripts, L"Open the scripts folder");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)shopm, L"Shops");
    HMENU thingm = CreatePopupMenu();
    AppendMenuW(thingm, MF_STRING, kMenuThingAdd, L"Put a program here...\t(or drop files on the room)");
    AppendMenuW(thingm, MF_STRING, kMenuThingEdit, L"Edit the list (things.json)");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)thingm, L"Things");
    if (tv && tv->can_hang()) AppendMenuW(m, MF_STRING, kMenuTv, L"Put the TV here (a wall or the floor)");
    // Workspots: where Claude's NPCs work, made where you right-clicked (or where you stand).
    HMENU spotm = CreatePopupMenu();
    UINT ready = npcs.ready() ? 0 : MF_GRAYED;
    HMENU forkind = CreatePopupMenu();
    AppendMenuW(forkind, MF_STRING | ready, kMenuSpotBase, L"Everyone");
    AppendMenuW(forkind, MF_SEPARATOR, 0, nullptr);
    auto& kinds = task_kinds();
    for (size_t i = 0; i < kinds.size() && i < 80; ++i)
      if (kinds[i] != "claude")
        AppendMenuW(forkind, MF_STRING | ready, kMenuSpotBase + 1 + UINT(i), (widen(kinds[i]) + L" tasks").c_str());
    AppendMenuW(spotm, MF_POPUP | ready, (UINT_PTR)forkind, L"Make a workspot here for");
    AppendMenuW(spotm, MF_STRING | ready, kMenuSpotEntrance, L"Make the entrance here (where they come and go)");
    AppendMenuW(spotm, MF_STRING | ready, kMenuSpotRemove, L"Remove my workspot here");
    AppendMenuW(spotm, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(spotm, MF_STRING | (npcs.showing_spots() ? MF_CHECKED : 0), kMenuSpotShow, L"Show workspots");
    if (npcs.shown()) AppendMenuW(m, MF_POPUP, (UINT_PTR)spotm, npcs.ready() ? L"Workspots" : L"Workspots (working out the floor...)");
    else DestroyMenu(spotm);
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    HMENU livem = CreatePopupMenu();
    AppendMenuW(livem, MF_STRING | (live_mode == LiveMode::Auto ? MF_CHECKED : 0), kMenuLiveAuto,
                L"When something captures my screen");
    AppendMenuW(livem, MF_STRING | (live_mode == LiveMode::On ? MF_CHECKED : 0), kMenuLiveOn, L"Always (I'm live)");
    AppendMenuW(livem, MF_STRING | (live_mode == LiveMode::Off ? MF_CHECKED : 0), kMenuLiveOff, L"Never");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)livem, L"Live badge\tCtrl+Alt+L");
    AppendMenuW(m, MF_STRING, kMenuHide, L"Hide the room\tCtrl+Alt+F");
    AppendMenuW(m, MF_STRING, kMenuQuit, L"Quit FullImmersion\tCtrl+Alt+Q");
    UINT cmd = track(m);
    DestroyMenu(m);
    if (cmd >= kMenuPinBase && cmd - kMenuPinBase < wins.size()) pin(wins[cmd - kMenuPinBase]);
    else if (cmd == kMenuHide) toggle();
    else if (cmd == kMenuWebGallery) open_web(kArtifactGallery, "Claude artifacts");
    else if (cmd == kMenuWebClip && !copied.empty()) open_web(copied, "");
    else if (cmd >= kMenuWebRecent && cmd - kMenuWebRecent < recent.items.size()) {
      Link l = recent.items[cmd - kMenuWebRecent];
      open_web(l.url, l.title);
    }
    else if (cmd == kMenuLiveAuto) set_live_mode(LiveMode::Auto);
    else if (cmd == kMenuLiveOn) set_live_mode(LiveMode::On);
    else if (cmd == kMenuLiveOff) set_live_mode(LiveMode::Off);
    else if (cmd == kMenuDesk) back_to_desk();
    else if (cmd == kMenuCustomise) open_customise();
    else if (cmd >= kMenuWayBasic && cmd <= kMenuWayTriple) {
      MoveWay w = cmd == kMenuWaySkate ? MoveWay::Skate : cmd == kMenuWayTriple ? MoveWay::Triple : MoveWay::Basic;
      mover.set_way(w);
      toast = narrow(way_name(w));
      toast_until = now_ms() + 2500;
    }
    else if (cmd == kMenuTidy) tidy_round_me();
    else if (cmd == kMenuMind) toggle_mind();
    else if (shops && cmd >= kMenuShopHere && cmd - kMenuShopHere < shops->shops().size()) {
      // A couple of metres ahead of you, facing you.
      Vec3 feet = room.camera.pos;
      feet.y = vr ? rig.pos.y + floor_here() : room.camera.pos.y - eye_height();
      if (collider.empty() && !vr) feet.y = shops->floor_y();
      shops->put_here(int(cmd - kMenuShopHere),
                      place_here(feet, room.camera.yaw, shops->map(), shops->spawn(), shops->spawn_yaw(), shops->floor_y()));
    } else if (cmd == kMenuShopEdit && shops) {
      edit_shops();
    } else if (cmd == kMenuThingAdd && things) {
      pick_thing_file();
    } else if (cmd == kMenuThingEdit && things) {
      ShellExecuteW(nullptr, L"open", L"notepad.exe", (L"\"" + things->path() + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
    } else if (cmd == kMenuShopScripts && shops) {
      open_scripts();
    } else if (cmd == kMenuTv) {
      if (at_room && !tv->hang(renderer.ray_through(view_cam(), float(at.x), float(at.y))))
        MessageBoxW(hwnd, L"The TV doesn't fit there. Point at a flat, clear stretch of wall, or at open floor.",
                    L"FullImmersion", MB_ICONINFORMATION);
    }
    else if (cmd == kMenuSceneCity || cmd == kMenuSceneNone || cmd == kMenuSceneFlat)
      go_to_scene(cmd == kMenuSceneCity ? "city8" : cmd == kMenuSceneFlat ? "apartment" : "none");
    else if (cmd == kMenuSpotShow) npcs.show_spots(!npcs.showing_spots());
    else if (cmd >= kMenuSpotBase && cmd <= kMenuSpotRemove) {
      // Where you right-clicked on the floor; else where you stand.
      Vec3 where = milk_feet(), hit;
      if (at_room && npcs.floor_hit(renderer.ray_through(view_cam(), float(at.x), float(at.y)), hit)) where = hit;
      if (cmd == kMenuSpotRemove) {
        if (!npcs.remove_workspot(where, milk_feet()))
          MessageBoxW(hwnd, L"None of your workspots is near there.", L"FullImmersion", MB_ICONINFORMATION);
      } else {
        std::string kind = cmd == kMenuSpotEntrance ? "entrance"
                           : cmd == kMenuSpotBase   ? "any"
                           : cmd - kMenuSpotBase - 1 < task_kinds().size() ? task_kinds()[cmd - kMenuSpotBase - 1]
                                                                            : "any";
        npcs.add_workspot(kind, where, 1.5f, milk_feet());
      }
    }
    else if (cmd == kMenuQuit) running = false;
  }
  void tidy_round_me() {  // round where you stand (your head, in the headset), ahead the way you face
    Vec3 eye = vr ? head.position : room.camera.pos;
    tidy(room.panels, eye, room.camera.yaw);
    touch();
    logf("tidied %zu screens", room.panels.size());
  }
  void edit_shops() {
    if (shops) ShellExecuteW(nullptr, L"open", L"notepad.exe", (L"\"" + shops->path() + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
  }
  void open_scripts() {
    if (!shops) return;
    std::wstring d = shops->path().substr(0, shops->path().find_last_of(L'\\')) + L"\\scripts";
    CreateDirectoryW(d.c_str(), nullptr);
    ShellExecuteW(nullptr, L"open", d.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
  }
  void go_to_scene(const std::string& where) {
    room.scene = where;
    room.camera.pos = {};  // a new place: start at the desk
    scene_floor = 1e9f;
    apply_scene(floor_here());
    touch();
  }

  // --- the spawn menu ---
  // Every tile and what it does. Each kind of thing adds its own here (and nowhere else), in its own category.
  void spawn_fill() {
    spawn_tiles.clear();
    spawn_acts.clear();
    auto add = [&](SpawnTile t, std::function<void()> act) {
      spawn_tiles.push_back(std::move(t));
      spawn_acts.push_back(std::move(act));
    };
    // Your windows not in the room yet: pinned, and in your hand.
    for (auto& w : open_windows()) {
      if (std::any_of(room.panels.begin(), room.panels.end(), [&](auto& p) { return p.window == w.window; })) continue;
      SpawnTile t{"Windows", w.title, w.exe, "", "hwnd:" + std::to_string(w.window), 0x6c8cff, false};
      add(t, [this, w] { hold_panel(pin(w)); });
    }
    // The ones in it: brought to you.
    for (int i = 0; i < (int)room.panels.size(); ++i) {
      const Panel& p = room.panels[i];
      SpawnTile t{"My screens", p.title.empty() ? p.exe : p.title, p.window ? p.exe + ": bring it here" : p.exe + " (closed)",
                  "", p.window ? "hwnd:" + std::to_string(p.window) : "", 0x5cc8ff, false};
      add(t, [this, i] { hold_panel(i); });
    }
    // The radios: switched on and off from here too, signed in, their stations.
    if (radios) {
      for (int k = 0; k < kRadioCount; ++k) {
        bool on = radios->on(k);
        std::string now = radios->now_playing(k);
        SpawnTile t{"Radio", k ? "Video radio" : "Music radio",
                    on ? (now.empty() ? "on" : now) : (k ? "switch it on: videos on the TV" : "switch it on"),
                    k ? "TV" : "FM", "", k ? 0x78c8ffu : 0xc88cffu, on};
        add(t, [this, k] { radios->switch_on(k, !radios->on(k)); });
      }
      add(SpawnTile{"Radio", radios->signed_in() ? "YouTube: signed in" : "Sign in to YouTube",
                    radios->signed_in() ? "again, or as someone else" : "for your likes and your feed", "G", "", 0xff6c6c,
                    radios->signed_in()},
          [this] { open_web(kYoutubeSignIn, "Sign in to YouTube"); });
      add(SpawnTile{"Radio", "Edit the stations", "radio.json", "{}", "", 0xc88cff, false}, [this] {
        ShellExecuteW(nullptr, L"open", L"notepad.exe", (L"\"" + radios->stations_path() + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
      });
      if (std::string m = radios->missing(); !m.empty())
        add(SpawnTile{"Radio", "The radio's players", m, "?", "", 0xff8c5c, false}, [this] {
          ShellExecuteW(nullptr, L"open", radios->dir().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        });
    }
    // The things standing in the city, carried to wherever you are.
    gather_movables();
    for (int k = 0; k < (int)movables.size(); ++k) {
      const Movable& m = movables[k];
      SpawnTile t;
      t.category = "Things";
      if (m.kind == Movable::Kind::Tv) t.label = "The TV", t.detail = "plays what you watch", t.glyph = "TV", t.rgb = 0xff8c5c;
      else if (m.kind == Movable::Kind::Radio) {
        t.category = "Radio", t.label = m.index ? "Bring the video radio" : "Bring the music radio";
        t.detail = "here, to put down", t.glyph = m.index ? "TV" : "FM", t.rgb = m.index ? 0x78c8ff : 0xc88cff;
      }
      else if (m.kind == Movable::Kind::Board) {
        t.label = m.id, t.detail = "a board", t.rgb = 0x5cffb0;
        if (!t.label.empty()) t.label[0] = char(std::toupper((unsigned char)t.label[0]));
      } else if (m.kind == Movable::Kind::Thing) {
        if (!things || m.index >= (int)things->things().size()) continue;
        const Thing& th = things->things()[m.index];  // a program's case: its own category
        t.category = "Programs", t.label = th.item.name, t.detail = th.item.note.empty() ? "bring it here" : th.item.note;
        t.icon = th.item.run, t.rgb = th.colour ? th.colour : 0x8a6cff;
      } else if (m.kind == Movable::Kind::Picture) {
        if (!gallery || m.index >= gallery->count()) continue;
        const HungPicture& p = gallery->hung(m.index);
        t.category = "Gallery", t.label = gallery->label(m.index), t.detail = "bring it here";
        t.glyph = p.video() ? "\xE2\x96\xB6" : p.gif() ? "GIF" : "P", t.rgb = 0xffaa6e;
      } else if (shops && m.index < (int)shops->shops().size()) {
        const Shop& sh = shops->shops()[m.index];
        t.label = sh.name, t.detail = sh.sign.empty() ? "a shop" : sh.sign, t.rgb = sh.accent;
      }
      add(t, [this, k] { hold_movable(k); });
    }
    if (things) {
      add(SpawnTile{"Programs", "Add a program...", "an exe, a script, a shortcut", "+", "", 0x8a6cff, false},
          [this] { pick_thing_file(); });
      add(SpawnTile{"Programs", "Edit the list", "things.json", "{}", "", 0x8a6cff, false}, [this] {
        ShellExecuteW(nullptr, L"open", L"notepad.exe", (L"\"" + things->path() + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
      });
    }
    // The gallery: Hydrus's feeds, to hang pictures and videos from.
    if (gallery) {
      add(SpawnTile{"Gallery", "Browse Hydrus", "inbox, pages, searches", "H", "", 0xffaa6e, false},
          [this] { open_gallery(); });
      if (!gallery->connected())
        add(SpawnTile{"Gallery", "Connect to Hydrus", "approve it in Hydrus", "+", "", 0xffaa6e, false}, [this] {
          gallery->connect();
          open_gallery();
        });
      add(SpawnTile{"Gallery", "Edit my feeds", "hydrus.json", "{}", "", 0xffaa6e, false}, [this] {
        ShellExecuteW(nullptr, L"open", L"notepad.exe", (L"\"" + gallery->settings_path() + L"\"").c_str(), nullptr,
                      SW_SHOWNORMAL);
      });
    }
    // Claude artifacts, as pages in the room.
    add(SpawnTile{"Artifacts", "My artifacts", "the claude.ai gallery", "A", "", 0xd97757, false},
        [this] { open_web(kArtifactGallery, "Claude artifacts"); });
    if (std::string copied = link_in(clipboard_text()); !copied.empty())
      add(SpawnTile{"Artifacts", "The link I copied", label_of({copied, ""}, 40), "@", "", 0xd97757, false},
          [this, copied] { open_web(copied, ""); });
    for (size_t k = 0; k < recent.items.size(); ++k) {
      Link l = recent.items[k];
      add(SpawnTile{"Artifacts", label_of(l, 50), "opened before", "A", "", 0xd97757, false}, [this, l] { open_web(l.url, l.title); });
    }
    // Workspots: where Claude's NPCs work, made where you stand.
    if (npcs.shown()) {
      auto spot = [&](std::string label, std::string kind) {
        add(SpawnTile{"Workspots", label, npcs.ready() ? "where you stand" : "working out the floor...", "W", "", 0x5cffb0, false},
            [this, kind] {
              if (!npcs.ready()) return;
              if (kind == "remove") {
                if (!npcs.remove_workspot(milk_feet(), milk_feet()))
                  MessageBoxW(hwnd, L"None of your workspots is near here.", L"FullImmersion", MB_ICONINFORMATION);
              } else {
                npcs.add_workspot(kind, milk_feet(), 1.5f, milk_feet());
              }
            });
      };
      spot("Workspot for everyone", "any");
      for (auto& k : task_kinds())
        if (k != "claude") spot("Workspot for " + k + " tasks", k);
      spot("The entrance", "entrance");
      spot("Remove my workspot here", "remove");
      add(SpawnTile{"Workspots", "Show workspots", "", "W", "", 0x5cffb0, npcs.showing_spots()},
          [this] { npcs.show_spots(!npcs.showing_spots()); });
    }
    // Every shop's programs, scripts and links, each shop its own category.
    if (shops)
      for (int s = 0; s < (int)shops->shops().size(); ++s) {
        const Shop& sh = shops->shops()[s];
        for (int row = 0; row < (int)sh.items.size(); ++row) {
          const ShopItem& it = sh.items[row];
          SpawnTile t{sh.name, it.name, it.note, "", it.run, sh.accent, false};
          add(t, [this, s, row] { shops->open(s, row); });
        }
      }
    // The room itself.
    auto room_tile = [&](const char* label, const char* detail, const char* glyph, bool on, std::function<void()> act) {
      add(SpawnTile{"Room", label, detail, glyph, "", 0xc08cff, on}, std::move(act));
    };
    room_tile("Back to my desk", "where your screens are", "D", false, [this] { back_to_desk(); });
    if (!room.panels.empty()) room_tile("Tidy my screens", "in rows round you", "T", false, [this] { tidy_round_me(); });
    room_tile("Customise my look", "colours, hair, clothes", "C", false, [this] { open_customise(); });
    room_tile("Mind space", "Home", "M", mind.on(), [this] { toggle_mind(); });
    room_tile("City 8", "RP_City8", "C8", room.scene == "city8", [this] { go_to_scene("city8"); });
    room_tile("A small flat", "City 8's apartment", "F", room.scene == "apartment", [this] { go_to_scene("apartment"); });
    room_tile("Nothing", "the grid", "#", room.scene == "none", [this] { go_to_scene("none"); });
    room_tile("Live badge: auto", "when something captures", "L", live_mode == LiveMode::Auto, [this] { set_live_mode(LiveMode::Auto); });
    room_tile("Live badge: always", "I'm live", "L", live_mode == LiveMode::On, [this] { set_live_mode(LiveMode::On); });
    room_tile("Live badge: never", "", "L", live_mode == LiveMode::Off, [this] { set_live_mode(LiveMode::Off); });
    room_tile("Edit the shops", "shops.json", "{}", false, [this] { edit_shops(); });
    room_tile("Scripts folder", "the kiosk's scripts", "S", false, [this] { open_scripts(); });
    room_tile("Hide the room", "Ctrl+Alt+F", "H", false, [this] { toggle(); });
    room_tile("Quit", "Ctrl+Alt+Q", "Q", false, [this] { running = false; });
  }
  void write_spawn_pictures() {
    spawn_view = std::make_unique<SpawnView>(device.get());
    spawn_fill();
    spawn.set(spawn_tiles);
    for (int c = 0; c < (int)spawn.categories.size(); ++c) {
      spawn.pick_category(c);
      spawn_view->picture(spawn, spawn_tiles, {});
      std::string png = encode_png(spawn_view->pixels(), SpawnMenu::kW, SpawnMenu::kH);
      std::ofstream f(spawn_pictures + std::to_string(c) + ".png", std::ios::binary);
      f << png;
      logf("spawn menu: %s, %zu tiles", spawn.categories[c].c_str(), spawn.shown(spawn_tiles).size());
    }
  }
  void gallery_check() {
    if (!gallery) return;
    double now = now_ms();
    auto write = [&](const std::string& name, const std::string& png) {
      std::ofstream f(gallery_pictures + name, std::ios::binary);
      f << png;
      logf("gallery check: wrote %s%s", gallery_pictures.c_str(), name.c_str());
    };
    if (gallery_step == 0) {
      gallery->open();
      gallery_step = 1, gallery_step_at = now + 5000;
    } else if (gallery_step == 1 && now > gallery_step_at) {
      gallery->picture({});  // asks for what it shows
      gallery_step_at = now + 3000, gallery_step = 2;
    } else if (gallery_step == 2 && now > gallery_step_at) {
      gallery->picture({});
      write("browser.png", encode_png(gallery->pixels(), GalleryBrowser::kW, GalleryBrowser::kH));
      // Its first files hung in a row ahead of you.
      Vec3 eye = room.camera.pos, ahead = room.camera.look(), right{std::cos(room.camera.yaw), 0, std::sin(room.camera.yaw)};
      for (int i = 0; i < 4; ++i)
        if (auto f = gallery->click({GalleryBrowser::Hit::Tile, i}))
          gallery->hang(*f, eye + ahead * 2.0f + right * (float(i) - 1.5f) * 1.05f, ahead * -1.0f);
      gallery->close();
      gallery_step = 3, gallery_step_at = now + 6000;
    } else if (gallery_step == 3 && now > gallery_step_at) {
      AgentRequest req;
      req.method = "GET", req.path = "/look";
      req.query["fov"] = "90";
      write("room.png", look(req).body);
      gallery_step = 4;
      quit_at = now + 500;
    }
  }
  void open_spawn() {
    if (vr || !visible) return;
    set_mouselook(false);
    pass->close();
    spawn_fill();
    spawn.set(spawn_tiles);
    spawn_open = true;
    spawn_hover = {};
    take_keys();  // for the search
  }
  void close_spawn() {
    spawn_open = false;
    spawn_hover = {};
    if (spawn_view) spawn_view->forget_icons();
  }
  // --- the gallery's browser: a board in front of your eyes, as the spawn menu is ---
  bool gallery_open() const { return gallery && gallery->is_open(); }
  void open_gallery() {
    if (vr || !visible || !gallery) return;
    set_mouselook(false);
    pass->close();
    close_spawn();
    gallery->open();
    gallery_hover = {};
    take_keys();  // for its search
  }
  void close_gallery() {
    if (gallery) gallery->close();
    gallery_hover = {};
  }
  GalleryBrowser::Hit gallery_hit(POINT local, bool* on_it = nullptr) {
    Room one;
    one.panels.push_back(gallery_board);
    auto h = one.pick(renderer.ray_through(view_cam(), float(local.x), float(local.y)));
    if (on_it) *on_it = h && !h->handle;
    return h && !h->handle ? gallery->browser().hit(h->u, h->v) : GalleryBrowser::Hit{};
  }
  void gallery_mouse(UINT msg, WPARAM wp, POINT local) {
    bool on = false;
    auto h = gallery_hit(local, &on);
    switch (msg) {
      case WM_MOUSEMOVE: gallery_hover = h; break;
      case WM_MOUSEWHEEL:
        gallery->wheel(GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA, h);
        gallery_hover = gallery_hit(local);
        break;
      case WM_RBUTTONUP: close_gallery(); break;
      case WM_LBUTTONUP:  // (on the way up, so the click that takes a file doesn't also put it down)
        if (!on || h.kind == GalleryBrowser::Hit::Close) {
          close_gallery();
        } else if (auto file = gallery->click(h)) {
          close_gallery();
          take_picture(*file);
        }
        break;
      default: break;
    }
  }
  // A file from Hydrus, hung where you are and into your hand, to be put down where you click next.
  void take_picture(const HydrusFile& f) {
    Vec3 eye = vr ? head.position : room.camera.pos;
    Vec3 ahead = room.camera.look();
    int i = gallery->hang(f, eye + ahead * 2.0f, ahead * -1.0f);
    gather_movables();
    int k = movable_of_picture(i);
    if (k >= 0) hold_movable(k);
    logf("gallery: took file %lld (%s)", (long long)f.id, f.mime.c_str());
  }
  std::optional<std::pair<int, float>> picture_at(POINT local) {
    if (!gallery) return std::nullopt;
    return gallery->pick(renderer.ray_through(view_cam(), float(local.x), float(local.y)));
  }
  void picture_menu(int k) {
    if (!gallery || k < 0 || k >= gallery->count()) return;
    const HungPicture& p = gallery->hung(k);
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING | MF_GRAYED, 0, widen(gallery->label(k)).c_str());
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, kMenuPicBigger, L"Bigger\tscroll up on it");
    AppendMenuW(m, MF_STRING, kMenuPicSmaller, L"Smaller\tscroll down");
    if (p.video()) AppendMenuW(m, MF_STRING | (p.sound ? MF_CHECKED : 0), kMenuPicSound, L"Sound");
    AppendMenuW(m, MF_STRING, kMenuPicHydrus, L"Show it in Hydrus");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, kMenuPicRemove, L"Take it down");
    UINT cmd = track(m);
    DestroyMenu(m);
    switch (cmd) {
      case kMenuPicBigger: gallery->resize(k, 1.25f); break;
      case kMenuPicSmaller: gallery->resize(k, 0.8f); break;
      case kMenuPicSound: gallery->toggle_sound(k); break;
      case kMenuPicHydrus: gallery->show_in_hydrus(k); break;
      case kMenuPicRemove: gallery->remove(k); break;
      default: break;
    }
  }
  SpawnMenu::Hit spawn_hit(POINT local, bool* on_it = nullptr) {
    Room one;
    one.panels.push_back(spawn_board);
    auto h = one.pick(renderer.ray_through(view_cam(), float(local.x), float(local.y)));
    if (on_it) *on_it = h && !h->handle;
    return h && !h->handle ? spawn.hit(h->u, h->v, spawn_tiles) : SpawnMenu::Hit{};
  }
  void spawn_mouse(UINT msg, WPARAM wp, POINT local) {
    bool on = false;
    auto h = spawn_hit(local, &on);
    switch (msg) {
      case WM_MOUSEMOVE: spawn_hover = h; break;
      case WM_MOUSEWHEEL:
        spawn.wheel(GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA, spawn.shown(spawn_tiles).size());
        spawn_hover = spawn_hit(local);
        break;
      case WM_RBUTTONUP: close_spawn(); break;
      case WM_LBUTTONUP:  // (on the way up, so the click that picks a tile doesn't also put it down)
        if (!on) close_spawn();
        else if (h.kind == SpawnMenu::Hit::Category) spawn.pick_category(h.index);
        else if (h.kind == SpawnMenu::Hit::Up) spawn.wheel(1, spawn.shown(spawn_tiles).size());
        else if (h.kind == SpawnMenu::Hit::Down) spawn.wheel(-1, spawn.shown(spawn_tiles).size());
        else if (h.kind == SpawnMenu::Hit::Close) close_spawn();
        else if (h.kind == SpawnMenu::Hit::Tile && h.index < (int)spawn_acts.size()) {
          auto act = spawn_acts[h.index];
          logf("spawn: %s", spawn_tiles[h.index].label.c_str());
          close_spawn();
          act();
        }
        break;
      default: break;
    }
  }
  void on_char(wchar_t c) {
    if (gallery_open()) {  // its search; Esc clears it, then closes; Tab closes
      if (c == L'\t' || (c == 27 && !gallery->type(c))) close_gallery();
      else if (c != 27) gallery->type(c);
      return;
    }
    if (!spawn_open) {
      if (c == L'\t' && visible && !vr) open_spawn();
      return;
    }
    if (c == 27 || c == L'\t') close_spawn();
    else if (c == L'\b' || (c >= 32 && c < 127)) {
      spawn.type(char(c));
      spawn_hover = {};
    }
  }
  // In your hand, at the pointer, to be put down where you click next (the wheel takes it nearer or further).
  Ray pointer_ray(POINT& local) {
    if (mouselook || !cursor_in_room(local)) local = middle();
    return renderer.ray_through(view_cam(), float(local.x), float(local.y));
  }
  void hold_panel(int i) {
    if (i < 0 || i >= (int)room.panels.size()) return;
    POINT local;
    Ray r = pointer_ray(local);
    start_carry(i, r);
    drag_dyaw = drag_dh = 0;
    carry_dist = std::clamp(room.panels[i].width * 1.2f, 1.0f, 2.6f);
    carry(i, r);
    SetCapture(hwnd);
    drag_from = local;
    touch();
  }
  void hold_movable(int k) {
    gather_movables();
    if (k < 0 || k >= (int)movables.size()) return;
    POINT local;
    Ray r = pointer_ray(local);
    start_carry_movable(k, r);
    drag_dyaw = drag_dh = 0;
    carry_dist = std::clamp(carried.panel.width * 1.3f, 1.4f, 4.0f);
    carry_pose(carried.panel, r);
    move_movable(carried);
    SetCapture(hwnd);
    drag_from = local;
  }

  void panel_menu(int i) {
    Panel& p = room.panels[i];
    HMENU m = CreatePopupMenu();
    std::wstring title = widen(p.title.empty() ? p.exe : p.title).substr(0, 60) + (p.window ? L"" : L" (closed)");
    AppendMenuW(m, MF_STRING | MF_GRAYED, 0, title.c_str());
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, kMenuBigger, L"Bigger\tscroll up on the handle");
    AppendMenuW(m, MF_STRING, kMenuSmaller, L"Smaller\tscroll down");
    AppendMenuW(m, MF_STRING, kMenuCloser, L"Closer\tShift+scroll");
    AppendMenuW(m, MF_STRING, kMenuFarther, L"Farther");
    AppendMenuW(m, MF_STRING, kMenuNative, L"Window's own size (1:1 at this distance)");
    bool page = !p.url.empty();
    if (page) {  // a web page of our own: what a browser's buttons would do
      AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
      AppendMenuW(m, MF_STRING, kMenuWebReload, L"Reload\tF5");
      AppendMenuW(m, MF_STRING, kMenuWebBack, L"Back\tAlt+Left");
      HMENU sizes = CreatePopupMenu();
      for (UINT k = 0; k < std::size(kPageSizes); ++k)
        AppendMenuW(sizes, MF_STRING, kMenuWebSize + k, kPageSizes[k].label);
      AppendMenuW(m, MF_POPUP, (UINT_PTR)sizes, L"Page size");
      AppendMenuW(m, MF_STRING, kMenuWebCopy, L"Copy its link");
      AppendMenuW(m, MF_STRING, kMenuWebBrowser, L"Open it in my browser");
    }
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, kMenuUnpin, page ? L"Close" : L"Unpin");
    UINT cmd = track(m);
    DestroyMenu(m);
    if (i >= (int)room.panels.size()) return;
    Panel& q = room.panels[i];
    switch (cmd) {
      case kMenuBigger: q.width *= 1.25f; break;
      case kMenuSmaller: q.width /= 1.25f; break;
      case kMenuCloser: q.distance = std::max(0.4f, q.distance * 0.8f); break;
      case kMenuFarther: q.distance = std::min(8.0f, q.distance * 1.25f); break;
      case kMenuNative: {
        // As many metres as the window's pixels take up on the monitor at this distance and zoom.
        if (auto it = captures.find(q.window); it != captures.end() && it->second->width()) {
          float px_per_m = float(renderer.height()) / (2 * std::tan(room.camera.fov_y / 2) * q.distance);
          q.width = float(it->second->width()) / px_per_m;
        }
        break;
      }
      case kMenuUnpin: unpin(i); return;
      case kMenuWebReload: web.reload(win_of(q)); return;
      case kMenuWebBack: web.back(win_of(q)); return;
      case kMenuWebCopy: copy_text(q.url); return;
      case kMenuWebBrowser:
        if (is_web_url(q.url)) ShellExecuteW(nullptr, L"open", widen(q.url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return;
      default:
        if (cmd >= kMenuWebSize && cmd - kMenuWebSize < std::size(kPageSizes)) {
          const PageSize& z = kPageSizes[cmd - kMenuWebSize];
          web.resize(win_of(q), z.w, z.h);  // the panel takes the new shape from its picture, keeping its width
          return;
        }
        return;
    }
    touch();
  }

  UINT track(HMENU m) {
    POINT c;
    GetCursorPos(&c);
    SetForegroundWindow(hwnd);  // menus need their owner in front; we just had the click, so Windows allows it
    UINT cmd = (UINT)TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, c.x, c.y, 0, hwnd, nullptr);
    PostMessageW(hwnd, WM_NULL, 0, 0);
    return cmd;
  }

  void toggle() {
    visible = !visible;
    close_spawn();
    set_mouselook(false);
    pass->close();
    pass->all_home();
    ShowWindow(hwnd, visible ? SW_SHOWNOACTIVATE : SW_HIDE);
    // Num- is the room's only while the room is up; hidden, your other programs have it back.
    if (visible) RegisterHotKey(hwnd, kHotkeyLook, MOD_NOREPEAT, VK_SUBTRACT);
    else UnregisterHotKey(hwnd, kHotkeyLook);
    logf(visible ? "room shown" : "room hidden");
  }

  // --- the phone ---
  // P (the room has the keys) or Ctrl+Alt+P anywhere: out, up to your face, away. Headset: the left hand's A
  // (not on a window), out or away; it sits in that hand and the right hand points at it.
  void phone_next() {
    if (headless) return;
    if (vr) phone.state = phone.out() ? Phone::State::Away : Phone::State::Held;
    else phone.next();
    if (phone.out()) {
      if (!phone_screen) phone_screen = std::make_unique<PhoneScreen>(device.get());
      phone_screen->wake(logf);
    } else if (phone_screen && pass->target() == phone_screen->window()) {
      pass->close();
    }
    logf(phone.state == Phone::State::Away ? "phone away" : phone.state == Phone::State::Held ? "phone out" : "phone up");
  }
  void phone_update(float dt) {
    phone.update(dt);
    if (!phone_screen) return;
    if (!phone.visible()) {
      phone_screen->sleep();
      return;
    }
    phone_screen->update(logf);
    phone.aspect = phone_screen->aspect();
  }
  HWND phone_window() const {
    return phone.visible() && phone_screen && phone_screen->picture() ? phone_screen->window() : nullptr;
  }
  std::optional<Hit> phone_pick(const Ray& ray) const {
    if (!phone_window()) return std::nullopt;
    return phone.pick(ray);
  }
  void add_phone(std::vector<PanelDraw>& draws, bool hovered, bool picture_elsewhere) {
    if (!phone.visible()) return;
    PanelDraw c;  // the case: a dark slab
    c.panel = &phone.body();
    c.bare = true;
    draws.push_back(c);
    PanelDraw s;
    s.panel = &phone.screen();
    s.bare = true;
    s.picture = phone_screen ? phone_screen->picture() : nullptr;
    s.hovered = hovered;
    s.picture_elsewhere = picture_elsewhere && s.picture;
    draws.push_back(s);
  }
  // A hand pointing at the phone: it's Discord's mouse, as on any window.
  void vr_phone_mouse(int i, HandState& h, const XrHand& in, bool sel_down, bool alt_down, float dt) {
    HWND target = phone_window();
    if ((h.button_down && h.button_down != target) || (h.right_down && h.right_down != target)) return;
    if (sel_down || alt_down) {
      mouse_hand = i;
      raise_and_focus(target);
    }
    if (i != mouse_hand || !cursor_to(target, h.phone_hit->u, h.phone_hit->v)) return;
    if (sel_down) {
      pass->send_button(WM_LBUTTONDOWN);
      h.button_down = target;
      xr->pulse(i, 0.01f, 0.3f);
    }
    if (alt_down) {
      pass->send_button(WM_RBUTTONDOWN);
      h.right_down = target;
      xr->pulse(i, 0.01f, 0.3f);
    }
    h.scroll += in.stick_y * dt * 12.0f * WHEEL_DELTA;
    if (std::fabs(in.stick_y) < 0.15f) h.scroll = 0;
    if (std::fabs(h.scroll) >= WHEEL_DELTA / 4) {
      int step = int(h.scroll);
      pass->send_wheel(step, false);
      h.scroll -= float(step);
    }
  }

  // --- agents ---
  void open_door(const std::wstring& dir) {
    cards = std::make_unique<Cards>(device.get());
    std::vector<std::wstring> board_dirs{dir + L"\\boards"};
    for (auto& d : find_local_boards()) board_dirs.push_back(d);
    boards.init(device.get(), board_dirs);
    for (auto& d : board_dirs) logf("boards read from %s", narrow(d).c_str());
    desk.open_windows = [this] { return open_windows(); };
    desk.pin = [this](const OpenWindow& w) { return pin(w); };
    desk.unpin = [this](int i) { unpin(i); };
    desk.is_live = [this](int i) { return picture_of(room.panels[i]) != nullptr; };
    shops = std::make_unique<ShopFront>(device.get(), dir);
    shops->open_windows = [this] { return open_windows(); };
    shops->pin = [this](const OpenWindow& w) { return headless ? -1 : pin(w); };
    shops->log = [](const std::string& s) { logf("%s", s.c_str()); };
    shops->ground = [this](float x, float z, float top, float& y) {
      return !collider.empty() && collider.ground(x, z, top, 30, y);
    };
    shops->wall = [this](Vec3 a, Vec3 b, float& along) {
      Vec3 facing;
      return !collider.empty() && collider.wall_on(a, b, along, facing);
    };
    shops->refresh(now_ms());
    shops->place(map_on, map_spawn, map_spawn_yaw, renderer.has_scene() ? scene_floor : floor_here());
    gallery = std::make_unique<Gallery>(device.get(), dir, [](const std::string& s) { logf("%s", s.c_str()); });
    gallery->place(map_on, map_spawn, map_spawn_yaw, renderer.has_scene() ? scene_floor : floor_here());
    things = std::make_unique<ThingFront>(device.get(), dir);
    things->open_windows = [this] { return open_windows(); };
    things->pin = [this](const OpenWindow& w) { return headless ? -1 : pin(w); };
    things->log = [](const std::string& s) { logf("%s", s.c_str()); };
    things->ground = [this](float x, float z, float top, float depth, float& y) {
      return !collider.empty() && collider.ground(x, z, top, depth, y);
    };
    things->starters = starter_things();
    things->place(map_on, map_spawn, map_spawn_yaw, renderer.has_scene() ? scene_floor : floor_here());
    things->refresh(now_ms());
    std::string err;
    if (door.open(dir, err)) logf("agents' door open on 127.0.0.1:%d", door.port());
    else logf("agents' door didn't open: %s", err.c_str());
  }

  // Requests from agents, then their cards, notes and lines for this frame.
  void agents_frame() {
    if (radios) radios->update(tv.get());  // first: the video radio is the TV's to show
    if (tv) tv->update(hwnd);
    double now = now_ms();
    if (shops) shops->tick(now);
    if (things) things->tick(now);
    if (gallery) gallery->tick(now);
    door.serve([&](const AgentRequest& req) {
      if (req.method == "GET" && req.path == "/look") return look(req);
      if (auto r = mind.handle(req)) return *r;
      if (req.method == "GET" && req.path == "/shops" && shops) return AgentReply{200, "application/json", shops->json()};
      if (req.method == "GET" && req.path == "/things" && things) return AgentReply{200, "application/json", things->json()};
      if (auto r = boards.handle(req)) return *r;
      if (AgentReply ar; artifact_request(req, room, [&](const Link& l) { return open_web(l.url, l.title); }, ar)) {
        logf("agent %s: %s %s -> %d", req.agent.c_str(), req.path.c_str(), req.body.substr(0, 200).c_str(), ar.status);
        if (ar.status == 200) touch();
        return ar;
      }
      if (AgentReply nr; npcs.handle(req, now, milk_feet(), nr)) {
        if (nr.status == 200 && req.method == "POST") logf("agent %s: %s %s", req.agent.c_str(), req.path.c_str(), req.body.substr(0, 200).c_str());
        return nr;
      }
      AgentReply r = desk.handle(req, now);
      if (r.status == 200 && req.method == "POST") logf("agent %s: %s %s", req.agent.c_str(), req.path.c_str(), req.body.substr(0, 200).c_str());
      if (desk.changed) {
        desk.changed = false;
        touch();
      }
      return r;
    });
    desk.tick(now);

    static const uint32_t palette[] = {0xC08CFF, 0x6FD3FF, 0xFF9F6F, 0x7FE0A0, 0xFFD36F, 0xFF7FB8};
    extras.clear();
    extra_pictures.clear();
    agent_beams.clear();
    extras.reserve(desk.agents.size() + desk.notes.size());
    std::map<int, int> over;  // agents already floating over each panel
    for (auto& a : desk.agents) {
      uint32_t colour = palette[std::hash<std::string>{}(a.name) % 6];
      Panel c;
      c.exe = "agent";
      c.width = 0.32f;
      auto* pic = cards->get(widen(a.name + ", " + a.state), widen(a.says), colour, c.aspect);
      bool on_panel = a.looking_at >= 0 && a.looking_at < (int)room.panels.size();
      if (on_panel) {  // floating just over the top of what it's working on, side by side with any others there
        const Panel& t = room.panels[a.looking_at];
        int k = over[a.looking_at]++;
        c.anchor = t.anchor;
        c.distance = t.distance + 0.03f;
        c.yaw = t.yaw + (float(k) * (c.width + 0.03f) - t.width / 2 + c.width / 2) / c.distance;
        c.height = t.height + t.panel_height() / 2 + Panel::kHandleGap + c.panel_height() / 2 + 0.02f;
      } else {  // a ring above the panels' band
        c.anchor = room.camera.pos;  // round you, wherever you are
        c.yaw = a.yaw;
        c.distance = 1.9f;
        c.height = 0.62f;
      }
      extras.push_back(c);
      extra_pictures.push_back(pic);
      if (on_panel) {
        const Panel& t = room.panels[a.looking_at];
        Beam b;
        b.from = c.centre() - Vec3{0, c.panel_height() / 2, 0};
        b.to = b.from;  // a short tether down to the panel's top edge
        b.to.y = t.anchor.y + t.height + t.panel_height() / 2;
        b.width = 0.003f;
        b.behind = true;
        b.rgba[0] = float((colour >> 16) & 255) / 255, b.rgba[1] = float((colour >> 8) & 255) / 255;
        b.rgba[2] = float(colour & 255) / 255, b.rgba[3] = 0.6f;
        agent_beams.push_back(b);
      }
    }
    for (auto& n : desk.notes) {
      Panel c;
      c.exe = "note";
      c.anchor = n.anchor;
      c.yaw = n.yaw;
      c.height = n.height;
      c.distance = n.distance;
      c.width = n.width;
      auto* pic = cards->get(widen("Note from " + n.by), widen(n.text), 0xFFD36F, c.aspect);
      extras.push_back(c);
      extra_pictures.push_back(pic);
    }
    npcs.frame(now, milk_feet(), vr ? head.position : view_cam().pos, desk.agents, renderer, *cards, extras,
               extra_pictures, agent_beams);
    cards->sweep();
    boards.frame(now, desk.agents, extras, extra_pictures);
  }

  void add_extras(std::vector<PanelDraw>& draws) {
    for (size_t i = 0; i < extras.size(); ++i) {
      PanelDraw d;
      d.panel = &extras[i];
      d.picture = extra_pictures[i];
      d.bare = true;
      draws.push_back(d);
    }
    if (shops) shops->add_draws(draws);
    if (things) things->add_draws(draws);
    if (tv) tv->add_draws(draws);
    if (radios) radios->add_draws(draws);
    if (gallery) gallery->add_draws(draws);
    // The handles of the things you can carry (just the handle: their pictures are drawn above).
    gather_movables();
    for (int k = 0; k < (int)movables.size(); ++k) {
      if (movables[k].kind == Movable::Kind::Thing) continue;  // a case is carried by itself
      PanelDraw d;
      d.panel = &movables[k].panel;
      d.picture_elsewhere = true;
      d.handle_hovered = k == hover_movable || k == drag_movable ||
                         std::any_of(std::begin(hands), std::end(hands), [&](auto& h) { return h.grab_movable == k; });
      d.grabbed = k == drag_movable;
      draws.push_back(d);
    }
  }
  std::optional<ThingHit> thing_at(POINT local) {
    if (!things) return std::nullopt;
    return things->pick(renderer.ray_through(view_cam(), float(local.x), float(local.y)));
  }
  // A thing put in the world: a file you picked or dropped, in front of you on what's there. Several side by side.
  void put_things(const std::vector<std::wstring>& files) {
    if (!things) return;
    Vec3 eye = vr ? head.position : room.camera.pos;
    float yaw = room.camera.yaw;
    Vec3 right{std::cos(yaw), 0, std::sin(yaw)};
    for (size_t i = 0; i < files.size(); ++i) {
      Vec3 at = things->spot_ahead(eye + right * ((float(i) - float(files.size() - 1) / 2) * 0.4f), yaw, 1.1f);
      things->add(thing_for_file(narrow(files[i])), at, eye - at);
    }
  }
  // The first things.json: the programs Milk is making, found where they live on her PC (the first that exists
  // of each). They start on whatever is in front of the desk.
  static std::vector<Thing> starter_things() {
    struct Want {
      const char* name;
      const char* note;
      uint32_t colour;
      const char* dir;  // where it starts; empty: its own folder
      std::vector<const char*> paths;
    };
    const Want wants[] = {
        {"Prism Launcher", "Minecraft", 0x3FA34D, "",
         {"%LOCALAPPDATA%\\Programs\\PrismLauncher\\prismlauncher.exe", "C:\\Program Files\\PrismLauncher\\prismlauncher.exe"}},
        // The game itself, started on its own (rz-settings.txt sits beside it); tools\\server\\join.bat joins the
        // shared server instead, when its keeper is running.
        {"RZ Engine", "Resonance Zero", 0x8C6CFF, "E:\\RZ Engine Optimized\\out\\build\\release",
         {"E:\\RZ Engine Optimized\\out\\build\\release\\rz.exe"}},
    };
    std::vector<Thing> out;
    for (auto& w : wants) {
      for (const char* path : w.paths) {
        if (GetFileAttributesW(expand_vars(path).c_str()) == INVALID_FILE_ATTRIBUTES) continue;
        Thing t;
        t.item.name = w.name;
        t.item.note = w.note;
        t.item.run = path;
        t.item.dir = w.dir;
        t.colour = w.colour;
        t.settle = true;  // written without a place: it starts in the row in front of the desk
        out.push_back(t);
        break;
      }
    }
    return out;
  }
  void pick_thing_file() {
    wchar_t file[4096] = L"";
    OPENFILENAMEW ofn{sizeof ofn};
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = L"Programs and scripts\0*.exe;*.bat;*.cmd;*.ps1;*.py;*.js;*.lnk;*.url\0Anything\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = 4096;
    ofn.lpstrTitle = L"Put a program in the world";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_NODEREFERENCELINKS | OFN_ALLOWMULTISELECT | OFN_EXPLORER;
    if (!GetOpenFileNameW(&ofn)) return;
    // One file: its path. Several: the folder, then each name, each ending in a nul.
    std::vector<std::wstring> files;
    std::wstring first = file;
    const wchar_t* p = file + first.size() + 1;
    if (!*p) files.push_back(first);
    for (; *p; p += wcslen(p) + 1) files.push_back(first + L"\\" + p);
    put_things(files);
  }
  void drop_files(HDROP drop) {
    std::vector<std::wstring> files;
    UINT n = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
    for (UINT i = 0; i < n && i < 24; ++i) {
      wchar_t f[MAX_PATH * 4];
      if (DragQueryFileW(drop, i, f, UINT(std::size(f)))) files.push_back(f);
    }
    DragFinish(drop);
    logf("%zu files dropped on the room", files.size());
    put_things(files);
  }
  void thing_menu(int k) {
    if (!things || k < 0 || k >= (int)things->things().size()) return;
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING | MF_GRAYED, 0, widen(things->things()[k].item.name).substr(0, 60).c_str());
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, kMenuThingOpen, L"Open\tclick");
    AppendMenuW(m, MF_STRING, kMenuThingFace, L"Turn to face me");
    AppendMenuW(m, MF_STRING, kMenuThingBigger, L"Bigger");
    AppendMenuW(m, MF_STRING, kMenuThingSmaller, L"Smaller");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, kMenuThingRemove, L"Take it out of the world");
    UINT cmd = track(m);
    DestroyMenu(m);
    switch (cmd) {
      case kMenuThingOpen: things->open(k); break;
      case kMenuThingFace: things->face(k, vr ? head.position : room.camera.pos); break;
      case kMenuThingBigger: things->resize(k, 1.25f); break;
      case kMenuThingSmaller: things->resize(k, 0.8f); break;
      case kMenuThingRemove: things->remove(k); break;
      default: break;
    }
  }
  std::optional<ShopHit> shop_at(POINT local) {
    if (!shops) return std::nullopt;
    return shops->pick(renderer.ray_through(view_cam(), float(local.x), float(local.y)));
  }

  // GET /look?yaw=&pitch=&fov=&w=&h= : a PNG of the room from where you stand (degrees; defaults: where you
  // look, 70 degrees tall, 1280 x 720).
  AgentReply look(const AgentRequest& req) {
    auto q = [&](const char* k, double fallback) {
      auto it = req.query.find(k);
      return it == req.query.end() || it->second.empty() ? fallback : std::atof(it->second.c_str());
    };
    UINT w = UINT(std::clamp(q("w", 1280), 64.0, 2560.0)), h = UINT(std::clamp(q("h", 720), 64.0, 2560.0));
    Camera c = view_cam();
    c.yaw = float(q("yaw", c.yaw * 180 / kPi) * kPi / 180);
    c.pitch = std::clamp(float(q("pitch", c.pitch * 180 / kPi) * kPi / 180), -1.5f, 1.5f);
    c.fov_y = std::clamp(float(q("fov", 70) * kPi / 180), 0.2f, 2.6f);
    View v = View::of_camera(c, float(w) / float(h));
    Camera mind_look;
    if (mind.on()) {  // the mind space as you see it (yaw, pitch and fov still apply)
      Camera mc = mind.camera();  // x, y and z (metres round the globe's centre) move it there, facing the middle
      if (req.query.count("x") || req.query.count("y") || req.query.count("z")) {
        mc.pos = {float(q("x", mc.pos.x)), float(q("y", mc.pos.y)), float(q("z", mc.pos.z))};
        if (length(mc.pos) > 1e-3f) {
          Vec3 d = normalize(mc.pos * -1.0f);
          mc.yaw = std::atan2(d.x, -d.z);
          mc.pitch = std::asin(std::clamp(d.y, -1.0f, 1.0f));
        }
      }
      mc.yaw = float(q("yaw", mc.yaw * 180 / kPi) * kPi / 180);
      mc.pitch = std::clamp(float(q("pitch", mc.pitch * 180 / kPi) * kPi / 180), -1.5f, 1.5f);
      mc.fov_y = std::clamp(float(q("fov", mc.fov_y * 180 / kPi) * kPi / 180), 0.2f, 2.6f);
      v = View::of_camera(mc, float(w) / float(h));
      mind_look = mc;
    }
    if (vr) {
      v.pos = head.position;
      v.floor_y = xr->floor_y();
    }
    D3D11_TEXTURE2D_DESC td{};
    td.Width = w;
    td.Height = h;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_TYPELESS;
    td.SampleDesc.Count = 1;
    td.BindFlags = D3D11_BIND_RENDER_TARGET;
    winrt::com_ptr<ID3D11Texture2D> tex;
    winrt::com_ptr<ID3D11RenderTargetView> rtv;
    D3D11_RENDER_TARGET_VIEW_DESC rd{};
    rd.Format = DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    rd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
    if (FAILED(device->CreateTexture2D(&td, nullptr, tex.put())) ||
        FAILED(device->CreateRenderTargetView(tex.get(), &rd, rtv.put())))
      return {500, "application/json", "{\"error\": \"no picture\"}"};
    std::vector<PanelDraw> draws;
    for (auto& p : room.panels) {
      PanelDraw d;
      d.panel = &p;
      d.picture = picture_of(p);
      draws.push_back(d);
    }
    add_extras(draws);
    if (mind.on()) {  // the stars and names turned to face this view, then back to yours
      Camera keep = mind.camera();
      mind.camera() = mind_look;
      mind.frame(0, false, hwnd, renderer, *cards);
      renderer.draw_view(v, rtv.get(), w, h, mind.draws(), mind.beams());
      mind.camera() = keep;
      mind.frame(0, false, hwnd, renderer, *cards);
    }
    else renderer.draw_view(v, rtv.get(), w, h, draws, agent_beams);
    std::string png = encode_png(read_pixels(device.get(), tex.get(), w, h), w, h);
    if (png.empty()) return {500, "application/json", "{\"error\": \"couldn't encode the picture\"}"};
    return {200, "image/png", std::move(png)};
  }

  // --- the headset ---

  // The cursor onto (u, v) of a real window, for a controller. A point off every monitor (a panel can show a
  // window that is partly off screen) is brought on by sliding the window. True if the window, and no other,
  // is under the cursor there.
  bool cursor_to(HWND target, float u, float v) {
    if (!IsWindow(target) || IsIconic(target)) return false;
    POINT pt = uv_to_screen(target, u, v);
    if (!MonitorFromPoint(pt, MONITOR_DEFAULTTONULL)) {
      MONITORINFO mi{sizeof mi};
      GetMonitorInfoW(MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY), &mi);
      POINT c{(mi.rcWork.left + mi.rcWork.right) / 2, (mi.rcWork.top + mi.rcWork.bottom) / 2};
      pass->slide(target, c.x - pt.x, c.y - pt.y, false);  // remembered: it goes home when the hands leave it
      pt = c;
    }
    SetCursorPos(pt.x, pt.y);
    HWND under = WindowFromPoint(pt);
    return under && GetAncestor(under, GA_ROOT) == target;
  }

  void vr_hand(int i, const XrHand& in, float dt) {
    HandState& h = hands[i];
    bool sel_down = in.select && !h.select, sel_up = !in.select && h.select;
    bool sq_down = in.squeeze && !h.squeeze, sq_up = !in.squeeze && h.squeeze;
    bool alt_down = in.alt && !h.alt, alt_up = !in.alt && h.alt;
    h.select = in.select, h.squeeze = in.squeeze, h.alt = in.alt;

    // Buttons let go always reach the window that had them, tracked or not.
    if (sel_up && h.button_down) {
      pass->send_button(WM_LBUTTONUP);
      h.button_down = nullptr;
    }
    if (alt_up && h.right_down) {
      pass->send_button(WM_RBUTTONUP);
      h.right_down = nullptr;
    }
    if ((sq_up || (sel_up && !in.squeeze)) && h.grabbed >= 0) {
      h.grabbed = -1;
      touch();
    }
    if ((sq_up || (sel_up && !in.squeeze)) && h.grab_movable >= 0) {
      let_go_movable(h.carried);
      h.grab_movable = -1;
    }
    h.shop.reset();
    h.thing.reset();
    if (!in.tracked) {
      h.hit.reset();
      return;
    }
    Ray ray = in.ray();

    // Carrying a panel.
    if (h.grabbed >= 0 && h.grabbed < (int)room.panels.size()) {
      Panel& p = room.panels[h.grabbed];
      h.grab_dist = std::clamp(h.grab_dist * std::pow(2.0f, in.stick_y * dt), 0.4f, 8.0f);
      p.width = std::clamp(p.width * std::pow(2.0f, in.stick_x * dt), 0.15f, 8.0f);
      p.anchor = h.grab_anchor;
      p.distance = h.grab_dist;
      float yaw, height;
      Room::place_on_ray(ray, p.anchor, p.distance, yaw, height);
      p.yaw = yaw + h.grab_dyaw;
      p.height = height + h.grab_dh;
      p.pitch = 0;
      lay(h.grabbed, ray.origin);
      h.hit = room.pick(ray);
      touch();
      return;
    }

    // Carrying a thing of the city's.
    if (h.grab_movable >= 0) {
      Panel& p = h.carried.panel;
      h.grab_dist = std::clamp(h.grab_dist * std::pow(2.0f, in.stick_y * dt), 0.4f, 20.0f);
      p.anchor = h.grab_anchor;
      p.distance = h.grab_dist;
      float yaw, height;
      Room::place_on_ray(ray, p.anchor, p.distance, yaw, height);
      p.yaw = yaw + h.grab_dyaw;
      p.height = height + h.grab_dh;
      p.pitch = 0;
      lay_on(p, ray.origin);
      move_movable(h.carried);
      h.hit.reset();
      return;
    }

    h.hit = room.pick(ray);
    if (auto m = movable_handle(ray); m && (!h.hit || m->second < h.hit->t) && (sq_down || sel_down)) {
      h.carried = movables[m->first];
      Panel& p = h.carried.panel;
      p.anchor_at(head.position);
      float yaw, height;
      Room::place_on_ray(ray, p.anchor, p.distance, yaw, height);
      h.grab_movable = m->first;
      h.grab_dyaw = p.yaw - yaw;
      h.grab_dh = p.height - height;
      h.grab_anchor = p.anchor;
      h.grab_dist = p.distance;
      xr->pulse(i, 0.02f, 0.5f);
      h.hit.reset();
      return;
    }
    h.phone_hit.reset();
    if (i == 0 && alt_down && !on_live_picture(h.hit)) {  // the left hand's A, not on a window: the phone
      phone_next();
      return;
    }
    if (i != 0) {
      if (auto ph = phone_pick(ray); ph && (!h.hit || ph->t <= h.hit->t)) {
        h.phone_hit = ph;
        h.hit.reset();
        vr_phone_mouse(i, h, in, sel_down, alt_down, dt);
        return;
      }
    }
    h.thing = things ? things->pick(ray) : std::nullopt;
    if (h.thing && (!h.hit || h.thing->t < h.hit->t)) {  // a thing: the trigger opens it, the grip carries it
      h.hit.reset();
      things->hover(h.thing->thing);
      int mi = movable_of_thing(h.thing->thing);
      if (sq_down && mi >= 0) {
        h.carried = movables[mi];
        Panel& p = h.carried.panel;
        p.anchor_at(head.position);
        float yaw, height;
        Room::place_on_ray(ray, p.anchor, p.distance, yaw, height);
        h.grab_movable = mi;
        h.grab_dyaw = p.yaw - yaw;
        h.grab_dh = p.height - height;
        h.grab_anchor = p.anchor;
        h.grab_dist = p.distance;
        xr->pulse(i, 0.02f, 0.5f);
        h.thing.reset();
      } else if (sel_down) {
        things->open(h.thing->thing);
        xr->pulse(i, 0.03f, 0.6f);
      }
      return;
    }
    h.thing.reset();
    h.shop = shops ? shops->pick(ray) : std::nullopt;
    if (h.shop && (!h.hit || h.shop->t < h.hit->t)) {  // a shop's board: the trigger opens the line
      h.hit.reset();
      shops->hover(h.shop);
      if (sel_down && h.shop->row >= 0) {
        shops->open(h.shop->shop, h.shop->row);
        xr->pulse(i, 0.03f, 0.6f);
      }
      return;
    }
    h.shop.reset();
    auto grab = [&](int panel) {
      Panel& p = room.panels[panel];
      p.anchor_at(head.position);  // carried, it turns to face you where you stand
      float yaw, height;
      Room::place_on_ray(ray, p.anchor, p.distance, yaw, height);
      h.grabbed = panel;
      h.grab_dyaw = p.yaw - yaw;
      h.grab_dh = p.height - height;
      h.grab_anchor = p.anchor;
      h.grab_dist = p.distance;
      xr->pulse(i, 0.02f, 0.5f);
    };
    bool title = sel_down && on_live_picture(h.hit) && on_title_bar(win_of(room.panels[h.hit->panel]), h.hit->u, h.hit->v);
    if (h.hit && (sq_down || (sel_down && (h.hit->handle || title)))) {
      grab(h.hit->panel);
      return;
    }

    if (!h.hit && sel_down && npcs.click(ray)) {  // an NPC: its card, or (again) its task
      xr->pulse(i, 0.01f, 0.3f);
      return;
    }
    if (!h.hit && sel_down && tv && tv->click(ray)) {  // the TV's remote
      xr->pulse(i, 0.01f, 0.3f);
      return;
    }
    if (!h.hit && sel_down && radios && radios->click(ray)) {  // a radio
      xr->pulse(i, 0.01f, 0.3f);
      return;
    }

    // On a live window: this hand is its mouse.
    if (on_live_picture(h.hit) || h.button_down || h.right_down) {
      HWND target = h.button_down ? h.button_down : h.right_down ? h.right_down : win_of(room.panels[h.hit->panel]);
      float u = h.hit ? h.hit->u : 0.5f, v = h.hit ? h.hit->v : 0.5f;
      bool same = h.hit && !h.hit->handle && win_of(room.panels[h.hit->panel]) == target;
      if (sel_down || alt_down) {
        mouse_hand = i;
        raise_and_focus(target);
      }
      if (i != mouse_hand || !same) return;  // off the window it holds: the cursor stays where it was
      bool ok = cursor_to(target, u, v);
      if (!ok) return;
      if (sel_down) {
        pass->send_button(WM_LBUTTONDOWN);
        h.button_down = target;
        xr->pulse(i, 0.01f, 0.3f);
      }
      if (alt_down) {
        pass->send_button(WM_RBUTTONDOWN);
        h.right_down = target;
        xr->pulse(i, 0.01f, 0.3f);
      }
      h.scroll += in.stick_y * dt * 12.0f * WHEEL_DELTA;
      if (std::fabs(in.stick_y) < 0.15f) h.scroll = 0;
      if (std::fabs(h.scroll) >= WHEEL_DELTA / 4) {
        int step = int(h.scroll);
        pass->send_wheel(step, false);
        h.scroll -= float(step);
      }
    }
  }

  // The sticks, when their hand isn't busy: the left walks where you look, the right turns you a step a flick.
  void vr_move(const XrFrame& f) {
    auto busy = [&](int i) {
      return hands[i].grabbed >= 0 || hands[i].button_down || hands[i].right_down || on_live_picture(hands[i].hit) ||
             hands[i].phone_hit;
    };
    const XrHand& l = f.hands[0];
    if (!busy(0) && (std::fabs(l.stick_x) > 0.15f || std::fabs(l.stick_y) > 0.15f)) {
      Vec3 fwd = rotate(head.orientation, {0, 0, -1});
      fwd.y = 0;
      fwd = normalize(fwd);
      Vec3 right{-fwd.z, 0, fwd.x};
      Vec3 step = (fwd * l.stick_y + right * l.stick_x) * (1.6f * f.dt);
      if (!collider.empty()) {  // your feet walk the map's floors; the play space follows them up and down
        Vec3 feet{head.position.x, rig.pos.y + xr->floor_y(), head.position.z};
        Vec3 to = collider.walk(feet, step.x, step.z);
        rig.pos = {rig.pos.x + to.x - feet.x, to.y - xr->floor_y(), rig.pos.z + to.z - feet.z};
      } else {
        Vec3 to = head.position + step, kept = to;
        keep_in_room(kept);  // your head stays inside the walls
        rig.pos = rig.pos + step + Vec3{kept.x - to.x, 0, kept.z - to.z};
        rig.pos.y = 0;
      }
    }
    const XrHand& r = f.hands[1];
    if (!busy(1)) {
      if (snap_ready && std::fabs(r.stick_x) > 0.7f) {
        // Turn round your head, not the play space's middle: you stay where you are.
        Vec3 local = rig.to_local(Pose{{}, head.position}).position;
        rig.yaw += r.stick_x > 0 ? kPi / 6 : -kPi / 6;
        float keep_y = rig.pos.y;
        rig.pos = head.position - rotate(rig.turn(), local);
        rig.pos.y = keep_y;
        snap_ready = false;
        xr->pulse(1, 0.01f, 0.2f);
      } else if (std::fabs(r.stick_x) < 0.3f) {
        snap_ready = true;
      }
    }
    xr->set_rig(rig);
  }

  void vr_frame() {
    if (!xr->poll()) {
      logf("the headset session ended");
      running = false;
      return;
    }
    web_frame();
    update_windows();
    agents_frame();
    live_frame();
    XrFrame f;
    bool live = xr->begin(f);  // waits for the headset's next frame
    double t0 = now_ms();
    if (live) {
      head = f.head;
      Vec3 fwd = rotate(head.orientation, {0, 0, -1});
      room.camera.yaw = std::atan2(fwd.x, -fwd.z);  // so a new panel goes where you look
      room.camera.pitch = std::asin(std::clamp(fwd.y, -1.0f, 1.0f));
      room.camera.pos = {head.position.x, rig.pos.y, head.position.z};
      {
        Vec3 ahead{fwd.x, 0, fwd.z};
        ahead = length(ahead) > 1e-3f ? normalize(ahead) : Vec3{0, 0, -1};
        move_body(Vec3{head.position.x, rig.pos.y + xr->floor_y(), head.position.z} - ahead * 0.12f, room.camera.yaw,
                  f.dt, true);
      }
      phone_update(f.dt);
      if (f.hands[0].tracked) phone.place_in_hand(f.hands[0].aim, head.position);
      for (int i = 0; i < 2; ++i) vr_hand(i, f.hands[i], f.dt);
      vr_move(f);
      std::vector<HWND> keep;  // windows a hand is on or holds stay lined up; the rest go home
      for (auto& h : hands) {
        if (h.button_down) keep.push_back(h.button_down);
        if (h.right_down) keep.push_back(h.right_down);
        if (h.hit && !h.hit->handle && h.hit->panel < (int)room.panels.size())
          keep.push_back(win_of(room.panels[h.hit->panel]));
        if (h.phone_hit && phone_window()) keep.push_back(phone_window());
      }
      pass->all_home(keep);
    }
    apply_scene(xr->floor_y());

    // What each hand points at.
    std::vector<Beam> beams;
    std::vector<DotLayer> dots;
    for (int i = 0; i < 2 && live; ++i) {
      if (!f.hands[i].tracked) continue;
      Ray ray = f.hands[i].ray();
      Beam b;
      b.from = ray.origin;
      auto& hit = hands[i].hit;
      auto& on_phone = hands[i].phone_hit;
      auto& shop = hands[i].shop;
      auto& thing = hands[i].thing;
      b.to = ray.origin + ray.dir * (hit ? hit->t : on_phone ? on_phone->t : thing ? thing->t : shop ? shop->t : 2.0f);
      if (!hit && !on_phone && !shop && !thing) b.rgba[3] = 0.35f;
      beams.push_back(b);
      if (on_phone) dots.push_back({b.to - phone.screen().forward() * 0.002f, phone.screen().yaw});
      if (hit && !hit->handle) {
        const Panel& p = room.panels[hit->panel];
        dots.push_back({b.to + p.out() * 0.002f, p.yaw});
      }
    }

    // Live windows go to the compositor as quad layers, the nearest first while it has room.
    std::vector<int> order;
    for (int i = 0; i < (int)room.panels.size(); ++i)
      if (picture_of(room.panels[i])) order.push_back(i);
    std::sort(order.begin(), order.end(), [&](int a, int b) {
      return length(room.panels[a].centre() - head.position) < length(room.panels[b].centre() - head.position);
    });
    size_t budget = xr->max_layers() > 1 + dots.size() ? xr->max_layers() - 1 - dots.size() : 0;
    // The phone's screen first: it's the nearest thing there is.
    bool phone_layer = live && phone_window() && budget > 0;
    if (phone_layer) --budget;
    if (order.size() > budget) order.resize(budget);
    std::vector<PanelLayer> layers;
    if (phone_layer)
      layers.push_back({uint64_t(uintptr_t(phone_window())) | (1ull << 63), &phone.screen(), phone_screen->picture(),
                        phone_screen->width(), phone_screen->height(), phone_screen->fresh()});
    std::vector<bool> layered(room.panels.size(), false);
    for (int i : order) {
      const Panel& p = room.panels[i];
      auto& cap = *captures[p.window];
      layers.push_back({p.window, &p, cap.srv(true), cap.width(), cap.height(), fresh.count(p.window) > 0});
      layered[i] = true;
    }

    std::vector<PanelDraw> eyes, mirror;
    for (int i = 0; i < (int)room.panels.size(); ++i) {
      PanelDraw d;
      d.panel = &room.panels[i];
      d.picture = picture_of(room.panels[i]);
      for (auto& h : hands) {
        if (h.hit && h.hit->panel == i) (h.hit->handle ? d.handle_hovered : d.hovered) = true;
        if (h.grabbed == i) d.grabbed = true;
      }
      mirror.push_back(d);
      d.picture_elsewhere = layered[i];
      eyes.push_back(d);
    }
    add_extras(mirror);
    add_extras(eyes);
    bool phone_pointed = hands[0].phone_hit || hands[1].phone_hit;
    add_phone(mirror, phone_pointed, false);
    add_phone(eyes, phone_pointed, phone_layer);
    beams.insert(beams.end(), agent_beams.begin(), agent_beams.end());
    if (live) xr->end(f, eyes, beams, layers, dots);

    // The mirror: your view, a little wider, on the monitor.
    if (visible && renderer.width()) {
      float aspect = float(renderer.width()) / float(renderer.height());
      Camera level = room.camera;  // where you look, without the head's roll, so the monitor's horizon stays level
      level.fov_y = 2 * std::atan(0.7f);
      View v = View::of_camera(level, aspect);
      v.pos = head.position;
      v.floor_y = xr->floor_y();
      renderer.draw_window(v, mirror, beams);
      renderer.present(0);
    }
    double cpu = now_ms() - t0;
    if (!live) Sleep(10);
    if (dirty && now_ms() - dirty_at > 800) save();

    if (live) {
      ++vr_frames;
      vr_cpu_ms += cpu;
      if (!f.should_render) ++vr_dropped;
    }
    if (now_ms() - vr_stat_at > 5000) {
      double secs = (now_ms() - vr_stat_at) / 1000.0;
      if (vr_stat_at > 0)
      {
        Vec3 hf = rotate(head.orientation, {0, 0, -1}), hu = rotate(head.orientation, {0, 1, 0});
        logf("vr: %.1f frames/s, %.2f ms CPU each, %d not shown, %zu window layers, floor %.2f m; head at "
             "(%.2f %.2f %.2f) looking (%.2f %.2f %.2f) up (%.2f %.2f %.2f)",
             vr_frames / secs, vr_frames ? vr_cpu_ms / vr_frames : 0.0, vr_dropped, layers.size(), xr->floor_y(),
             head.position.x, head.position.y, head.position.z, hf.x, hf.y, hf.z, hu.x, hu.y, hu.z);
      }
      vr_stat_at = now_ms();
      vr_frames = vr_dropped = 0;
      vr_cpu_ms = 0;
    }
  }

  // --- the frame ---
  void frame() {
    if (vr) return vr_frame();
    if (mind.on()) return mind_frame();
    if (headless) {  // only agents' requests and their pictures
      move_body(milk_feet(), room.camera.yaw, 1 / 60.f, !third_person, room.camera.pos);
      web_frame();
      update_windows();
      agents_frame();
      if (!gallery_pictures.empty()) gallery_check();
      if (now_ms() > quit_at) running = false;
      Sleep(15);
      return;
    }
    double t_now = now_ms();
    float dt = last_frame_ms > 0 ? float(std::min(100.0, t_now - last_frame_ms) / 1000.0) : 0.0f;
    last_frame_ms = t_now;
    move_body(milk_feet(), room.camera.yaw, dt, !third_person, room.camera.pos);
    watch_look();
    watched.poll(now_ms());
    if (layout_waiting) layout_changed();
    if (walk_to && !mover_on()) {  // gliding to a spot on the floor
      Vec3 d = *walk_to - room.camera.pos;
      d.y = 0;
      float left = length(d);
      if (left < 0.02f) {
        walk_to.reset();
      } else {
        // As a walk (along the floor, round nothing: a wall stops it), quick at first, slowing as it arrives.
        float go = std::min(left, std::max(0.4f, left * 5.0f) * dt);
        Vec3 before = room.camera.pos;
        float yaw = room.camera.yaw;
        room.camera.yaw = std::atan2(d.x, -d.z);
        walk_by(go, 0, true);
        room.camera.yaw = yaw;
        if (length(room.camera.pos - before) < go * 0.25f) walk_to.reset();  // something in the way
      }
    }
    // The keys, while the room has them (click empty space): WASD or the arrows walk; left and right, or Q and
    // E, turn; Shift hurries; Space jumps. On a map, RZ's own movement has them (mover_frame): Shift runs, C or
    // Ctrl ducks (and slides, going fast), and in mouselook the mouse buttons are your hands.
    if (visible && GetForegroundWindow() == hwnd && !spawn_open) {
      auto key = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };
      float ahead = float(key('W') || key(VK_UP)) - float(key('S') || key(VK_DOWN));
      float side = float(key('D')) - float(key('A'));
      float turn = float(key(VK_RIGHT) || key('E')) - float(key(VK_LEFT) || key('Q'));
      bool v = key('V');
      if (v && !v_was_down) {  // V: see yourself from behind, and back
        third_person = !third_person;
        touch();
      }
      v_was_down = v;
      bool p = key('P');
      if (p && !p_was_down) phone_next();
      p_was_down = p;
      if (home_pressed()) return toggle_mind();
      float speed = key(VK_SHIFT) ? 4.5f : 1.8f;
      if ((ahead != 0 || side != 0) && !mover_on()) walk_by(ahead * speed * dt, side * speed * dt);
      bool space = key(VK_SPACE);
      if (space && !space_was_down && falling.on_ground && !mover_on()) {  // Space: jump (as RZ does: about 1.1 m)
        falling.vy = Collider::Fall::kJump, falling.on_ground = false;
        walk_to.reset();
        touch();
      }
      space_was_down = space;
      if (turn != 0) {
        room.camera.yaw += turn * 1.9f * dt;
        touch();
      }
    }
    if (mover_on()) mover_frame(dt);
    else fall_frame(dt);
    mouselook_frame();
    web_frame();
    update_windows();
    agents_frame();
    live_frame();
    phone_update(dt);
    phone.place_flat(view_cam(), renderer.height() ? float(renderer.width()) / float(renderer.height()) : 16.0f / 9.0f);
    POINT local;
    hover.reset();
    bool on_phone = false;
    if (visible && drag == Drag::None && cursor_in_room(local)) {
      Ray r = renderer.ray_through(view_cam(), float(local.x), float(local.y));
      on_phone = phone_pick(r).has_value();
      if (!on_phone) {
        hover = pick_at(local);
        if (auto s = shop_at(mouselook ? middle() : local); s && (!hover || s->t < hover->t)) {
          hover.reset();
          if (shops) shops->hover(s);
        }
        if (auto th = thing_at(mouselook ? middle() : local); th && (!hover || th->t < hover->t)) {
          hover.reset();
          things->hover(th->thing);
        }
      }
      npcs.hover(hover || on_phone ? nullptr : &r);
      hover_movable = -1;
      if (!on_phone)
        if (auto m = movable_handle(r); m && (!hover || m->second < hover->t)) hover_movable = m->first, hover.reset();
      if (tv) tv->hover(hover || on_phone || hover_movable >= 0 ? nullptr : &r);
      if (radios) radios->hover(hover || on_phone || hover_movable >= 0 ? nullptr : &r);
    } else {
      npcs.hover(nullptr);
      hover_movable = -1;
      if (tv) tv->hover(nullptr);
      if (radios) radios->hover(nullptr);
    }
    if (!on_live_picture(hover) && !on_phone && pass->target() && GetCapture() == nullptr && !(GetAsyncKeyState(VK_LBUTTON) & 0x8000))
      pass->close();  // the pointer has left the picture: the room takes the mouse back

    std::vector<PanelDraw> draws;
    for (int i = 0; i < (int)room.panels.size(); ++i) {
      PanelDraw d;
      d.panel = &room.panels[i];
      d.picture = picture_of(room.panels[i]);
      d.hovered = hover && hover->panel == i && !hover->handle;
      d.handle_hovered = hover && hover->panel == i && hover->handle;
      d.grabbed = drag == Drag::Move && drag_panel == i;
      draws.push_back(d);
    }
    add_phone(draws, on_phone, false);
    if (spawn_open) {  // over everything, square to your eyes
      if (!spawn_view) spawn_view = std::make_unique<SpawnView>(device.get());
      spawn_board = spawn_panel(view_cam(), renderer.height() ? float(renderer.width()) / float(renderer.height()) : 16.f / 9.f);
      POINT at;
      if (drag == Drag::None && cursor_in_room(at)) spawn_hover = spawn_hit(at);
      PanelDraw d;
      d.panel = &spawn_board;
      d.picture = spawn_view->picture(spawn, spawn_tiles, spawn_hover);
      d.bare = true;
      d.on_top = true;
      draws.push_back(d);
    }
    if (gallery_open()) {  // the gallery's browser, the same way
      gallery_board = spawn_panel(view_cam(), renderer.height() ? float(renderer.width()) / float(renderer.height()) : 16.f / 9.f);
      gallery_board.aspect = float(GalleryBrowser::kH) / float(GalleryBrowser::kW);
      POINT at;
      if (drag == Drag::None && cursor_in_room(at)) gallery_hover = gallery_hit(at);
      PanelDraw d;
      d.panel = &gallery_board;
      d.picture = gallery->picture(gallery_hover);
      d.bare = true;
      d.on_top = true;
      draws.push_back(d);
    }
    if (visible) {
      add_extras(draws);
      renderer.draw(view_cam(), draws, agent_beams);
      renderer.present();
    } else {
      Sleep(16);
    }
    if (dirty && now_ms() - dirty_at > 800) save();
  }

  // --- your body ---
  // RZ Engine's folder: FI_RZ_ROOT, or the first line of %APPDATA%\FullImmersion\rz_root.txt, or where Milk keeps it.
  std::wstring rz_root() const {
    std::vector<std::wstring> tries;
    wchar_t env[MAX_PATH];
    if (DWORD n = GetEnvironmentVariableW(L"FI_RZ_ROOT", env, MAX_PATH); n > 0 && n < MAX_PATH) tries.push_back(env);
    {
      std::wifstream f(data_dir() + L"\\rz_root.txt");
      std::wstring line;
      if (f && std::getline(f, line) && !line.empty()) tries.push_back(line);
    }
    tries.push_back(L"E:\\RZ Engine Optimized");
    tries.push_back(L"E:\\RZ-Engine-Optimized");
    std::wstring root = asset_dir.empty() ? L"" : asset_dir.substr(0, asset_dir.find_last_of(L"\\/"));
    if (!root.empty()) tries.push_back(root + L"\\rz");  // (a copy of its avatars\ and textures\ beside the assets)
    for (auto& t : tries) {
      std::wstring d = t;
      while (!d.empty() && (d.back() == L'\\' || d.back() == L'/')) d.pop_back();
      if (GetFileAttributesW((d + L"\\avatars").c_str()) != INVALID_FILE_ATTRIBUTES) return d;
    }
    return L"";
  }
  // Everyone's looks: yours (milk.txt) and each AI's (<name>.txt), in RZ's settings' words.
  static std::wstring looks_dir() { return data_dir() + L"\\looks"; }
  // RZ's newest saved settings (your look there), if any: where yours starts from the first time.
  std::wstring rz_settings(const std::wstring& rz) const {
    std::wstring best;
    FILETIME newest{};
    for (const wchar_t* sub : {L"\\out\\build\\release", L"\\out\\build\\debug", L"\\build\\Release", L"\\build\\Debug", L""}) {
      std::wstring p = rz + sub + L"\\rz-settings.txt";
      WIN32_FILE_ATTRIBUTE_DATA a;
      if (rz.empty() || !GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &a)) continue;
      if (best.empty() || CompareFileTime(&a.ftLastWriteTime, &newest) > 0) best = p, newest = a.ftLastWriteTime;
    }
    return best;
  }
  // An RZ avatar's folder (its own, or RZ's local\avatars, where your own avatars live).
  static std::string avatar_dir(const std::wstring& rz, const std::string& model) {
    std::string dir = narrow(rz) + "\\avatars\\" + model + "\\";
    std::string local = narrow(rz) + "\\local\\avatars\\" + model + "\\";
    if (GetFileAttributesA((dir + "avatar.txt").c_str()) == INVALID_FILE_ATTRIBUTES &&
        GetFileAttributesA((local + "avatar.txt").c_str()) != INVALID_FILE_ATTRIBUTES)
      return local;
    return dir;
  }
  FILETIME written(const std::wstring& p) const {
    WIN32_FILE_ATTRIBUTE_DATA a{};
    GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &a);
    return a.ftLastWriteTime;
  }

  void load_body() {
    std::wstring rz = rz_root();
    if (rz.empty()) {
      logf("body: RZ Engine's folder not found (set FI_RZ_ROOT, or put its path in %%APPDATA%%\\FullImmersion\\rz_root.txt)");
      return;
    }
    // Yours is the RZ core (Milk, 2026-11-30: "i wanted RZCore. with all the hairs and whatnot"), kept in
    // looks\milk.txt; the first time, your RZ look if it's the core's, else one rolled.
    CreateDirectoryW(looks_dir().c_str(), nullptr);
    look_file = looks_dir() + L"\\milk.txt";
    my_look = SophontLook{};
    bool have = read_rz_look(narrow(look_file), &my_look) && !my_look.choices.empty();
    if (!have && GetFileAttributesW(look_file.c_str()) == INVALID_FILE_ATTRIBUTES) {
      SophontLook rz_look;
      std::wstring rs = rz_settings(rz);
      if (!rs.empty() && read_rz_look(narrow(rs), &rz_look) && rz_look.model == "rzcore") my_look = rz_look;
    }
    if (my_look.model.empty()) my_look.model = "rzcore";
    my_look.avatar_dir = avatar_dir(rz, my_look.model);
    double t0 = now_ms();
    std::string err;
    Sophont s;
    bool loaded;
    {
      std::lock_guard<std::mutex> rz_held(NpcLooks::rz_lock());  // the NPCs' looks load on a thread
      loaded = s.load(my_look, err, uint32_t(GetTickCount64()));
    }
    if (!loaded) {
      logf("body: %s (%s)", err.c_str(), my_look.avatar_dir.c_str());
      return;
    }
    if (!have) write_rz_look(narrow(look_file), my_look);  // a new look, rolled: kept, so it's you every time
    look_written = written(look_file);
    body = std::move(s);
    mover.set_height(my_look.height);
    std::vector<Renderer::BodyRange> ranges;
    for (auto& b : body.batches()) {
      Renderer::BodyRange r;
      r.first = b.first, r.count = b.count;
      for (int k = 0; k < 3; ++k) r.rgb[k] = b.rgba[k];
      if (b.glow) r.shade = Shade::Glow, r.strength = 2.0f;
      else if (b.rgba[3] < 0.99f) r.shade = Shade::Add, r.strength = b.rgba[3];  // glass: a sheen
      r.pattern = b.pattern, r.pattern_size = b.pattern_size;
      r.image = b.image, r.image_file = b.image_file;
      ranges.push_back(r);
    }
    renderer.set_body(0, &body.indices(), ranges, body.vertex_count());
    logf("body: %s, %zu choices from %s; %zu vertices, %zu triangles; read in %.0f ms", my_look.model.c_str(),
         my_look.choices.size(), narrow(look_file).c_str(), body.vertex_count(), body.indices().size() / 3, now_ms() - t0);
  }
  // The Customise window, pinned in the room where you are (or brought forward).
  void open_customise() {
    if (!body.loaded()) {
      logf("customise: no body to customise");
      return;
    }
    bool was_open = customise.hwnd() != nullptr;
    HWND w = customise.open(looks_dir(), L"milk", body.choices(), [this](const std::wstring& who) { look_saved(who); });
    if (!w || was_open || headless) return;
    pin({(uint64_t)(uintptr_t)w, "FullImmersion.exe", "Customise your look"});
  }
  // A look saved in the Customise window: yours worn now; an AI's rolled if it has nothing yet.
  void look_saved(const std::wstring& who) {
    if (who == L"milk") {
      load_body();
    } else {
      std::wstring rz = rz_root();
      SophontLook l;
      std::string file = narrow(looks_dir() + L"\\" + who + L".txt");
      read_rz_look(file, &l);
      if (l.choices.empty() && !rz.empty()) {
        l.avatar_dir = avatar_dir(rz, l.model.empty() ? "rzcore" : l.model);
        Sophont s;
        std::string err;
        std::lock_guard<std::mutex> rz_held(NpcLooks::rz_lock());
        if (s.load(l, err, uint32_t(GetTickCount64()))) write_rz_look(file, l);
      }
      logf("customise: %s's look saved", narrow(who).c_str());
    }
    customise.refresh();
  }
  // Your look's file saved again (the Customise window, or by hand): worn again. Every two seconds.
  void watch_look() {
    if (look_file.empty() || now_ms() - look_checked < 2000) return;
    look_checked = now_ms();
    FILETIME w = written(look_file);
    if (CompareFileTime(&w, &look_written) == 0) return;
    logf("body: your look changed; wearing it");
    load_body();
  }
  // The city's NPCs (Claude's tasks) wear the simple body (assets\body\body.fibody), posed ahead of time.
  void load_crowd() {
    std::wstring root = asset_dir.empty() ? L"" : asset_dir.substr(0, asset_dir.find_last_of(L"\\/"));
    std::ifstream f(root + L"\\body\\body.fibody", std::ios::binary);
    if (!f) {
      logf("no NPC body (assets\\body\\body.fibody): make one with tools\\vrm_to_fibody.py");
      return;
    }
    std::string bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    BodyModel m;
    std::string err;
    if (!m.read(bytes, err)) {
      logf("NPC body: %s", err.c_str());
      return;
    }
    if (!npcs.load(m, renderer)) logf("NPC body: nothing to pose");
    npcs.set_looks(looks_dir(), rz_root());  // Claude, TFC and the Switchboard's crew wear their own
  }
  // Live editing: the files the room is made from, read again when they change (shops, boards and your look
  // watch their own). The map and its textures: the scene built again; the steps; the NPCs' body; layout.json.
  void watch_files() {
    watched.add(layout_path, [this] { layout_changed(); });
    if (asset_dir.empty()) return;
    std::wstring root = asset_dir.substr(0, asset_dir.find_last_of(L"\\/"));
    auto rebuild = [this] {
      logf("live: the scene's files changed; building it again");
      scene_floor = 1e9f;
      apply_scene(floor_here());
    };
    watched.add(asset_dir + L"\\map\\*", rebuild);
    watched.add(asset_dir + L"\\*.png", rebuild);
    watched.add(root + L"\\sounds\\steps\\*.wav", [this] {
      for (auto& k : steps_of) k.clear();
      load_steps();
    });
    watched.add(root + L"\\body\\body.fibody", [this] { load_crowd(); });
  }
  void load_steps() {
    std::wstring root = asset_dir.empty() ? L"" : asset_dir.substr(0, asset_dir.find_last_of(L"\\/"));
    const char* kinds[7] = {"concrete", "metal", "wood", "glass", "soft", "soft", "stone"};
    int loaded = 0;
    for (int k = 0; k < 7; ++k)
      for (int n = 1; n <= 5; ++n) {
        std::ifstream w(root + L"\\sounds\\steps\\" + widen(kinds[k]) + L"-step-" + std::to_wstring(n) + L".wav",
                        std::ios::binary);
        if (!w) continue;
        steps_of[k].emplace_back((std::istreambuf_iterator<char>(w)), std::istreambuf_iterator<char>());
        soften(steps_of[k].back(), 0.3f);
        ++loaded;
      }
    logf("footsteps: %d sounds", loaded);
  }
  // Pose it where you stand, facing as you do; a footstep for each foot that lands. `eye`: where you see from, in
  // first person (the body's own eyes put there, its head away).
  void move_body(Vec3 feet, float yaw, float dt, bool first_person, std::optional<Vec3> eye = std::nullopt) {
    if (!body.loaded()) return;
    Vec3 moved = have_feet ? feet - last_feet : Vec3{};
    if (length(moved) > 2) moved = {};  // a jump (back to the desk): not a walk
    last_feet = feet, have_feet = true;
    if (dt > 0) body_vel = body_vel + (moved * (1 / dt) - body_vel) * std::min(1.0f, dt * 12);
    body_speed = length(Vec3{body_vel.x, 0, body_vel.z});
    SophontMotion p;
    p.feet = feet;
    p.yaw = yaw;
    p.vel = body_vel;
    p.look_pitch = room.camera.pitch;
    p.run = std::clamp((body_speed - 2.2f) / 1.5f, 0.0f, 1.0f);
    p.first_person = first_person;
    p.on_ground = mover_on() ? mover.on_ground() : falling.on_ground;
    p.ducked = mover_on() && mover.ducked();
    p.dt = dt > 0 ? dt : 1 / 60.f;
    if (!collider.empty())
      p.ground = [this](float x, float z, float y) {
        float g = y;
        return collider.ground(x, z, y + 0.5f, 1.5f, g) ? g : y;
      };
    body.update(p);
    if (first_person && eye) body.see_from(*eye, room.camera.pitch);
    renderer.update_body(0, body.vertices());
    renderer.show_body(0, true);
    if (body.footsteps() > 0) play_step(feet);
  }
  void play_step(Vec3 feet) {
    if (headless) return;
    StepKind k = collider.empty() ? StepKind::Concrete : collider.floor_kind(feet.x, feet.z, feet.y + 0.5f, 1.5f);
    auto& set = steps_of[int(k)].empty() ? steps_of[0] : steps_of[int(k)];
    if (!set.empty()) PlaySoundA(set[step_turn++ % set.size()].data(), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
  }
  // Where the picture is seen from: your eyes, or a little behind and above you.
  // A WAV's samples scaled down (PlaySound has no volume of its own). 8- and 16-bit PCM; others are left be.
  static void soften(std::string& wav, float gain) {
    if (wav.size() < 12 || wav.compare(0, 4, "RIFF") || wav.compare(8, 4, "WAVE")) return;
    int bits = 0;
    for (size_t at = 12; at + 8 <= wav.size();) {
      uint32_t n;
      memcpy(&n, &wav[at + 4], 4);
      size_t body = at + 8, end = std::min(wav.size(), body + size_t(n));
      if (!wav.compare(at, 4, "fmt ") && n >= 16) {
        uint16_t fmt, b;
        memcpy(&fmt, &wav[body], 2);
        memcpy(&b, &wav[body + 14], 2);
        bits = fmt == 1 ? b : 0;
      } else if (!wav.compare(at, 4, "data")) {
        if (bits == 16)
          for (size_t i = body; i + 2 <= end; i += 2) {
            int16_t v;
            memcpy(&v, &wav[i], 2);
            v = int16_t(float(v) * gain);
            memcpy(&wav[i], &v, 2);
          }
        else if (bits == 8)
          for (size_t i = body; i < end; ++i)
            wav[i] = char(uint8_t(128 + (float(uint8_t(wav[i])) - 128) * gain));
        return;
      }
      at = body + n + (n & 1);
    }
  }

  // --- the mind space ---
  bool home_pressed() {
    bool down = (GetAsyncKeyState(VK_HOME) & 0x8000) != 0;
    bool press = down && !home_was_down;
    home_was_down = down;
    return press;
  }
  void toggle_mind() {
    if (vr) {
      logf("mind space: on the monitor only, for now");
      return;
    }
    if (!mind.on()) {
      pass->close();
      pass->all_home();
      if (drag != Drag::None) ReleaseCapture();
      drag = Drag::None;
      drag_panel = -1;
      walk_to.reset();
      mind.enter(renderer);
      logf("mind space");
    } else {
      mind.leave(renderer);
      renderer.set_scene(scene.indices.empty() ? nullptr : &scene, asset_dir);  // the city again, as it was
      logf("mind space left");
    }
    last_frame_ms = 0;
  }
  void mind_frame() {
    double t_now = now_ms();
    float dt = last_frame_ms > 0 ? float(std::min(100.0, t_now - last_frame_ms) / 1000.0) : 0.0f;
    last_frame_ms = t_now;
    bool keys = !headless && visible && GetForegroundWindow() == hwnd;
    if (keys && home_pressed()) return toggle_mind();
    if (!keys) home_was_down = false;
    mouselook_frame();
    update_windows();
    agents_frame();
    if (!headless) live_frame();
    mind.frame(dt, keys, hwnd, renderer, *cards);
    if (mind.wants_leave()) return toggle_mind();
    if (headless) {
      if (now_ms() > quit_at) running = false;
      Sleep(15);
      return;
    }
    if (visible && renderer.width()) {
      renderer.draw_window(mind.view(float(renderer.width()) / float(renderer.height())), mind.draws(), mind.beams());
      renderer.present();
    } else {
      Sleep(16);
    }
    if (dirty && now_ms() - dirty_at > 800) save();
  }

  Camera view_cam() const {
    Camera c = room.camera;
    if (!third_person || vr) return c;
    Vec3 back{-std::sin(c.yaw), 0, std::cos(c.yaw)};
    float up = 0.35f * std::min(1.0f, follow / 2.4f) + std::max(0.0f, follow - 2.4f) * 0.15f;
    Vec3 want = c.pos + back * follow + Vec3{0, up, 0};
    // Not through a wall: as far back as there's room.
    if (!collider.empty() && collider.blocked({c.pos.x, c.pos.y, c.pos.z}, want, 0.3f)) {
      for (float d = follow - 0.2f; d > 0.4f; d -= 0.2f) {
        Vec3 w = c.pos + back * d + Vec3{0, up * d / follow, 0};
        if (!collider.blocked(c.pos, w, 0.3f)) {
          want = w;
          break;
        }
        want = c.pos + back * 0.4f;
      }
    }
    c.pos = want;
    c.pitch -= 0.12f;
    return c;
  }

  // Num- locks the cursor (hidden, held in the middle; the mouse looks round, a dot shows where you aim) or
  // gives it back. Leaving the room for another window gives it back too.
  void set_mouselook(bool on) {
    if (vr || on == mouselook) return;
    mouselook = on;
    renderer.show_crosshair(on);
    if (on) {
      pass->close();
      drag = Drag::None;
      drag_panel = -1;
      ReleaseCapture();
      take_keys();
      RECT r;
      GetWindowRect(hwnd, &r);
      ClipCursor(&r);
      SetCursorPos((r.left + r.right) / 2, (r.top + r.bottom) / 2);
      SetCursor(nullptr);
    } else {
      ClipCursor(nullptr);
      SetCursor(LoadCursorW(nullptr, IDC_ARROW));
    }
    logf(on ? "mouselook on" : "mouselook off");
    touch();
  }
  POINT middle() const { return {LONG(renderer.width() / 2), LONG(renderer.height() / 2)}; }
  void mouselook_frame() {
    if (!mouselook) return;
    if (!visible || GetForegroundWindow() != hwnd) return set_mouselook(false);
    POINT c, m = middle();
    GetCursorPos(&c);
    ClientToScreen(hwnd, &m);
    LONG dx = c.x - m.x, dy = c.y - m.y;
    if (dx || dy) {
      Camera& cam = mind.on() ? mind.camera() : room.camera;
      cam.yaw += float(dx) * 0.0025f;
      cam.pitch = std::clamp(cam.pitch - float(dy) * 0.0025f, mind.on() ? -1.5f : -1.45f, 1.45f);
      SetCursorPos(m.x, m.y);
      touch();
    }
  }

  void zoom(float steps) {
    if (vr) return;
    if (!third_person) {
      if (steps < 0) third_person = true, follow = 0.9f;
    } else {
      follow *= std::pow(0.82f, steps);
      if (follow < 0.7f) third_person = false;
      follow = std::clamp(follow, 0.7f, 8.0f);
    }
    touch();
  }

  void take_keys() {  // a click on the room's empty space: the keyboard comes to it, for walking
    if (GetForegroundWindow() != hwnd) SetForegroundWindow(hwnd);
    SetFocus(hwnd);
  }
};

App* g_app = nullptr;

LRESULT CALLBACK wndproc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
  App* app = g_app;
  switch (msg) {
    case WM_MOUSEACTIVATE:
      if (app && app->vr) break;
      return MA_NOACTIVATE;  // clicking the room never takes the keyboard from your window
    case WM_MOUSEMOVE: case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_LBUTTONDBLCLK:
    case WM_RBUTTONDOWN: case WM_RBUTTONUP: case WM_RBUTTONDBLCLK:
    case WM_MBUTTONDOWN: case WM_MBUTTONUP: case WM_MBUTTONDBLCLK:
    case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL:
      if (app && app->vr) {
        if (msg == WM_RBUTTONUP) app->room_menu();
        return 0;
      }
      if (app && app->pass) app->on_mouse(msg, wp, lp);
      return 0;
    case WM_CHAR:
      if (app) app->on_char(wchar_t(wp));
      return 0;
    case WM_DROPFILES:  // files dropped on the room: each a thing in front of you
      if (app) app->drop_files((HDROP)wp);
      else DragFinish((HDROP)wp);
      return 0;
    case WM_HOTKEY:
      if (app && wp == kHotkeyToggle) app->toggle();
      if (app && wp == kHotkeyQuit) app->running = false;
      if (app && wp == kHotkeyLive) app->set_live_mode(next_mode(app->live_mode));
      if (app && wp == kHotkeyLook && app->visible) app->set_mouselook(!app->mouselook);
      if (app && wp == kHotkeyPhone && app->visible) app->phone_next();
      if (app && wp == kHotkeyMind && !app->vr) {  // Ctrl+Alt+Home: from anywhere, into the mind space and out
        if (!app->visible) {
          app->toggle();
          if (!app->mind.on()) app->toggle_mind();
        } else {
          app->toggle_mind();
        }
        app->take_keys();
      }
      return 0;
    case WM_SETCURSOR:
      if (app && app->mouselook && LOWORD(lp) == HTCLIENT) {
        SetCursor(nullptr);
        return TRUE;
      }
      break;
    case WM_SIZE:
      if (app) app->renderer.resize(LOWORD(lp), HIWORD(lp));
      return 0;
    case WM_CLOSE:
      if (app) app->running = false;
      return 0;
    case WM_DESTROY:
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProcW(h, msg, wp, lp);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
  if (swap::start_copy()) return 0;  // it runs from a copy, so the build's exe can be rebuilt (live editing)
  swap::wait_for_previous();         // the run this one replaces, after a rebuild
  make_dpi_aware();
  winrt::init_apartment(winrt::apartment_type::multi_threaded);
  App app;
  g_app = &app;
  std::wstring dir = data_dir();
  app.layout_path = dir + L"\\layout.json";
  bool headless_run = false, capture_check_run = false;
  app.npcs.set_dir(dir);
  app.npcs.log = [](const char* line) { logf("%s", line); };
  {
    int n = 0;
    LPWSTR* a = CommandLineToArgvW(GetCommandLineW(), &n);
    for (int i = 1; i < n; ++i) {
      headless_run |= std::wstring_view(a[i]) == L"--headless";
      capture_check_run |= std::wstring_view(a[i]) == L"--capture-check";
    }
    LocalFree(a);
  }
  // A headless look round beside your own copy keeps its own log, and gives your agents' door back when it ends.
  // So does --capture-check: a running copy holds log.txt shut to other writers, and the check would say nothing.
  g_log = _wfsopen((dir + (capture_check_run ? L"\\log_capture_check.txt"
                           : headless_run    ? L"\\log_headless.txt"
                                             : L"\\log.txt")).c_str(),
                   L"a", _SH_DENYWR);
  // Another headless run holds that log: this one keeps its own, named for its process.
  if (!g_log && headless_run)
    g_log = _wfsopen((dir + L"\\log_headless_" + std::to_wstring(GetCurrentProcessId()) + L".txt").c_str(), L"a",
                     _SH_DENYWR);
  std::string door_before;
  if (headless_run) {
    std::ifstream d(dir + L"\\agent_door.json", std::ios::binary);
    if (d) door_before.assign((std::istreambuf_iterator<char>(d)), std::istreambuf_iterator<char>());
  }
  logf("--- FullImmersion starting");
  {  // --capture-check: what Windows says about screen capture, into the log, and quit (nothing is shown)
    int n = 0;
    LPWSTR* a = CommandLineToArgvW(GetCommandLineW(), &n);
    bool check = false;
    for (int i = 1; i < n; ++i) check |= std::wstring_view(a[i]) == L"--capture-check";
    LocalFree(a);
    if (check) {
      CaptureWatch w;
      for (const CaptureUse& u : w.read_all())
        logf("capture record: %s started %llu stopped %llu%s", u.key.c_str(), (unsigned long long)u.started,
             (unsigned long long)u.stopped,
             u.capturing() ? " (capturing)" : u.stopped < u.started && !u.running ? " (never stopped, not running)" : "");
      std::string who;
      for (auto& n2 : w.poll(now_ms())) who += (who.empty() ? "" : ", ") + n2;
      logf("capturing now: %s", who.empty() ? "nobody" : who.c_str());
      logf("--- FullImmersion closed");
      if (g_log) fclose(g_log);
      return 0;
    }
  }
  bool start_in_mind = false;
  bool start_radios[kRadioCount] = {false, false};
  int argc = 0;
  LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  for (int i = 1; i < argc; ++i) {
    std::wstring_view a = argv[i];
    if (a == L"--vr") app.vr = true;
    // --headless [seconds]: the room unseen, for agents' pictures only; no hotkeys, no windows captured,
    // nothing saved, and it quits by itself (after 120 s unless told).
    else if (a == L"--headless") {
      app.headless = true;
      double secs = 120;
      if (i + 1 < argc && std::iswdigit(argv[i + 1][0])) secs = _wtof(argv[++i]);
      app.quit_at = now_ms() + secs * 1000;
    } else if (a == L"--spawn-pictures" && i + 1 < argc) {  // each page of the spawn menu as <prefix>N.png
      app.spawn_pictures = narrow(argv[++i]);
    } else if (a == L"--radio" && i + 1 < argc) {  // --radio music|video|both: switched on from the start
      std::wstring w = argv[++i];
      for (int k = 0; k < kRadioCount; ++k)
        if (w == L"both" || w == (k ? L"video" : L"music")) start_radios[k] = true;
    } else if (a == L"--gallery-pictures" && i + 1 < argc) {
      app.gallery_pictures = narrow(argv[++i]);
    } else if (a == L"--third-person") {
      app.third_person = true;
    } else if (a == L"--mind") {  // start in the mind space
      start_in_mind = true;
    } else if (a == L"--spawn" && i + 4 < argc) {
      app.spawn_at = std::array<float, 4>{float(_wtof(argv[i + 1])), float(_wtof(argv[i + 2])),
                                          float(_wtof(argv[i + 3])), float(_wtof(argv[i + 4]))};
      i += 4;
    }
  }
  if (app.vr) app.headless = false;
  LocalFree(argv);

  // The headset first: it says which GPU everything has to be on.
  winrt::com_ptr<IDXGIAdapter> xr_adapter;
  if (app.vr) {
    app.xr = std::make_unique<Xr>();
    std::string err;
    if (!app.xr->init(err)) {
      logf("headset: %s", err.c_str());
      MessageBoxA(nullptr, err.c_str(), "FullImmersion", MB_ICONERROR);
      return 1;
    }
    logf("headset: %s, up to %u layers", app.xr->runtime_name().c_str(), app.xr->max_layers());
    winrt::com_ptr<IDXGIFactory1> factory;
    CreateDXGIFactory1(__uuidof(IDXGIFactory1), factory.put_void());
    winrt::com_ptr<IDXGIAdapter1> a;
    for (UINT i = 0; factory && factory->EnumAdapters1(i, a.put()) != DXGI_ERROR_NOT_FOUND; ++i, a = nullptr) {
      DXGI_ADAPTER_DESC1 d;
      a->GetDesc1(&d);
      LUID want = app.xr->adapter();
      if (d.AdapterLuid.LowPart == want.LowPart && d.AdapterLuid.HighPart == want.HighPart) {
        xr_adapter = a.as<IDXGIAdapter>();
        logf("headset GPU: %s", narrow(d.Description).c_str());
        break;
      }
    }
  }

  // The room covers the monitor the cursor is on.
  POINT c;
  GetCursorPos(&c);
  MONITORINFO mi{sizeof mi};
  GetMonitorInfoW(MonitorFromPoint(c, MONITOR_DEFAULTTOPRIMARY), &mi);
  RECT r = mi.rcMonitor;
  app.monitor = mi.rcMonitor;
  if (app.vr) {  // a plain window, the headset's mirror
    LONG w = 1280, h = 720;
    r = {mi.rcWork.left + 40, mi.rcWork.top + 40, mi.rcWork.left + 40 + w, mi.rcWork.top + 40 + h};
    AdjustWindowRectEx(&r, WS_OVERLAPPEDWINDOW, FALSE, 0);
  }

  WNDCLASSEXW wc{sizeof wc};
  wc.lpfnWndProc = wndproc;
  wc.hInstance = inst;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.lpszClassName = L"FullImmersionRoom";
  wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
  RegisterClassExW(&wc);
  if (app.vr)
    app.hwnd = CreateWindowExW(0, wc.lpszClassName, L"FullImmersion (headset)", WS_OVERLAPPEDWINDOW, r.left, r.top,
                               r.right - r.left, r.bottom - r.top, nullptr, nullptr, inst, nullptr);
  else
    // A tool window: Chromium (Discord, Chrome, Edge, VS Code) stops painting a window it thinks is covered, and
    // it counts every opaque window over it but tool windows. Without this, a mirrored Discord only moved when the
    // cursor's hole let it up for a moment. (The room was never on the taskbar or in Alt+Tab: it's no-activate.)
    app.hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, wc.lpszClassName, L"FullImmersion", WS_POPUP,
                               r.left, r.top, r.right - r.left, r.bottom - r.top, nullptr, nullptr, inst, nullptr);
  if (!app.hwnd) return 1;

  try {
    app.device = make_device(xr_adapter.get());
    app.renderer.init(app.hwnd, app.device.get());
    if (app.vr) {
      std::string err;
      if (!app.xr->start(app.device.get(), &app.renderer, err)) {
        logf("headset: %s", err.c_str());
        MessageBoxA(nullptr, err.c_str(), "FullImmersion", MB_ICONERROR);
        return 1;
      }
      logf("headset session started");
    }
  } catch (std::exception const& e) {
    logf("renderer failed: %s", e.what());
    MessageBoxA(nullptr, e.what(), "FullImmersion", MB_ICONERROR);
    return 1;
  } catch (winrt::hresult_error const& e) {
    logf("renderer failed: 0x%08X", (unsigned)e.code().value);
    return 1;
  }
  app.pass = std::make_unique<Passthrough>(app.hwnd);
  app.tv = std::make_unique<Tv>(app.device.get(), data_dir() + L"\\tv.txt", [](const std::string& s) { logf("%s", s.c_str()); });
  app.radios = std::make_unique<Radios>(app.device.get(), data_dir() + L"\\radio", [](const std::string& s) { logf("%s", s.c_str()); });
  app.load();
  app.load_recent();
  app.asset_dir = find_assets();
  if (app.asset_dir.empty()) logf("no assets\\city8 folder found by the exe: the scene's textures are grey");
  app.apply_scene(app.floor_here());
  app.load_body();
  app.load_steps();
  app.load_crowd();
  if (!app.headless) app.watch_files();
  if (app.collider.empty()) app.keep_in_room(app.room.camera.pos);
  if (app.headless) app.room.camera.pos = {}, app.settle();  // at the desk
  else reattach(app.room.panels, app.open_windows());
  app.open_door(dir);
  app.mind.log = [](const std::string& s) { logf("%s", s.c_str()); };
  for (int k = 0; k < kRadioCount; ++k)
    if (start_radios[k] && app.radios) app.radios->switch_on(k, true);
  app.mind.read_only = app.headless;  // a look round for an agent changes nothing of yours
  app.mind.init(dir);
  if (start_in_mind && !app.vr) app.toggle_mind();
  if (!app.spawn_pictures.empty()) app.write_spawn_pictures();
  if (app.headless) logf("headless: agents' pictures only, quitting in %.0f s", (app.quit_at - now_ms()) / 1000);
  else {

  if (!RegisterHotKey(app.hwnd, kHotkeyToggle, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'F'))
    logf("Ctrl+Alt+F is taken by another program");
  if (!RegisterHotKey(app.hwnd, kHotkeyQuit, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'Q'))
    logf("Ctrl+Alt+Q is taken by another program");
  if (!RegisterHotKey(app.hwnd, kHotkeyLive, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'L'))
    logf("Ctrl+Alt+L is taken by another program");
  if (!app.badge.create(inst)) logf("live badge: Windows can't keep it out of captures here, so it stays hidden");
  if (!RegisterHotKey(app.hwnd, kHotkeyPhone, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'P'))
    logf("Ctrl+Alt+P is taken by another program");
  if (!app.vr && !RegisterHotKey(app.hwnd, kHotkeyMind, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, VK_HOME))
    logf("Ctrl+Alt+Home is taken by another program");
  if (!app.vr && !RegisterHotKey(app.hwnd, kHotkeyLook, MOD_NOREPEAT, VK_SUBTRACT))
    logf("Num- is taken by another program");
  DragAcceptFiles(app.hwnd, TRUE);
  ShowWindow(app.hwnd, app.vr ? SW_SHOWNORMAL : SW_SHOWNOACTIVATE);
  Handover h;
  if (swap::take_handover(dir, &h)) {  // a new build, carrying on where the last one was
    app.room.camera.pos = h.pos;
    app.room.camera.yaw = h.yaw, app.room.camera.pitch = h.pitch;
    app.third_person = h.third_person, app.follow = h.follow;
    if (!h.visible) app.toggle();
    logf("live: a new build took over, at %.1f %.1f %.1f", h.pos.x, h.pos.y, h.pos.z);
  }
  if (swap::is_copy()) logf("live: running from a copy; rebuilding %s swaps the new one in", narrow(swap::home_exe()).c_str());
  }
  logf("room on %ldx%ld at %ld,%ld", r.right - r.left, r.bottom - r.top, r.left, r.top);

  MSG msg;
  while (app.running) {
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
      if (msg.message == WM_QUIT) app.running = false;
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
    if (!app.running) break;
    try {
      app.frame();
    } catch (winrt::hresult_error const& e) {
      logf("frame failed: 0x%08X %s", (unsigned)e.code().value, narrow(e.message()).c_str());
      Sleep(100);
    }
    // FullImmersion rebuilt: the new one started, handed where you are, and this one closes. Never mid-click.
    bool pressing = (GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON)) & 0x8000;
    if (!app.headless && !pressing && app.drag_panel < 0 && app.drag_movable < 0 && swap::rebuilt(now_ms())) {
      Handover h;
      h.pos = app.room.camera.pos;
      h.yaw = app.room.camera.yaw, h.pitch = app.room.camera.pitch;
      h.third_person = app.third_person, h.follow = app.follow, h.visible = app.visible;
      if (swap::hand_over(h, dir)) {
        logf("live: FullImmersion was rebuilt; the new one takes over");
        app.running = false;
      }
    }
  }
  for (auto& h : app.hands) {  // never leave a real button held down
    if (h.button_down) app.pass->send_button(WM_LBUTTONUP);
    if (h.right_down) app.pass->send_button(WM_RBUTTONUP);
  }
  app.door.close();
  app.pass->close();
  app.pass->all_home();  // your desktop as you left it
  app.save();
  app.mind.flush();
  app.xr.reset();
  app.captures.clear();
  if (app.headless && !door_before.empty()) {
    std::ofstream d(dir + L"\\agent_door.json", std::ios::binary | std::ios::trunc);
    d << door_before;
  }
  logf("--- FullImmersion closed");
  DestroyWindow(app.hwnd);
  if (g_log) fclose(g_log);
  return 0;
}
