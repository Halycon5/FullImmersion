#include "app/launch.h"
#include <shellapi.h>
#include <algorithm>
#include <cctype>

namespace fi {

namespace {

constexpr double kPendingMs = 20000, kAnyNewAfterMs = 1200, kPollMs = 400;

std::string lower(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}

std::string why(DWORD e, const std::string& what) {
  switch (e) {
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND: return what + " isn't there";
    case ERROR_CANCELLED: return "cancelled";
    case ERROR_NO_ASSOCIATION: return "nothing on this PC opens " + what;
    case ERROR_ACCESS_DENIED: return "Windows said no (access denied)";
    default: break;
  }
  wchar_t* msg = nullptr;
  FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
                 e, 0, (LPWSTR)&msg, 0, nullptr);
  std::string s = msg ? narrow(msg) : "error " + std::to_string(e);
  LocalFree(msg);
  while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == '.')) s.pop_back();
  return s;
}

}  // namespace

std::wstring expand_vars(const std::string& s) {
  std::wstring w = widen(s);
  if (w.find(L'%') == std::wstring::npos) return w;
  DWORD n = ExpandEnvironmentStringsW(w.c_str(), nullptr, 0);
  if (!n) return w;
  std::wstring out(n, L'\0');
  ExpandEnvironmentStringsW(w.c_str(), out.data(), n);
  out.resize(n - 1);
  return out;
}

Opened shell_open(const ShopItem& item) {
  Opened o;
  std::string run = narrow(expand_vars(item.run));
  ShopItem it = item;
  it.args = narrow(expand_vars(item.args));
  it.dir = narrow(expand_vars(item.dir));
  Launch l = launch_for(it, run);
  o.command = l.file + (l.params.empty() ? "" : " " + l.params);

  std::wstring file = widen(l.file), params = widen(l.params), dir = widen(l.dir), verb = widen(l.verb);
  SHELLEXECUTEINFOW sei{sizeof sei};
  sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC;
  sei.lpVerb = verb.c_str();
  sei.lpFile = file.c_str();
  sei.lpParameters = params.empty() ? nullptr : params.c_str();
  sei.lpDirectory = dir.empty() ? nullptr : dir.c_str();
  sei.nShow = SW_SHOWNORMAL;
  if (!ShellExecuteExW(&sei)) {
    o.error = why(GetLastError(), run);
    return o;
  }
  o.ok = true;
  if (sei.hProcess) {
    o.pid = GetProcessId(sei.hProcess);
    CloseHandle(sei.hProcess);
  }
  std::string f = lower(l.file);
  auto cut = f.find_last_of("\\/");
  o.exe = cut == std::string::npos ? f : f.substr(cut + 1);
  if (o.exe.size() < 4 || o.exe.substr(o.exe.size() - 4) != ".exe") o.exe.clear();  // a link, a folder, a shortcut
  return o;
}

std::set<uint64_t> PinWatch::snapshot() const {
  std::set<uint64_t> s;
  if (open_windows)
    for (auto& w : open_windows()) s.insert(w.window);
  return s;
}

void PinWatch::expect(const std::string& name, const Opened& o, std::set<uint64_t> before) {
  if (!o.ok || !pin) return;
  pending_.push_back({name, o.exe, o.pid, std::move(before), now_ms()});
}

void PinWatch::tick(double now) {
  pending_.erase(std::remove_if(pending_.begin(), pending_.end(), [&](auto& p) { return now - p.at > kPendingMs; }),
                 pending_.end());
  if (pending_.empty() || now - polled_at_ < kPollMs || !open_windows) return;
  polled_at_ = now;
  auto wins = open_windows();
  for (auto p = pending_.begin(); p != pending_.end();) {
    const OpenWindow* found = nullptr;
    const OpenWindow* any = nullptr;
    for (auto& w : wins) {
      if (p->before.count(w.window)) continue;
      DWORD wpid = 0;
      GetWindowThreadProcessId((HWND)(uintptr_t)w.window, &wpid);
      if ((p->pid && wpid == p->pid) || (!p->exe.empty() && lower(w.exe) == p->exe)) {
        found = &w;
        break;
      }
      if (!any) any = &w;
    }
    if (!found && any && now - p->at > kAnyNewAfterMs) found = any;
    if (found) {
      int i = pin(*found);
      if (log) log(p->name + " opened \"" + found->title + "\"" + (i >= 0 ? ", pinned in front of you" : ""));
      for (auto& q : pending_) q.before.insert(found->window);
      p = pending_.erase(p);
    } else {
      ++p;
    }
  }
}

winrt::com_ptr<ID3D11ShaderResourceView> make_picture(ID3D11Device* device, const uint32_t* bgra, int w, int h) {
  D3D11_TEXTURE2D_DESC td{};
  td.Width = UINT(w);
  td.Height = UINT(h);
  td.MipLevels = 1;
  td.ArraySize = 1;
  td.Format = DXGI_FORMAT_B8G8R8A8_TYPELESS;
  td.SampleDesc.Count = 1;
  td.Usage = D3D11_USAGE_IMMUTABLE;
  td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
  D3D11_SUBRESOURCE_DATA sd{bgra, UINT(w * 4), 0};
  winrt::com_ptr<ID3D11Texture2D> tex;
  winrt::com_ptr<ID3D11ShaderResourceView> srv;
  if (FAILED(device->CreateTexture2D(&td, &sd, tex.put()))) return nullptr;
  D3D11_SHADER_RESOURCE_VIEW_DESC vd{};
  vd.Format = DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;  // GDI's colours are sRGB
  vd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
  vd.Texture2D.MipLevels = 1;
  if (FAILED(device->CreateShaderResourceView(tex.get(), &vd, srv.put()))) return nullptr;
  return srv;
}

}  // namespace fi
