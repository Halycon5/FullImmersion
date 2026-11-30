#include "common/capture_watch.h"
#include "common/desktop.h"
#include <tlhelp32.h>
#include <algorithm>
#include <cwctype>
#include <iterator>

namespace fi {

namespace {

constexpr const wchar_t* kStore = L"Software\\Microsoft\\Windows\\CurrentVersion\\CapabilityAccessManager\\ConsentStore\\";
// Both are written when a program captures: the first for any capture it asked for, the second when it also
// asked to drop the yellow border.
constexpr const wchar_t* kCapabilities[] = {L"graphicsCaptureProgrammatic", L"graphicsCaptureWithoutBorder"};

uint64_t read_qword(HKEY key, const wchar_t* name) {
  uint64_t v = 0;
  DWORD size = sizeof v, type = 0;
  if (RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<BYTE*>(&v), &size) != ERROR_SUCCESS ||
      type != REG_QWORD)
    return 0;
  return v;
}

// Every subkey of `path` that has the times in it.
void read_apps(const std::wstring& path, std::vector<CaptureUse>& out) {
  HKEY root;
  if (RegOpenKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, KEY_READ, &root) != ERROR_SUCCESS) return;
  wchar_t name[512];
  for (DWORD i = 0;; ++i) {
    DWORD len = 512;
    if (RegEnumKeyExW(root, i, name, &len, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
    if (std::wstring_view(name) == L"NonPackaged") continue;  // read on its own
    HKEY app;
    if (RegOpenKeyExW(root, name, 0, KEY_READ, &app) != ERROR_SUCCESS) continue;
    CaptureUse u;
    u.key = narrow(name);
    u.started = read_qword(app, L"LastUsedTimeStart");
    u.stopped = read_qword(app, L"LastUsedTimeStop");
    RegCloseKey(app);
    if (u.started) out.push_back(std::move(u));
  }
  RegCloseKey(root);
}

// The full paths of every program running now, in the consent store's spelling ('#' for '\\', lower case).
std::vector<std::string> running_paths() {
  std::vector<std::string> out;
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snap == INVALID_HANDLE_VALUE) return out;
  PROCESSENTRY32W pe{sizeof pe};
  for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
    if (!p) continue;
    wchar_t buf[MAX_PATH * 2];
    DWORD len = DWORD(std::size(buf));
    if (QueryFullProcessImageNameW(p, 0, buf, &len)) {
      std::wstring w(buf, len);
      for (auto& c : w) c = c == L'\\' ? L'#' : wchar_t(std::towlower(c));
      out.push_back(narrow(w));
    }
    CloseHandle(p);
  }
  CloseHandle(snap);
  return out;
}

uint64_t filetime_now() {
  FILETIME ft;
  GetSystemTimeAsFileTime(&ft);
  return (uint64_t(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
}

}  // namespace

CaptureWatch::CaptureWatch() {
  wchar_t buf[MAX_PATH];
  GetModuleFileNameW(nullptr, buf, MAX_PATH);
  self_ = narrow(buf);
}

std::vector<CaptureUse> CaptureWatch::read_all() const {
  std::vector<CaptureUse> all;
  for (const wchar_t* cap : kCapabilities) {
    std::wstring base = std::wstring(kStore) + cap;
    read_apps(base, all);
    read_apps(base + L"\\NonPackaged", all);
  }
  // A record never stopped counts only while its program is running: a program (by its path) has to be running
  // now; a packaged app, whose processes we can't match by path, has to have started within the last 12 hours.
  std::vector<std::string> running;
  bool looked = false;
  uint64_t now = filetime_now();
  for (CaptureUse& u : all) {
    if (!(u.started && u.stopped < u.started)) continue;
    if (u.key.find('#') != std::string::npos) {
      if (!looked) running = running_paths(), looked = true;
      std::string k = u.key;
      for (auto& c : k) c = char(std::tolower((unsigned char)c));
      u.running = std::find(running.begin(), running.end(), k) != running.end();
    } else {
      u.running = now > u.started && now - u.started < 12ull * 3600 * 10000000;
    }
  }
  return all;
}

const std::vector<std::string>& CaptureWatch::poll(double now_ms) {
  if (now_ms - read_at_ < 1000) return names_;
  read_at_ = now_ms;
  names_ = capturing_now(read_all(), self_);
  return names_;
}

}  // namespace fi
