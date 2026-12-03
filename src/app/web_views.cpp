#include "app/web_views.h"
#include "common/desktop.h"
#include <shobjidl.h>
#include <wrl.h>
#include <WebView2.h>
#include <WebView2EnvironmentOptions.h>
#include <map>

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

namespace fi {

namespace {

constexpr UINT kOpen = WM_APP + 1, kNavigate = WM_APP + 2, kReload = WM_APP + 3, kBack = WM_APP + 4,
               kResize = WM_APP + 5, kClose = WM_APP + 6, kCookies = WM_APP + 7;
// Chromium stops drawing a window it thinks is covered or hidden; behind the room, every page would freeze.
constexpr const wchar_t* kBrowserArgs =
    L"--disable-features=CalculateNativeWinOcclusion --disable-backgrounding-occluded-windows "
    L"--disable-renderer-backgrounding --disable-background-timer-throttling";

struct OpenRequest {
  std::string url;
  int w = 1280, h = 860;
  HWND made = nullptr;
};

std::string utf8(LPCWSTR s) { return s ? narrow(s) : std::string(); }

}  // namespace

struct WebViews::Shared {
  mutable std::mutex m;
  std::set<HWND> windows;
  std::vector<Event> events;
  std::function<void(const std::string&)> log;
  std::wstring profile;
  HWND dispatcher = nullptr;
  HANDLE ready = nullptr;  // set once the thread's dispatcher is up (or failed)

  void push(Event e) {
    std::lock_guard<std::mutex> l(m);
    events.push_back(std::move(e));
  }
  void say(const std::string& s) {
    if (log) log("web: " + s);
  }
};

// Everything below runs on the web thread.
namespace {

struct Host {
  HWND hwnd = nullptr;
  ComPtr<ICoreWebView2Controller> ctl;
  ComPtr<ICoreWebView2> view;
  std::string pending;  // the first page, until Edge is ready
};

struct Thread {
  WebViews::Shared* s = nullptr;
  ComPtr<ICoreWebView2Environment> env;
  bool env_failed = false;
  std::map<HWND, Host*> hosts;
  ComPtr<ITaskbarList> taskbar;
};
thread_local Thread* t_ = nullptr;

void fit(Host& h) {
  if (!h.ctl) return;
  RECT r;
  GetClientRect(h.hwnd, &r);
  h.ctl->put_Bounds(r);
}

void attach(Host& host) {
  Thread& t = *t_;
  HWND hwnd = host.hwnd;
  HRESULT hr = t.env->CreateCoreWebView2Controller(
      hwnd, Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                [hwnd](HRESULT hr, ICoreWebView2Controller* c) -> HRESULT {
                  Thread& t = *t_;
                  auto it = t.hosts.find(hwnd);
                  if (it == t.hosts.end()) {  // closed while Edge was getting ready
                    if (c) c->Close();
                    return S_OK;
                  }
                  Host& h = *it->second;
                  if (FAILED(hr) || !c) {
                    t.s->say("a page's view couldn't be made: " + std::to_string(unsigned(hr)));
                    t.s->push({WebViews::Event::Kind::Failed, hwnd, "Edge couldn't make the page's view"});
                    return S_OK;
                  }
                  h.ctl = c;
                  h.ctl->get_CoreWebView2(&h.view);
                  h.ctl->put_IsVisible(TRUE);
                  fit(h);
                  ComPtr<ICoreWebView2Settings> st;
                  if (SUCCEEDED(h.view->get_Settings(&st))) st->put_IsStatusBarEnabled(FALSE);
                  EventRegistrationToken tok;
                  h.view->add_DocumentTitleChanged(
                      Callback<ICoreWebView2DocumentTitleChangedEventHandler>(
                          [hwnd](ICoreWebView2* v, IUnknown*) -> HRESULT {
                            LPWSTR title = nullptr;
                            if (SUCCEEDED(v->get_DocumentTitle(&title)) && title) {
                              SetWindowTextW(hwnd, title);
                              t_->s->push({WebViews::Event::Kind::Title, hwnd, utf8(title)});
                              CoTaskMemFree(title);
                            }
                            return S_OK;
                          })
                          .Get(),
                      &tok);
                  h.view->add_SourceChanged(Callback<ICoreWebView2SourceChangedEventHandler>(
                                                [hwnd](ICoreWebView2* v, ICoreWebView2SourceChangedEventArgs*) -> HRESULT {
                                                  LPWSTR src = nullptr;
                                                  if (SUCCEEDED(v->get_Source(&src)) && src) {
                                                    t_->s->push({WebViews::Event::Kind::Url, hwnd, utf8(src)});
                                                    CoTaskMemFree(src);
                                                  }
                                                  return S_OK;
                                                })
                                                .Get(),
                                            &tok);
                  // A link that wants a new window: the room opens it on a panel of its own.
                  h.view->add_NewWindowRequested(
                      Callback<ICoreWebView2NewWindowRequestedEventHandler>(
                          [hwnd](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* a) -> HRESULT {
                            LPWSTR uri = nullptr;
                            if (SUCCEEDED(a->get_Uri(&uri)) && uri) {
                              std::string u = utf8(uri);
                              CoTaskMemFree(uri);
                              if (u.rfind("http", 0) == 0) {  // sign-in popups and the like stay Edge's own
                                a->put_Handled(TRUE);
                                t_->s->push({WebViews::Event::Kind::NewWindow, hwnd, u});
                              }
                            }
                            return S_OK;
                          })
                          .Get(),
                      &tok);
                  h.view->add_NavigationCompleted(
                      Callback<ICoreWebView2NavigationCompletedEventHandler>(
                          [](ICoreWebView2* v, ICoreWebView2NavigationCompletedEventArgs* a) -> HRESULT {
                            BOOL ok = TRUE;
                            a->get_IsSuccess(&ok);
                            if (!ok) {
                              COREWEBVIEW2_WEB_ERROR_STATUS st{};
                              a->get_WebErrorStatus(&st);
                              LPWSTR src = nullptr;
                              v->get_Source(&src);
                              t_->s->say("didn't load " + utf8(src) + " (error " + std::to_string(int(st)) + ")");
                              if (src) CoTaskMemFree(src);
                            }
                            return S_OK;
                          })
                          .Get(),
                      &tok);
                  h.view->add_ProcessFailed(Callback<ICoreWebView2ProcessFailedEventHandler>(
                                                [](ICoreWebView2* v, ICoreWebView2ProcessFailedEventArgs* a) -> HRESULT {
                                                  COREWEBVIEW2_PROCESS_FAILED_KIND k{};
                                                  a->get_ProcessFailedKind(&k);
                                                  t_->s->say("a page's process failed (" + std::to_string(int(k)) + "): reloading");
                                                  if (k == COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_UNRESPONSIVE ||
                                                      k == COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_EXITED)
                                                    v->Reload();
                                                  return S_OK;
                                                })
                                                .Get(),
                                            &tok);
                  if (!h.pending.empty()) h.view->Navigate(widen(h.pending).c_str());
                  h.pending.clear();
                  return S_OK;
                })
                .Get());
  if (FAILED(hr)) t.s->say("CreateCoreWebView2Controller failed: " + std::to_string(unsigned(hr)));
}

LRESULT CALLBACK page_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  Host* h = reinterpret_cast<Host*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  switch (msg) {
    case WM_SIZE:
      if (h) fit(*h);
      return 0;
    case WM_MOVE:  // slid under the cursor: Edge's popups (menus, pickers) open where the page now is
      if (h && h->ctl) h->ctl->NotifyParentWindowPositionChanged();
      break;
    case WM_SETFOCUS:
      if (h && h->ctl) h->ctl->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
      return 0;
    case kNavigate: {
      std::unique_ptr<std::string> url(reinterpret_cast<std::string*>(lp));
      if (h && h->view) h->view->Navigate(widen(*url).c_str());
      else if (h) h->pending = *url;
      return 0;
    }
    case kReload:
      if (h && h->view) h->view->Reload();
      return 0;
    case kBack:
      if (h && h->view) {
        BOOL can = FALSE;
        if (SUCCEEDED(h->view->get_CanGoBack(&can)) && can) h->view->GoBack();
      }
      return 0;
    case kCookies: {
      ComPtr<ICoreWebView2_2> v2;
      ComPtr<ICoreWebView2CookieManager> jar;
      if (!h || !h->view || FAILED(h->view.As(&v2)) || FAILED(v2->get_CookieManager(&jar))) return 0;
      jar->GetCookies(
          L"", Callback<ICoreWebView2GetCookiesCompletedHandler>([hwnd](HRESULT hr, ICoreWebView2CookieList* list) -> HRESULT {
                 if (FAILED(hr) || !list) return S_OK;
                 WebViews::Event e{WebViews::Event::Kind::Cookies, hwnd, ""};
                 UINT n = 0;
                 list->get_Count(&n);
                 for (UINT i = 0; i < n; ++i) {
                   ComPtr<ICoreWebView2Cookie> c;
                   if (FAILED(list->GetValueAtIndex(i, &c)) || !c) continue;
                   WebCookie w;
                   LPWSTR str = nullptr;
                   if (SUCCEEDED(c->get_Name(&str)) && str) w.name = utf8(str), CoTaskMemFree(str), str = nullptr;
                   if (SUCCEEDED(c->get_Value(&str)) && str) w.value = utf8(str), CoTaskMemFree(str), str = nullptr;
                   if (SUCCEEDED(c->get_Domain(&str)) && str) w.domain = utf8(str), CoTaskMemFree(str), str = nullptr;
                   if (SUCCEEDED(c->get_Path(&str)) && str) w.path = utf8(str), CoTaskMemFree(str), str = nullptr;
                   BOOL b = FALSE;
                   if (SUCCEEDED(c->get_IsSecure(&b))) w.secure = b;
                   if (SUCCEEDED(c->get_IsSession(&b))) w.session = b;
                   double exp = 0;
                   if (SUCCEEDED(c->get_Expires(&exp))) w.expires = exp;
                   e.cookies.push_back(std::move(w));
                 }
                 t_->s->push(std::move(e));
                 return S_OK;
               }).Get());
      return 0;
    }
    case kResize:
      SetWindowPos(hwnd, nullptr, 0, 0, int(wp), int(lp), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
      return 0;
    case kClose:
    case WM_CLOSE:
      DestroyWindow(hwnd);
      return 0;
    case WM_DESTROY:
      if (h && h->ctl) h->ctl->Close();
      if (h) {
        h->view.Reset();
        h->ctl.Reset();
      }
      break;
    case WM_NCDESTROY: {
      if (t_) {
        t_->hosts.erase(hwnd);
        {
          std::lock_guard<std::mutex> l(t_->s->m);
          t_->s->windows.erase(hwnd);
        }
        t_->s->push({WebViews::Event::Kind::Closed, hwnd, {}});
      }
      delete h;
      SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
      break;
    }
    default: break;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

HWND make_page(const OpenRequest& r) {
  Thread& t = *t_;
  // Off the left of the desktop: the room slides it under the cursor when you point at it, and puts it back.
  int x = GetSystemMetrics(SM_XVIRTUALSCREEN) - r.w - 400, y = GetSystemMetrics(SM_YVIRTUALSCREEN);
  HWND hwnd = CreateWindowExW(0, L"FullImmersionWebPage", L"FullImmersion web page", WS_POPUP | WS_CLIPCHILDREN, x,
                              y, r.w, r.h, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
  if (!hwnd) return nullptr;
  auto* h = new Host;
  h->hwnd = hwnd;
  h->pending = r.url;
  SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(h));
  t.hosts[hwnd] = h;
  {
    std::lock_guard<std::mutex> l(t.s->m);
    t.s->windows.insert(hwnd);
  }
  ShowWindow(hwnd, SW_SHOWNOACTIVATE);
  SetWindowPos(hwnd, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);  // under your own windows
  if (t.taskbar) t.taskbar->DeleteTab(hwnd);  // not one of your windows on the taskbar
  if (t.env) attach(*h);
  return hwnd;
}

LRESULT CALLBACK dispatch_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == kOpen) {
    auto* r = reinterpret_cast<OpenRequest*>(lp);
    r->made = make_page(*r);
    return r->made ? 1 : 0;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace

bool WebViews::start(const std::wstring& profile, std::function<void(const std::string&)> log) {
  if (started()) return true;
  LPWSTR version = nullptr;
  if (FAILED(GetAvailableCoreWebView2BrowserVersionString(nullptr, &version)) || !version) {
    if (log) log("web: Edge WebView2 isn't installed, so web pages can't be shown (get it from Microsoft: "
                 "\"WebView2 Runtime\")");
    return false;
  }
  if (log) log("web: Edge WebView2 " + narrow(version));
  CoTaskMemFree(version);
  s_ = std::make_shared<Shared>();
  s_->log = std::move(log);
  s_->profile = profile;
  s_->ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  thread_ = std::thread([this] { run(); });
  WaitForSingleObject(s_->ready, 5000);
  CloseHandle(s_->ready);
  s_->ready = nullptr;
  if (!s_->dispatcher) {
    s_->say("the web thread didn't start");
    return false;
  }
  return true;
}

void WebViews::run() {
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  Thread t;
  t.s = s_.get();
  t_ = &t;
  HINSTANCE inst = GetModuleHandleW(nullptr);
  WNDCLASSEXW wc{sizeof wc};
  wc.lpfnWndProc = dispatch_proc;
  wc.hInstance = inst;
  wc.lpszClassName = L"FullImmersionWebDispatch";
  RegisterClassExW(&wc);
  WNDCLASSEXW pc{sizeof pc};
  pc.lpfnWndProc = page_proc;
  pc.hInstance = inst;
  pc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  pc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
  pc.lpszClassName = L"FullImmersionWebPage";
  RegisterClassExW(&pc);
  if (SUCCEEDED(CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&t.taskbar))))
    t.taskbar->HrInit();
  s_->dispatcher = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, inst, nullptr);
  SetEvent(s_->ready);
  if (!s_->dispatcher) {
    CoUninitialize();
    return;
  }

  auto options = Microsoft::WRL::Make<CoreWebView2EnvironmentOptions>();
  options->put_AdditionalBrowserArguments(kBrowserArgs);
  HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(
      nullptr, s_->profile.c_str(), options.Get(),
      Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
          [](HRESULT hr, ICoreWebView2Environment* env) -> HRESULT {
            Thread& t = *t_;
            if (FAILED(hr) || !env) {
              t.env_failed = true;
              t.s->say("Edge didn't start: " + std::to_string(unsigned(hr)));
              t.s->push({WebViews::Event::Kind::Failed, nullptr, "Edge WebView2 didn't start"});
              return S_OK;
            }
            t.env = env;
            t.s->say("Edge ready");
            for (auto& [hwnd, h] : t.hosts)
              if (!h->ctl) attach(*h);
            return S_OK;
          })
          .Get());
  if (FAILED(hr)) s_->say("CreateCoreWebView2EnvironmentWithOptions failed: " + std::to_string(unsigned(hr)));

  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  std::vector<HWND> left;
  for (auto& [hwnd, h] : t.hosts) left.push_back(hwnd);
  for (HWND w : left) DestroyWindow(w);
  DestroyWindow(s_->dispatcher);
  t.env.Reset();
  t.taskbar.Reset();
  t_ = nullptr;
  CoUninitialize();
}

WebViews::~WebViews() {
  if (!thread_.joinable()) return;
  if (s_->dispatcher) {
    DWORD id = GetWindowThreadProcessId(s_->dispatcher, nullptr);
    PostThreadMessageW(id, WM_QUIT, 0, 0);
  }
  thread_.join();
}

HWND WebViews::open(const std::string& url, int w, int h) {
  if (!started() || !s_->dispatcher) return nullptr;
  OpenRequest r{url, w, h, nullptr};
  DWORD_PTR result = 0;
  if (!SendMessageTimeoutW(s_->dispatcher, kOpen, 0, reinterpret_cast<LPARAM>(&r), SMTO_NORMAL, 5000, &result))
    return nullptr;
  return r.made;
}

void WebViews::navigate(HWND window, const std::string& url) {
  if (!owns(window)) return;
  auto* s = new std::string(url);
  if (!PostMessageW(window, kNavigate, 0, reinterpret_cast<LPARAM>(s))) delete s;
}
void WebViews::reload(HWND window) {
  if (owns(window)) PostMessageW(window, kReload, 0, 0);
}
void WebViews::back(HWND window) {
  if (owns(window)) PostMessageW(window, kBack, 0, 0);
}
void WebViews::resize(HWND window, int w, int h) {
  if (owns(window)) PostMessageW(window, kResize, WPARAM(w), LPARAM(h));
}
void WebViews::cookies(HWND window) {
  if (owns(window)) PostMessageW(window, kCookies, 0, 0);
}
void WebViews::close(HWND window) {
  if (owns(window)) PostMessageW(window, kClose, 0, 0);
}

bool WebViews::owns(HWND window) const {
  if (!s_) return false;
  std::lock_guard<std::mutex> l(s_->m);
  return s_->windows.count(window) > 0;
}

std::vector<WebViews::Event> WebViews::take_events() {
  std::vector<Event> out;
  if (!s_) return out;
  std::lock_guard<std::mutex> l(s_->m);
  out.swap(s_->events);
  return out;
}

}  // namespace fi
