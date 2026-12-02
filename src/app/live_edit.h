// FullImmersion: live editing. The room's files are read again when they change, and a new build of FullImmersion
// takes over from this one by itself, where you stood, so a small change never needs you to restart.
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "core/hot.h"

namespace fi {

// The names, sizes and write times of a file, or of a pattern's files (C:\x\*.wav); "" if there are none.
std::string file_signature(const std::wstring& pattern);

// Files watched: each is told once its change has settled. Looked at once a second.
class FileWatch {
 public:
  void add(std::wstring pattern, std::function<void()> changed);
  void poll(double now_ms);

 private:
  struct Item {
    std::wstring pattern;
    std::function<void()> changed;
    Settling settling;
  };
  std::vector<Item> items_;
  double checked_ = -1e9;
};

// FullImmersion runs from a copy of itself (%LOCALAPPDATA%\FullImmersion\run), so the build's own exe is never
// locked and can be rebuilt while you're in the room. When it is, the new one is started, handed where you were,
// and this one closes. --no-live (or FI_NO_LIVE set) runs it in place, as before.
namespace swap {
// First thing in wWinMain: starts the copy and says true (then quit at once), unless this is the copy already,
// or a headless or one-off run, or live editing is off.
bool start_copy();
bool is_copy();
// The exe you started: the build's, not the copy's (beside it are the assets).
std::wstring home_exe();
// --after <pid>: the run this one replaces, waited out (it holds the log, the hotkeys and the windows).
void wait_for_previous();
// Once a second: true while the build's exe has been rebuilt, has settled and is free to start.
bool rebuilt(double now_ms);
// Starts the new build with this run's own arguments, handed `h`. True if it started: close.
bool hand_over(const Handover& h, const std::wstring& data_dir);
// What the run before left this one (removed once read). False if this run wasn't started by a swap.
bool take_handover(const std::wstring& data_dir, Handover* out);
}  // namespace swap

}  // namespace fi
