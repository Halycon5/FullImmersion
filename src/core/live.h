// Going live: when something is capturing your screen (a stream, a call's screen share, a recording), the
// people watching see FullImmersion, and you get a small "LIVE" badge that only you can see.
//
// This is the part with no platform in it: which programs are capturing, worked out from what Windows keeps
// about them, and what the badge and the room should do about it. The watching (src/common/capture_watch.h)
// and the badge itself (src/app/live_overlay.h) are Windows-only.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace fi {

// Windows keeps, per program, when it last started and stopped capturing the screen (Settings > Privacy >
// Screen capture). A program counts as capturing now while it has started and not stopped since.
struct CaptureUse {
  std::string key;          // the program as Windows names it: a path with '#' for '\', or a package's name
  uint64_t started = 0;     // FILETIME, 100 ns since 1601; 0 if never
  uint64_t stopped = 0;     // likewise; 0 (or older than `started`) while it's still capturing
  // Windows doesn't always write the stop (the program crashed, or updated itself mid-capture), so an open
  // record only counts while the program is running now. The watcher fills this in.
  bool running = true;
  bool capturing() const { return started != 0 && stopped < started && running; }
};

// "C:#Program Files#obs-studio#bin#64bit#obs64.exe" -> "OBS"; "Microsoft.ScreenSketch_8wekyb3d8bbwe" ->
// "Snipping Tool". Unknown programs get their file (or package) name, as it is.
std::string friendly_app_name(const std::string& key);
// The same program, whichever way it was named: case and slashes don't matter.
bool same_program(const std::string& key, const std::string& exe_path);

// The programs capturing now, by friendly name, each once, leaving out `self` (FullImmersion's own exe: it
// captures windows to show them, which isn't anybody watching).
std::vector<std::string> capturing_now(const std::vector<CaptureUse>& uses, const std::string& self);

// Ctrl+Alt+L goes round these; Auto trusts what Windows says.
enum class LiveMode { Auto, On, Off };
LiveMode next_mode(LiveMode m);
const char* describe(LiveMode m);

struct LiveInputs {
  LiveMode mode = LiveMode::Auto;
  std::vector<std::string> capturing;  // capturing_now(...)
  bool room_shown = true;              // Ctrl+Alt+F hides it; then viewers see your desktop
  bool headset = false;                // --vr
  bool badge_possible = true;          // Windows can keep the badge out of captures (Windows 10 2004 and later)
  double live_since_ms = 0;            // when it went live (now_ms()), for the clock on the badge
  double now_ms = 0;
};

struct LiveView {
  bool live = false;          // somebody may be watching
  bool show_badge = false;    // never true when it couldn't be kept out of the stream
  bool fill_monitor = false;  // headset: the monitor shows the room, full screen, while live
  std::string title;          // "LIVE  4:07"
  std::string detail;         // "Discord is capturing your screen"
  std::string warning;        // "The room is hidden: viewers see your desktop" (or empty)
};

LiveView decide(const LiveInputs& in);

std::string clock_text(double ms);  // 65000 -> "1:05"; 3725000 -> "1:02:05"

}  // namespace fi
