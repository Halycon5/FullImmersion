// The "LIVE" badge: a small pill at the top of the room's monitor that only Milk sees. Windows leaves it out
// of every capture (SetWindowDisplayAffinity, WDA_EXCLUDEFROMCAPTURE), so a stream or a screen share never
// shows it. It never takes the mouse or the keyboard: clicks go through it.
//
// If Windows can't keep it out of captures (older than Windows 10 2004), it is never shown at all.
#pragma once
#include <windows.h>
#include <string>

namespace fi {

class LiveOverlay {
 public:
  ~LiveOverlay();
  bool create(HINSTANCE inst);  // false: it couldn't be kept out of captures, so it will stay hidden
  bool possible() const { return hidden_from_capture_; }

  // What it says, and where (the top middle of `monitor`). Empty `title` hides it. Cheap to call every frame:
  // it only redraws when something changed.
  void set(const std::string& title, const std::string& detail, const std::string& warning, const RECT& monitor,
           double now_ms);

  LRESULT on_message(HWND h, UINT msg, WPARAM wp, LPARAM lp);

 private:
  void paint(HDC dc);
  HWND hwnd_ = nullptr;
  bool hidden_from_capture_ = false;
  bool shown_ = false;
  std::wstring title_, detail_, warning_;
  RECT monitor_{};
  double topmost_at_ = 0;
  HFONT big_ = nullptr, small_ = nullptr;
};

}  // namespace fi
