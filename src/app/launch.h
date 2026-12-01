// Opening a program, folder, link or script for Milk (a shop's line, a thing in the city), and pinning the window
// it opens as a panel in front of her once it shows.
#pragma once
#include "common/desktop.h"
#include "core/room.h"
#include "core/shops.h"
#include <functional>
#include <set>
#include <string>
#include <vector>

namespace fi {

std::wstring expand_vars(const std::string& s);  // %APPDATA% and the like

struct Opened {
  bool ok = false;
  std::string error;    // why not, in words
  std::string command;  // what was run, for the log
  std::string exe;      // the program's file name, lower case ("devenv.exe"); empty for a link or a folder
  DWORD pid = 0;        // its process, when Windows says
};
// ShellExecute, through the script runners of launch_for (src/core/shops.h). Never shows Windows' own error box.
Opened shell_open(const ShopItem& item);

// The windows a launch brought: matched by its process or its program's name as soon as they show, or any new
// window after a moment (a link opens in a browser, a script in Windows Terminal). One window, one panel.
class PinWatch {
 public:
  std::function<std::vector<OpenWindow>()> open_windows;
  std::function<int(const OpenWindow&)> pin;
  std::function<void(const std::string&)> log;

  std::set<uint64_t> snapshot() const;  // the windows open now: take it before launching
  void expect(const std::string& name, const Opened& o, std::set<uint64_t> before);
  void tick(double now_ms);

 private:
  struct Pending {
    std::string name, exe;
    DWORD pid = 0;
    std::set<uint64_t> before;
    double at = 0;
  };
  std::vector<Pending> pending_;
  double polled_at_ = 0;
};

// A 32-bit picture (top row first) into an immutable sRGB texture.
winrt::com_ptr<ID3D11ShaderResourceView> make_picture(ID3D11Device* device, const uint32_t* bgra, int w, int h);

}  // namespace fi
