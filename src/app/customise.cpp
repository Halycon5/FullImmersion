#include "app/customise.h"

#include <commctrl.h>
#include <commdlg.h>
#include <algorithm>
#include <cstdio>
#include <map>

namespace fi {

namespace {

constexpr int kWho = 100, kRandom = 101, kEyes = 102, kBox = 1000, kOwn = 3000;
const wchar_t* kClass = L"FullImmersionCustomise";

std::wstring wide(const std::string& s) {
  if (s.empty()) return {};
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
  std::wstring w(size_t(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
  return w;
}
std::string utf8(const std::wstring& w) {
  if (w.empty()) return {};
  int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
  std::string s(size_t(n), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
  return s;
}
COLORREF to_colorref(uint32_t rgb) { return RGB((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255); }
uint32_t from_colorref(COLORREF c) { return (uint32_t(GetRValue(c)) << 16) | (uint32_t(GetGValue(c)) << 8) | GetBValue(c); }

}  // namespace

HWND Customise::open(const std::wstring& looks_dir, const std::wstring& who, std::vector<Sophont::Choice> choices,
                     std::function<void(const std::wstring&)> changed) {
  dir_ = looks_dir, who_ = who, changed_ = std::move(changed);
  CreateDirectoryW(dir_.c_str(), nullptr);
  if (hwnd_ && IsWindow(hwnd_)) {
    set_choices(std::move(choices));
    ShowWindow(hwnd_, SW_SHOWNORMAL);
    SetForegroundWindow(hwnd_);
    return hwnd_;
  }
  choices_ = std::move(choices);
  static bool registered = false;
  if (!registered) {
    WNDCLASSW wc{};
    wc.lpfnWndProc = proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = GetSysColorBrush(COLOR_BTNFACE);
    wc.lpszClassName = kClass;
    RegisterClassW(&wc);
    registered = true;
  }
  hwnd_ = CreateWindowExW(0, kClass, L"Customise your look", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                          CW_USEDEFAULT, CW_USEDEFAULT, 800, 600, nullptr, nullptr, GetModuleHandleW(nullptr), this);
  if (!hwnd_) return nullptr;
  build();
  refresh();
  ShowWindow(hwnd_, SW_SHOWNORMAL);
  return hwnd_;
}

void Customise::close() {
  if (hwnd_ && IsWindow(hwnd_)) DestroyWindow(hwnd_);
  hwnd_ = nullptr;
}

void Customise::set_choices(std::vector<Sophont::Choice> choices) {
  choices_ = std::move(choices);
  if (!hwnd_) return;
  for (HWND c = GetWindow(hwnd_, GW_CHILD); c;) {
    HWND next = GetWindow(c, GW_HWNDNEXT);
    DestroyWindow(c);
    c = next;
  }
  build();
  refresh();
}

std::vector<std::wstring> Customise::people() const {
  std::vector<std::wstring> out{L"milk"};
  WIN32_FIND_DATAW fd;
  HANDLE f = FindFirstFileW((dir_ + L"\\*.txt").c_str(), &fd);
  if (f != INVALID_HANDLE_VALUE) {
    do {
      std::wstring n = fd.cFileName;
      n = n.substr(0, n.size() - 4);
      if (std::find(out.begin(), out.end(), n) == out.end()) out.push_back(n);
    } while (FindNextFileW(f, &fd));
    FindClose(f);
  }
  if (std::find(out.begin(), out.end(), who_) == out.end()) out.push_back(who_);
  return out;
}

// Two columns of the avatar's pages (its groups, then the rest), a label and a dropdown a choice; a colour choice has
// a button for a colour of your own beside it.
void Customise::build() {
  const float s = GetDpiForWindow(hwnd_) / 96.0f;
  auto px = [s](int v) { return int(v * s + 0.5f); };
  NONCLIENTMETRICSW ncm{sizeof ncm};
  SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof ncm, &ncm, 0);
  ncm.lfMessageFont.lfHeight = -px(14);
  if (font_) DeleteObject(font_);
  font_ = CreateFontIndirectW(&ncm.lfMessageFont);
  HINSTANCE inst = GetModuleHandleW(nullptr);
  auto make = [&](const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, int id) {
    HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, px(x), px(y), px(w), px(h), hwnd_,
                             (HMENU)(INT_PTR)id, inst, nullptr);
    SendMessageW(c, WM_SETFONT, (WPARAM)font_, TRUE);
    return c;
  };

  const int row = 30, label_w = 130, box_w = 190, own_w = 70, col_w = label_w + box_w + own_w + 24, top = 52;
  make(L"STATIC", L"Whose look:", SS_LEFT, 12, 16, 90, 22, -1);
  who_box_ = make(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 104, 12, 200, 300, kWho);
  make(L"BUTTON", L"Roll a new look", BS_PUSHBUTTON | WS_TABSTOP, 318, 11, 140, 26, kRandom);
  make(L"BUTTON", L"Eyes' glow...", BS_PUSHBUTTON | WS_TABSTOP, 468, 11, 120, 26, kEyes);

  // pages in the avatar's order, the ungrouped last
  std::vector<std::string> pages;
  for (auto& c : choices_)
    if (!c.group.empty() && std::find(pages.begin(), pages.end(), c.group) == pages.end()) pages.push_back(c.group);
  pages.push_back("");
  int total = 0;
  for (auto& p : pages)
    for (auto& c : choices_) total += c.group == p;
  total += int(pages.size());
  int y[2] = {top, top}, used = 0, col = 0;
  boxes_.assign(choices_.size(), nullptr);
  for (auto& p : pages) {
    int n = 0;
    for (auto& c : choices_) n += c.group == p;
    if (!n) continue;
    if (col == 0 && used > 0 && used + (n + 1) / 2 > total / 2) col = 1;  // (the columns about even)
    used += n + 1;
    const int x = 12 + col * col_w;
    HWND h = make(L"STATIC", wide(p.empty() ? std::string("More") : p).c_str(), SS_LEFT, x, y[col] + 6, col_w - 24, 22, -1);
    LOGFONTW bold = ncm.lfMessageFont;
    bold.lfWeight = FW_BOLD;
    static HFONT bold_font = CreateFontIndirectW(&bold);
    SendMessageW(h, WM_SETFONT, (WPARAM)bold_font, TRUE);
    y[col] += row;
    for (size_t i = 0; i < choices_.size(); ++i) {
      const auto& c = choices_[i];
      if (c.group != p) continue;
      make(L"STATIC", wide(c.name).c_str(), SS_LEFT, x + 8, y[col] + 4, label_w - 8, 22, -1);
      boxes_[i] = make(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, x + label_w, y[col], box_w, 320,
                       kBox + int(i));
      if (c.colour) make(L"BUTTON", L"Own...", BS_PUSHBUTTON | WS_TABSTOP, x + label_w + box_w + 6, y[col] - 1, own_w, 26,
                         kOwn + int(i));
      y[col] += row;
    }
  }
  RECT r{0, 0, px(12 + 2 * col_w), px(std::max(y[0], y[1]) + 12)};
  AdjustWindowRectExForDpi(&r, GetWindowLongW(hwnd_, GWL_STYLE), FALSE, 0, GetDpiForWindow(hwnd_));
  SetWindowPos(hwnd_, nullptr, 0, 0, r.right - r.left, r.bottom - r.top, SWP_NOMOVE | SWP_NOZORDER);
}

void Customise::refresh() {
  look_ = SophontLook{};
  read_rz_look(utf8(path_of(who_)), &look_);
  fill();
}

void Customise::fill() {
  if (!hwnd_) return;
  SendMessageW(who_box_, CB_RESETCONTENT, 0, 0);
  auto ps = people();
  for (size_t i = 0; i < ps.size(); ++i) {
    std::wstring label = ps[i] == L"milk" ? L"You (Milk)" : ps[i];
    SendMessageW(who_box_, CB_ADDSTRING, 0, (LPARAM)label.c_str());
    if (ps[i] == who_) SendMessageW(who_box_, CB_SETCURSEL, i, 0);
  }
  for (size_t i = 0; i < choices_.size(); ++i) {
    HWND b = boxes_[i];
    if (!b) continue;
    const auto& c = choices_[i];
    SendMessageW(b, CB_RESETCONTENT, 0, 0);
    for (auto& o : c.options) SendMessageW(b, CB_ADDSTRING, 0, (LPARAM)wide(o).c_str());
    int worn = 0;
    for (auto& w : look_.choices)
      if (w.first == c.name) worn = w.second;
    worn = std::clamp(worn, 0, std::max(0, int(c.options.size()) - 1));
    const uint32_t own = c.colour ? look_.tint(c.name) : SophontLook::kNoTint;
    if (own != SophontLook::kNoTint) {
      wchar_t t[48];
      swprintf(t, 48, L"Your own (#%06X)", own);
      SendMessageW(b, CB_ADDSTRING, 0, (LPARAM)t);
      worn = int(c.options.size());
    }
    SendMessageW(b, CB_SETCURSEL, worn, 0);
  }
}

void Customise::save() {
  write_rz_look(utf8(path_of(who_)), look_);
  if (changed_) changed_(who_);
}

LRESULT CALLBACK Customise::proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
  Customise* self = nullptr;
  if (msg == WM_NCCREATE) {
    self = static_cast<Customise*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
    SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)self);
    self->hwnd_ = h;
  } else {
    self = reinterpret_cast<Customise*>(GetWindowLongPtrW(h, GWLP_USERDATA));
  }
  return self ? self->handle(msg, wp, lp) : DefWindowProcW(h, msg, wp, lp);
}

LRESULT Customise::handle(UINT msg, WPARAM wp, LPARAM lp) {
  HWND h = hwnd_;
  switch (msg) {
    case WM_COMMAND: {
      const int id = LOWORD(wp), code = HIWORD(wp);
      if (id == kWho && code == CBN_SELCHANGE) {
        auto ps = people();
        int i = int(SendMessageW(who_box_, CB_GETCURSEL, 0, 0));
        if (i >= 0 && i < int(ps.size())) who_ = ps[size_t(i)], refresh();
        if (changed_) changed_(who_);  // (a look nobody's worn yet gets rolled)
        return 0;
      }
      if (id == kRandom) {  // a new look rolled, as RZ rolls a new player's: the app rolls it when it wears it
        look_.choices.clear(), look_.tints.clear();
        save();
        return 0;
      }
      if (id == kEyes) {
        CHOOSECOLORW cc{sizeof cc};
        cc.hwndOwner = h;
        cc.rgbResult = to_colorref(look_.eye_colour);
        cc.lpCustColors = custom_;
        cc.Flags = CC_FULLOPEN | CC_RGBINIT;
        if (ChooseColorW(&cc)) look_.eye_colour = from_colorref(cc.rgbResult), save();
        return 0;
      }
      if (id >= kOwn && id < kOwn + int(choices_.size())) {
        const auto& c = choices_[size_t(id - kOwn)];
        uint32_t now = look_.tint(c.name);
        CHOOSECOLORW cc{sizeof cc};
        cc.hwndOwner = h;
        cc.rgbResult = to_colorref(now == SophontLook::kNoTint ? 0x808080 : now);
        cc.lpCustColors = custom_;
        cc.Flags = CC_FULLOPEN | CC_RGBINIT;
        if (ChooseColorW(&cc)) {
          look_.set_tint(c.name, from_colorref(cc.rgbResult));
          save();
          fill();
        }
        return 0;
      }
      if (id >= kBox && id < kBox + int(choices_.size()) && code == CBN_SELCHANGE) {
        const auto& c = choices_[size_t(id - kBox)];
        int sel = int(SendMessageW(boxes_[size_t(id - kBox)], CB_GETCURSEL, 0, 0));
        if (sel < 0 || sel >= int(c.options.size())) return 0;  // (your own colour, as it was)
        bool set = false;
        for (auto& w : look_.choices)
          if (w.first == c.name) w.second = sel, set = true;
        if (!set) look_.choices.emplace_back(c.name, sel);
        if (c.colour) look_.set_tint(c.name, SophontLook::kNoTint);  // (a preset picked: your own colour put away)
        save();
        if (c.colour) fill();
        return 0;
      }
      break;
    }
    case WM_CLOSE:
      DestroyWindow(h);
      return 0;
    case WM_DESTROY:
      hwnd_ = nullptr;
      return 0;
  }
  return DefWindowProcW(h, msg, wp, lp);
}

}  // namespace fi
