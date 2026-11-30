#include "app/live_overlay.h"
#include "common/desktop.h"
#include <algorithm>

#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif

namespace fi {

namespace {

constexpr int kPad = 14, kDot = 12, kGap = 10;
constexpr COLORREF kBack = RGB(24, 18, 22), kRed = RGB(235, 52, 64), kText = RGB(245, 240, 242),
                   kSoft = RGB(190, 180, 186), kAmber = RGB(255, 190, 70);

LRESULT CALLBACK overlay_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
  auto* self = reinterpret_cast<LiveOverlay*>(GetWindowLongPtrW(h, GWLP_USERDATA));
  if (self) return self->on_message(h, msg, wp, lp);
  return DefWindowProcW(h, msg, wp, lp);
}

}  // namespace

LiveOverlay::~LiveOverlay() {
  if (hwnd_) DestroyWindow(hwnd_);
  if (big_) DeleteObject(big_);
  if (small_) DeleteObject(small_);
}

bool LiveOverlay::create(HINSTANCE inst) {
  WNDCLASSEXW wc{sizeof wc};
  wc.lpfnWndProc = overlay_proc;
  wc.hInstance = inst;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.lpszClassName = L"FullImmersionLiveBadge";
  RegisterClassExW(&wc);
  // Layered and transparent: the mouse goes straight through it. A tool window: no taskbar button, no Alt+Tab.
  hwnd_ = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED | WS_EX_TRANSPARENT,
                          wc.lpszClassName, L"FullImmersion live", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, inst,
                          nullptr);
  if (!hwnd_) return false;
  SetWindowLongPtrW(hwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
  SetLayeredWindowAttributes(hwnd_, 0, 238, LWA_ALPHA);
  // Before it is ever shown: from its first frame, no capture has it.
  DWORD got = 0;
  hidden_from_capture_ = SetWindowDisplayAffinity(hwnd_, WDA_EXCLUDEFROMCAPTURE) &&
                         GetWindowDisplayAffinity(hwnd_, &got) && got == WDA_EXCLUDEFROMCAPTURE;
  big_ = CreateFontW(-22, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
  small_ = CreateFontW(-15, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
  return hidden_from_capture_;
}

void LiveOverlay::set(const std::string& title, const std::string& detail, const std::string& warning,
                      const RECT& monitor, double now_ms) {
  if (!hwnd_) return;
  bool want = hidden_from_capture_ && !title.empty();
  if (!want) {
    if (shown_) ShowWindow(hwnd_, SW_HIDE);
    shown_ = false;
    return;
  }
  std::wstring t = widen(title), d = widen(detail), w = widen(warning);
  bool changed = t != title_ || d != detail_ || w != warning_ || !EqualRect(&monitor, &monitor_) || !shown_;
  if (changed) {
    title_ = t, detail_ = d, warning_ = w, monitor_ = monitor;
    // Its size from its words.
    HDC dc = GetDC(hwnd_);
    auto measure = [&](HFONT f, const std::wstring& s) {
      RECT r{0, 0, 0, 0};
      if (s.empty()) return r;
      HGDIOBJ old = SelectObject(dc, f);
      DrawTextW(dc, s.c_str(), -1, &r, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
      SelectObject(dc, old);
      return r;
    };
    RECT rt = measure(big_, title_), rd = measure(small_, detail_), rw = measure(small_, warning_);
    ReleaseDC(hwnd_, dc);
    int text_w = std::max({LONG(rt.right), LONG(rd.right), LONG(rw.right)});
    int w_px = kPad + kDot + kGap + text_w + kPad;
    int h_px = kPad + rt.bottom + (detail_.empty() ? 0 : 2 + rd.bottom) + (warning_.empty() ? 0 : 2 + rw.bottom) + kPad;
    int x = (monitor.left + monitor.right - w_px) / 2, y = monitor.top + 12;
    HRGN round = CreateRoundRectRgn(0, 0, w_px + 1, h_px + 1, 18, 18);
    SetWindowRgn(hwnd_, round, FALSE);  // the system owns `round` from here
    SetWindowPos(hwnd_, HWND_TOPMOST, x, y, w_px, h_px, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(hwnd_, nullptr, TRUE);
    shown_ = true;
    topmost_at_ = now_ms;
  } else if (now_ms - topmost_at_ > 250) {
    // Above the room, which is topmost too and goes back on top whenever a window is slid under the cursor.
    SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    topmost_at_ = now_ms;
  }
}

void LiveOverlay::paint(HDC dc) {
  RECT rc;
  GetClientRect(hwnd_, &rc);
  HBRUSH back = CreateSolidBrush(kBack);
  FillRect(dc, &rc, back);
  DeleteObject(back);
  SetBkMode(dc, TRANSPARENT);

  int y = kPad;
  HGDIOBJ old_font = SelectObject(dc, big_);
  RECT rt{0, 0, 0, 0};
  DrawTextW(dc, title_.c_str(), -1, &rt, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
  // The red dot, level with the title.
  HBRUSH red = CreateSolidBrush(kRed);
  HGDIOBJ old_brush = SelectObject(dc, red);
  HGDIOBJ old_pen = SelectObject(dc, GetStockObject(NULL_PEN));
  int dot_y = y + (rt.bottom - kDot) / 2;
  Ellipse(dc, kPad, dot_y, kPad + kDot + 1, dot_y + kDot + 1);
  SelectObject(dc, old_pen);
  SelectObject(dc, old_brush);
  DeleteObject(red);

  int x = kPad + kDot + kGap;
  auto line = [&](HFONT f, COLORREF c, const std::wstring& s) {
    if (s.empty()) return;
    SelectObject(dc, f);
    SetTextColor(dc, c);
    RECT r{x, y, rc.right - kPad, rc.bottom};
    DrawTextW(dc, s.c_str(), -1, &r, DT_SINGLELINE | DT_NOPREFIX);
    RECT m{0, 0, 0, 0};
    DrawTextW(dc, s.c_str(), -1, &m, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
    y += m.bottom + 2;
  };
  line(big_, kText, title_);
  line(small_, kSoft, detail_);
  line(small_, kAmber, warning_);
  SelectObject(dc, old_font);
}

LRESULT LiveOverlay::on_message(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC dc = BeginPaint(h, &ps);
      paint(dc);
      EndPaint(h, &ps);
      return 0;
    }
    case WM_ERASEBKGND:
      return 1;
    case WM_NCHITTEST:
      return HTTRANSPARENT;
    case WM_MOUSEACTIVATE:
      return MA_NOACTIVATE;
  }
  return DefWindowProcW(h, msg, wp, lp);
}

}  // namespace fi
