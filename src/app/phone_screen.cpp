#include "app/phone_screen.h"
#include <shellapi.h>
#include <shlobj.h>
#include <cwchar>
#include <cwctype>

namespace fi {

namespace {
bool is_discord_exe(const std::wstring& exe) {
  std::wstring e;
  for (wchar_t c : exe) e += wchar_t(std::towlower(c));
  return e == L"discord.exe" || e == L"discordptb.exe" || e == L"discordcanary.exe";
}
}  // namespace

HWND PhoneScreen::find_discord(bool& hidden) {
  struct Best {
    HWND hwnd = nullptr;
    bool visible = false;
    LONG area = 0;
  } best;
  EnumWindows(
      [](HWND h, LPARAM lp) -> BOOL {
        auto& b = *reinterpret_cast<Best*>(lp);
        if (GetWindow(h, GW_OWNER) || GetWindowTextLengthW(h) == 0) return TRUE;
        wchar_t cls[64];
        GetClassNameW(h, cls, 64);
        if (wcscmp(cls, L"Chrome_WidgetWin_1") != 0) return TRUE;  // Electron's main windows
        if (!is_discord_exe(describe(h).exe)) return TRUE;
        bool vis = IsWindowVisible(h) != 0;
        RECT r;
        GetWindowRect(h, &r);
        LONG area = (r.right - r.left) * (r.bottom - r.top);
        if (!b.hwnd || (vis && !b.visible) || (vis == b.visible && area > b.area)) b = {h, vis, area};
        return TRUE;
      },
      reinterpret_cast<LPARAM>(&best));
  hidden = best.hwnd && !best.visible;
  return best.hwnd;
}

void PhoneScreen::wake(void (*log)(const char* fmt, ...)) {
  bool hidden = false;
  HWND h = find_discord(hidden);
  if (h) {
    if (hidden || IsIconic(h)) {  // in the tray or minimised: it sends no pictures till it's shown
      ShowWindow(h, SW_SHOWNOACTIVATE);
      log("phone: Discord brought back%s", hidden ? " from the tray" : "");
    }
    next_look_ = 0;
    return;
  }
  if (now_ms() - last_launch_ < 20000) return;
  last_launch_ = now_ms();
  // The Discord installer's launcher: %LOCALAPPDATA%\Discord\Update.exe (PTB and Canary have their own folders).
  wchar_t* local = nullptr;
  if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local))) return;
  std::wstring base = local;
  CoTaskMemFree(local);
  const wchar_t* kinds[3][2] = {{L"Discord", L"Discord.exe"}, {L"DiscordPTB", L"DiscordPTB.exe"},
                                {L"DiscordCanary", L"DiscordCanary.exe"}};
  for (auto& k : kinds) {
    std::wstring update = base + L"\\" + k[0] + L"\\Update.exe";
    if (GetFileAttributesW(update.c_str()) == INVALID_FILE_ATTRIBUTES) continue;
    std::wstring args = std::wstring(L"--processStart ") + k[1];
    ShellExecuteW(nullptr, L"open", update.c_str(), args.c_str(), nullptr, SW_SHOWNOACTIVATE);
    log("phone: starting %s", narrow(k[0]).c_str());
    next_look_ = now_ms() + 1500;
    return;
  }
  log("phone: Discord isn't running and isn't installed in %%LOCALAPPDATA%%");
}

void PhoneScreen::update(void (*log)(const char* fmt, ...)) {
  fresh_ = false;
  if (hwnd_ && !IsWindow(hwnd_)) {
    log("phone: Discord's window closed");
    capture_.reset();
    hwnd_ = nullptr;
  }
  if (!hwnd_ && now_ms() >= next_look_) {
    next_look_ = now_ms() + 1000;
    bool hidden = false;
    HWND h = find_discord(hidden);
    if (h && !hidden) {
      hwnd_ = h;
      log("phone: on Discord (\"%s\")", narrow(describe(h).title).c_str());
    }
  }
  if (!hwnd_) return;
  if (!capture_) {
    if (IsIconic(hwnd_)) ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    try {
      capture_ = std::make_unique<WindowCapture>(device_, hwnd_, true);
    } catch (winrt::hresult_error const& e) {
      log("phone: can't capture Discord: 0x%08X", (unsigned)e.code().value);
      hwnd_ = nullptr;
      next_look_ = now_ms() + 3000;
      return;
    }
  }
  fresh_ = capture_->poll();
}

ID3D11ShaderResourceView* PhoneScreen::picture() const {
  if (!capture_ || !capture_->texture()) return nullptr;
  return capture_->srv(true);
}

float PhoneScreen::aspect() const {
  if (!capture_ || !capture_->width() || !capture_->height()) return 9.0f / 16.0f;
  return float(capture_->height()) / float(capture_->width());
}

}  // namespace fi
