// FullImmersion: live editing, the watching and the swap (see live_edit.h).
#include "app/live_edit.h"

#include <windows.h>
#include <shellapi.h>

#include <cstdlib>
#include <fstream>
#include <iterator>

namespace fi {

std::string file_signature(const std::wstring& pattern) {
  std::string sig;
  WIN32_FIND_DATAW fd;
  HANDLE h = FindFirstFileW(pattern.c_str(), &fd);
  if (h == INVALID_HANDLE_VALUE) return sig;
  do {
    if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
    char buf[64];
    snprintf(buf, sizeof buf, "|%lu:%lu:%lu:%lu:", fd.nFileSizeHigh, fd.nFileSizeLow, fd.ftLastWriteTime.dwHighDateTime,
             fd.ftLastWriteTime.dwLowDateTime);
    sig += buf;
    for (const wchar_t* c = fd.cFileName; *c; ++c) sig += char(*c & 0x7f);
  } while (FindNextFileW(h, &fd));
  FindClose(h);
  return sig;
}

void FileWatch::add(std::wstring pattern, std::function<void()> changed) {
  Item it{std::move(pattern), std::move(changed), {}};
  it.settling.look(file_signature(it.pattern));  // what's there now is what was loaded
  items_.push_back(std::move(it));
}

void FileWatch::poll(double now_ms) {
  if (now_ms - checked_ < 1000) return;
  checked_ = now_ms;
  for (auto& it : items_)
    if (it.settling.look(file_signature(it.pattern))) it.changed();
}

namespace swap {
namespace {

std::vector<std::wstring>& args() {
  static std::vector<std::wstring> a = [] {
    std::vector<std::wstring> v;
    int n = 0;
    LPWSTR* w = CommandLineToArgvW(GetCommandLineW(), &n);
    for (int i = 1; i < n; ++i) v.push_back(w[i]);
    LocalFree(w);
    return v;
  }();
  return a;
}

std::wstring arg_after(const wchar_t* name) {
  auto& a = args();
  for (size_t i = 0; i + 1 < a.size(); ++i)
    if (a[i] == name) return a[i + 1];
  return L"";
}

bool has(const wchar_t* name) {
  for (auto& s : args())
    if (s == name) return true;
  return false;
}

std::wstring own_path() {
  wchar_t buf[MAX_PATH];
  DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
  return std::wstring(buf, n);
}

std::wstring folder_of(const std::wstring& p) {
  auto cut = p.find_last_of(L"\\/");
  return cut == std::wstring::npos ? L"." : p.substr(0, cut);
}

// One argument as Windows' own parser reads it back (backslashes before a quote doubled).
std::wstring quoted(const std::wstring& s) {
  if (!s.empty() && s.find_first_of(L" \t\"") == std::wstring::npos) return s;
  std::wstring out = L"\"";
  size_t slashes = 0;
  for (wchar_t c : s) {
    if (c == L'\\') {
      ++slashes;
      continue;
    }
    out.append(c == L'"' ? slashes * 2 + 1 : slashes, L'\\');
    slashes = 0;
    out += c;
  }
  out.append(slashes * 2, L'\\');
  return out + L"\"";
}

bool start(const std::wstring& exe, const std::vector<std::wstring>& with) {
  std::wstring cmd = quoted(exe);
  for (auto& a : with) cmd += L" " + quoted(a);
  STARTUPINFOW si{sizeof si};
  PROCESS_INFORMATION pi{};
  if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return false;
  // The room comes up over everything: it may take the foreground from this run, which is closing.
  AllowSetForegroundWindow(pi.dwProcessId);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  return true;
}

// Copies no longer running (a running exe can't be deleted, so those stay).
void clear_old_copies(const std::wstring& run) {
  WIN32_FIND_DATAW fd;
  HANDLE h = FindFirstFileW((run + L"\\*").c_str(), &fd);
  if (h == INVALID_HANDLE_VALUE) return;
  do {
    std::wstring n = fd.cFileName;
    if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || n == L"." || n == L"..") continue;
    std::wstring d = run + L"\\" + n;
    WIN32_FIND_DATAW f2;
    HANDLE h2 = FindFirstFileW((d + L"\\*").c_str(), &f2);
    if (h2 != INVALID_HANDLE_VALUE) {
      do
        if (!(f2.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) DeleteFileW((d + L"\\" + f2.cFileName).c_str());
      while (FindNextFileW(h2, &f2));
      FindClose(h2);
    }
    RemoveDirectoryW(d.c_str());
  } while (FindNextFileW(h, &fd));
  FindClose(h);
}

Settling g_exe;
bool g_pending = false;
double g_checked = -1e9;

}  // namespace

bool is_copy() { return has(L"--shadow-of"); }

std::wstring home_exe() {
  std::wstring h = arg_after(L"--shadow-of");
  return h.empty() ? own_path() : h;
}

bool start_copy() {
  if (is_copy() || has(L"--headless") || has(L"--capture-check") || has(L"--no-live")) return false;
  wchar_t env[8];
  if (GetEnvironmentVariableW(L"FI_NO_LIVE", env, 8) > 0) return false;
  wchar_t local[MAX_PATH];
  DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
  if (n == 0 || n >= MAX_PATH) return false;
  std::wstring run = std::wstring(local) + L"\\FullImmersion";
  CreateDirectoryW(run.c_str(), nullptr);
  run += L"\\run";
  CreateDirectoryW(run.c_str(), nullptr);
  clear_old_copies(run);
  std::wstring me = own_path(), from = folder_of(me);
  std::wstring to = run + L"\\" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64());
  if (!CreateDirectoryW(to.c_str(), nullptr)) return false;
  std::wstring name = me.substr(from.size() + 1);
  if (!CopyFileW(me.c_str(), (to + L"\\" + name).c_str(), FALSE)) return false;
  // Its DLLs (the OpenXR loader) beside it, as beside the build's.
  WIN32_FIND_DATAW fd;
  HANDLE h = FindFirstFileW((from + L"\\*.dll").c_str(), &fd);
  if (h != INVALID_HANDLE_VALUE) {
    do CopyFileW((from + L"\\" + fd.cFileName).c_str(), (to + L"\\" + fd.cFileName).c_str(), FALSE);
    while (FindNextFileW(h, &fd));
    FindClose(h);
  }
  std::vector<std::wstring> with = args();
  with.push_back(L"--shadow-of");
  with.push_back(me);
  return start(to + L"\\" + name, with);
}

void wait_for_previous() {
  std::wstring pid = arg_after(L"--after");
  if (pid.empty()) return;
  if (HANDLE p = OpenProcess(SYNCHRONIZE, FALSE, DWORD(_wtoi(pid.c_str())))) {
    WaitForSingleObject(p, 20000);
    CloseHandle(p);
  }
}

bool rebuilt(double now_ms) {
  if (!is_copy()) return false;
  if (now_ms - g_checked < 1000) return g_pending;
  g_checked = now_ms;
  if (g_exe.look(file_signature(home_exe()))) g_pending = true;
  if (!g_pending) return false;
  // Settled, but the linker (or a copy) may still hold it open to write: only when nobody does.
  HANDLE f = CreateFileW(home_exe().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
  if (f == INVALID_HANDLE_VALUE) return false;
  LARGE_INTEGER size{};
  GetFileSizeEx(f, &size);
  CloseHandle(f);
  return size.QuadPart > 64 * 1024;  // half a file, or an empty one a failed link left, is never started
}

bool hand_over(const Handover& h, const std::wstring& data_dir) {
  {
    std::ofstream f(data_dir + L"\\handover.txt", std::ios::binary | std::ios::trunc);
    f << h.to_text();
  }
  std::vector<std::wstring> with = own_args(args());
  with.push_back(L"--after");
  with.push_back(std::to_wstring(GetCurrentProcessId()));
  if (start(home_exe(), with)) return true;
  DeleteFileW((data_dir + L"\\handover.txt").c_str());
  g_pending = false;  // it wouldn't start: wait for the next build
  return false;
}

bool take_handover(const std::wstring& data_dir, Handover* out) {
  if (arg_after(L"--after").empty()) return false;
  std::wstring p = data_dir + L"\\handover.txt";
  std::ifstream f(p, std::ios::binary);
  if (!f) return false;
  std::string s((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  f.close();
  DeleteFileW(p.c_str());
  return Handover::from_text(s, out);
}

}  // namespace swap
}  // namespace fi
