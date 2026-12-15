// Web pages as windows of FullImmersion's own, so a Claude artifact (or any page) can be pinned like a window.
//
// Each page is a borderless window holding an Edge WebView2, on a thread of its own (WebView2 wants a
// single-threaded apartment; the room's thread is multi-threaded for capture). The room then treats it exactly
// like any other window: captured with WGC, slid under the cursor so the mouse and keyboard reach it natively.
//
// The windows sit off the side of the desktop, out of your way when the room is hidden, and Chromium is told not
// to stop drawing them for being covered or out of sight (it would otherwise freeze them behind the room). They
// aren't on the taskbar. Sign-ins and cookies are kept in the data folder's web\ (sign in to claude.ai once).
#pragma once
#include <windows.h>
#include "core/radio.h"
#include <functional>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace fi {

class WebViews {
 public:
  struct Event {
    enum class Kind { Title, Url, NewWindow, Closed, Failed, Cookies } kind;
    HWND window = nullptr;
    std::string text;  // the title, the page's link, the link a page wanted opened, or what went wrong
    std::vector<WebCookie> cookies;  // Cookies: every cookie of the pages' profile (for the radios' sign-in)
  };

  WebViews() = default;
  ~WebViews();
  WebViews(const WebViews&) = delete;
  WebViews& operator=(const WebViews&) = delete;

  // Starts the thread and Edge (once). `profile`: the folder for sign-ins and cookies. False if it can't start.
  bool start(const std::wstring& profile, std::function<void(const std::string&)> log);
  bool started() const { return thread_.joinable(); }

  // A new window showing `url`, `w` x `h` physical pixels. Returns at once with its handle (the page loads
  // behind it), or nullptr.
  HWND open(const std::string& url, int w, int h);
  void navigate(HWND window, const std::string& url);
  void reload(HWND window);
  void back(HWND window);
  void resize(HWND window, int w, int h);
  void close(HWND window);
  void cookies(HWND window);  // the profile's cookies, as a Cookies event soon (from that page's view)
  bool owns(HWND window) const;

  std::vector<Event> take_events();  // what happened since last asked (called on the room's thread)

  struct Shared;  // what the two threads share (web_views.cpp)

 private:
  void run();
  std::shared_ptr<Shared> s_;
  std::thread thread_;
};

}  // namespace fi
