#include "app/passthrough.h"
#include "common/input.h"
#include <algorithm>

namespace fi {

// Fullscreen (a video, a game): no frame, and the whole of its monitor. Such a window puts itself back on its
// monitor whenever it's moved, so it can't be slid under the cursor.
static bool fullscreen(HWND w) {
  if (GetWindowLongW(w, GWL_STYLE) & WS_CAPTION) return false;
  RECT r, m;
  GetWindowRect(w, &r);
  MONITORINFO mi{sizeof mi};
  if (!GetMonitorInfoW(MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST), &mi)) return false;
  m = mi.rcMonitor;
  return r.left <= m.left && r.top <= m.top && r.right >= m.right && r.bottom >= m.bottom;
}

bool Passthrough::line_up(HWND target, float u, float v, bool hole) {
  if (!IsWindow(target) || IsIconic(target)) return false;
  if (target_ && target_ != target) go_home(target_);
  if (fullscreen(target)) {
    // Left where it is; the room keeps the mouse and hands each event to the window itself, at (u, v).
    close_hole();
    target_ = target;
    posted_ = true;
    u_ = u, v_ = v;
    return true;
  }
  posted_ = false;
  POINT c;
  GetCursorPos(&c);
  RECT frame = frame_bounds(target);
  LONG fw = frame.right - frame.left, fh = frame.bottom - frame.top;
  LONG want_x = c.x - LONG(u * float(fw)), want_y = c.y - LONG(v * float(fh));
  LONG dx = want_x - frame.left, dy = want_y - frame.top;
  slide(target, dx, dy, true);
  target_ = target;

  if (!hole) {
    close_hole();
    return true;
  }
  POINT local = c;
  ScreenToClient(room_, &local);
  if (local.x != hole_.x || local.y != hole_.y) {
    RECT rc;
    GetClientRect(room_, &rc);
    HRGN all = CreateRectRgn(0, 0, rc.right, rc.bottom);
    HRGN dot = CreateRectRgn(local.x, local.y, local.x + 1, local.y + 1);
    CombineRgn(all, all, dot, RGN_DIFF);
    DeleteObject(dot);
    SetWindowRgn(room_, all, FALSE);  // the system owns `all` from here
    hole_ = local;
  }
  bring_under(target, c);
  return true;
}

// The hole must show `target` and no other. A slide to the top is asked for asynchronously, and Windows won't
// always raise a window of a program that isn't in front over the one that is; then the click would land on
// whatever was in front. Checked at the point itself, and raised for real (the topmost flip is allowed where a
// plain raise isn't) if something else is there.
void Passthrough::bring_under(HWND target, POINT at) {
  auto under = [&] {
    HWND w = WindowFromPoint(at);
    return w ? GetAncestor(w, GA_ROOT) : nullptr;
  };
  HWND w = under();
  if (w == target || w == room_) return;
  if (IsHungAppWindow(target)) return;  // never wait on a window that has stopped answering
  UINT flags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER;
  SetWindowPos(target, HWND_TOP, 0, 0, 0, 0, flags);
  if (under() == target) return;
  SetWindowPos(target, HWND_TOPMOST, 0, 0, 0, 0, flags);
  SetWindowPos(target, HWND_NOTOPMOST, 0, 0, 0, 0, flags);
  // The room is topmost too; the flip can put the window above it, so the room goes back on top.
  SetWindowPos(room_, HWND_TOPMOST, 0, 0, 0, 0, flags);
}

void Passthrough::close_hole() {
  if (hole_.x != -1) SetWindowRgn(room_, nullptr, FALSE);
  hole_ = {-1, -1};
}

void Passthrough::close() {
  close_hole();
  posted_ = false;
  if (target_) go_home(target_);
  target_ = nullptr;
}

void Passthrough::slide(HWND target, LONG dx, LONG dy, bool to_top) {
  if (!IsWindow(target)) return;
  RECT win;
  GetWindowRect(target, &win);
  auto it = std::find_if(homes_.begin(), homes_.end(), [&](const Home& h) { return h.window == target; });
  if (it == homes_.end()) {
    homes_.push_back({target, {win.left, win.top}, {win.left, win.top}});
    it = homes_.end() - 1;
  }
  // Async: a window that has stopped answering can never hang the room.
  UINT flags = SWP_NOACTIVATE | SWP_NOSIZE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS;
  if (dx == 0 && dy == 0) flags |= SWP_NOMOVE;
  if (!to_top) flags |= SWP_NOZORDER;
  if (dx == 0 && dy == 0 && !to_top) return;
  // To the top of the ordinary windows (the room, topmost, stays above it), so the hole shows it and no other.
  SetWindowPos(target, HWND_TOP, win.left + dx, win.top + dy, 0, 0, flags);
  it->now = {win.left + dx, win.top + dy};
}

void Passthrough::go_home(HWND target) {
  auto it = std::find_if(homes_.begin(), homes_.end(), [&](const Home& h) { return h.window == target; });
  if (it == homes_.end()) return;
  Home h = *it;
  homes_.erase(it);
  if (!IsWindow(target) || IsIconic(target)) return;
  RECT win;
  GetWindowRect(target, &win);
  if (win.left != h.now.x || win.top != h.now.y) return;  // moved by someone else since: leave it be
  if (h.was.x == h.now.x && h.was.y == h.now.y) return;
  SetWindowPos(target, nullptr, h.was.x, h.was.y, 0, 0,
               SWP_NOACTIVATE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS);
}

void Passthrough::all_home(const std::vector<HWND>& keep) {
  std::vector<HWND> going;
  for (auto& h : homes_)
    if (std::find(keep.begin(), keep.end(), h.window) == keep.end()) going.push_back(h.window);
  for (HWND w : going) go_home(w);
}

// The point (u, v) of the posted-to window: in its client area, and on the screen.
static void posted_point(HWND w, float u, float v, POINT& client, POINT& screen) {
  screen = uv_to_screen(w, u, v);
  client = screen;
  ScreenToClient(w, &client);
}
static WPARAM held_keys() {
  WPARAM k = 0;
  if (GetKeyState(VK_LBUTTON) & 0x8000) k |= MK_LBUTTON;
  if (GetKeyState(VK_RBUTTON) & 0x8000) k |= MK_RBUTTON;
  if (GetKeyState(VK_MBUTTON) & 0x8000) k |= MK_MBUTTON;
  if (GetKeyState(VK_SHIFT) & 0x8000) k |= MK_SHIFT;
  if (GetKeyState(VK_CONTROL) & 0x8000) k |= MK_CONTROL;
  return k;
}

void Passthrough::send_move() {
  if (posted_) {
    if (!IsWindow(target_)) return;
    POINT cl, sc;
    posted_point(target_, u_, v_, cl, sc);
    PostMessageW(target_, WM_MOUSEMOVE, held_keys(), MAKELPARAM(cl.x, cl.y));
    return;
  }
  POINT c;
  GetCursorPos(&c);
  int vx = GetSystemMetrics(SM_XVIRTUALSCREEN), vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
  int vw = GetSystemMetrics(SM_CXVIRTUALSCREEN), vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
  INPUT in{};
  in.type = INPUT_MOUSE;
  in.mi.dx = LONG((double(c.x - vx) * 65535.0) / double(vw - 1) + 0.5);
  in.mi.dy = LONG((double(c.y - vy) * 65535.0) / double(vh - 1) + 0.5);
  in.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
  SendInput(1, &in, sizeof in);
}

void Passthrough::send_button(UINT msg) {
  if (posted_) {
    if (!IsWindow(target_)) return;
    POINT cl, sc;
    posted_point(target_, u_, v_, cl, sc);
    WPARAM k = held_keys();
    // The button as it is now: down for a press, up for a release (GetKeyState already says so).
    if (msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN || msg == WM_MBUTTONDOWN || msg == WM_LBUTTONDBLCLK) {
      // A press gives the window the keyboard (Esc out of fullscreen, space to pause); the room just had the
      // click, so Windows lets it hand the focus on.
      if (GetForegroundWindow() != target_) SetForegroundWindow(target_);
    }
    PostMessageW(target_, WM_MOUSEMOVE, k, MAKELPARAM(cl.x, cl.y));
    PostMessageW(target_, msg, k, MAKELPARAM(cl.x, cl.y));
    return;
  }
  INPUT in{};
  in.type = INPUT_MOUSE;
  switch (msg) {
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: in.mi.dwFlags = MOUSEEVENTF_LEFTDOWN; break;
    case WM_LBUTTONUP: in.mi.dwFlags = MOUSEEVENTF_LEFTUP; break;
    case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK: in.mi.dwFlags = MOUSEEVENTF_RIGHTDOWN; break;
    case WM_RBUTTONUP: in.mi.dwFlags = MOUSEEVENTF_RIGHTUP; break;
    case WM_MBUTTONDOWN: case WM_MBUTTONDBLCLK: in.mi.dwFlags = MOUSEEVENTF_MIDDLEDOWN; break;
    case WM_MBUTTONUP: in.mi.dwFlags = MOUSEEVENTF_MIDDLEUP; break;
    default: return;
  }
  SendInput(1, &in, sizeof in);
}

void Passthrough::send_wheel(int delta, bool horizontal) {
  if (posted_) {
    if (!IsWindow(target_)) return;
    POINT cl, sc;
    posted_point(target_, u_, v_, cl, sc);
    PostMessageW(target_, horizontal ? WM_MOUSEHWHEEL : WM_MOUSEWHEEL, MAKEWPARAM(held_keys(), WORD(SHORT(delta))),
                 MAKELPARAM(sc.x, sc.y));
    return;
  }
  INPUT in{};
  in.type = INPUT_MOUSE;
  in.mi.mouseData = DWORD(delta);
  in.mi.dwFlags = horizontal ? MOUSEEVENTF_HWHEEL : MOUSEEVENTF_WHEEL;
  SendInput(1, &in, sizeof in);
}

}  // namespace fi
