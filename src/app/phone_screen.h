// What's on your phone: the Discord desktop app's window, found (or started, or brought back from the tray) and
// captured live. The phone's pose is src/core/phone.h; using the window goes through Passthrough like any panel.
#pragma once
#include "common/capture.h"
#include <memory>
#include <string>

namespace fi {

class PhoneScreen {
 public:
  explicit PhoneScreen(ID3D11Device* device) : device_(device) {}
  // Each frame while the phone is out: finds the window if it hasn't got one (every second or so), and takes
  // its newest picture. `log` gets a line when something changes.
  void update(void (*log)(const char* fmt, ...));
  // The phone's been pulled out: Discord is brought up if it's in the tray or minimised, or started if it
  // isn't running (at most every 20 s).
  void wake(void (*log)(const char* fmt, ...));
  void sleep() { capture_.reset(); }  // put away: no capture running for nothing

  HWND window() const { return hwnd_; }
  ID3D11ShaderResourceView* picture() const;  // sRGB view, or null while there's nothing to show
  UINT width() const { return capture_ ? capture_->width() : 0; }
  UINT height() const { return capture_ ? capture_->height() : 0; }
  bool fresh() const { return fresh_; }  // a new picture this frame
  float aspect() const;                  // the window's height / width (9:16 until there's a picture)

  // Discord's main window, if it's running: visible ones first, then hidden ones (in the tray).
  static HWND find_discord(bool& hidden);

 private:
  ID3D11Device* device_;
  HWND hwnd_ = nullptr;
  std::unique_ptr<WindowCapture> capture_;
  bool fresh_ = false;
  double next_look_ = 0, last_launch_ = -1e9;
};

}  // namespace fi
