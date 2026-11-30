// Your real mouse, straight into a pinned window.
//
// The room is a topmost window over the monitor. While the pointer is on a panel, the real window is slid
// (behind the room) so that the point you're on sits exactly under the cursor, and the room keeps a one-pixel
// hole at the cursor's tip. Clicks, scrolls and hovers then land on the real window natively: Windows does
// the hit-testing, focus, capture and context menus, and your keyboard goes to it after a click. Events that
// reach the room instead (the cursor moved off the hole between frames) are sent on with SendInput, once.
//
// Every window slid is remembered where it was, and goes back there when the pointer leaves it, the room is
// hidden, or FullImmersion quits: your desktop is left as you had it. (If something else moved it in the
// meantime, you, say, it stays where that put it.)
#pragma once
#include "common/desktop.h"
#include <vector>

namespace fi {

class Passthrough {
 public:
  explicit Passthrough(HWND room) : room_(room) {}
  // Line `target` up under the cursor at (u, v) of its picture, and open the hole. False if it can't.
  // With `hole` false the window is lined up but the room keeps the mouse (its title bar: the room drags the panel).
  bool line_up(HWND target, float u, float v, bool hole = true);
  void close();       // the room takes the mouse again, and the window goes home
  void close_hole();  // the room takes the mouse again; the window stays lined up (a title bar: the room drags it)

  // Slide `target` by (dx, dy) (to the top of the ordinary windows too, if `to_top`), remembering where it was.
  void slide(HWND target, LONG dx, LONG dy, bool to_top);
  void go_home(HWND target);
  void all_home(const std::vector<HWND>& keep = {});  // every window slid goes home, but those in `keep`
  HWND target() const { return target_; }

  void send_move();                          // the cursor as it is, so the window sees it
  void send_button(UINT msg);                // WM_LBUTTONDOWN ... WM_XBUTTONUP, as the room received it
  void send_wheel(int delta, bool horizontal);

 private:
  void bring_under(HWND target, POINT at);
  HWND room_;
  HWND target_ = nullptr;
  POINT hole_{-1, -1};
  bool posted_ = false;  // a fullscreen window: events are posted to it at (u_, v_), and it isn't moved
  float u_ = 0, v_ = 0;
  struct Home {
    HWND window;
    POINT was;  // where it was before it was slid (its window rect's top left)
    POINT now;  // where it was slid to last
  };
  std::vector<Home> homes_;
};

}  // namespace fi
