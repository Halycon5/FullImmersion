#include "app/shops_app.h"
#include <shellapi.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cwctype>
#include <fstream>
#include <sstream>

namespace fi {

namespace {

constexpr float kBoardWidth = 1.5f;  // metres
constexpr double kCheckMs = 2000, kSaidMs = 6000, kPendingMs = 20000, kAnyNewAfterMs = 1200;

std::wstring expand(const std::string& s) {
  std::wstring w = widen(s);
  if (w.find(L'%') == std::wstring::npos) return w;
  DWORD n = ExpandEnvironmentStringsW(w.c_str(), nullptr, 0);
  if (!n) return w;
  std::wstring out(n, L'\0');
  ExpandEnvironmentStringsW(w.c_str(), out.data(), n);
  out.resize(n - 1);
  return out;
}

std::string lower(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}

int64_t write_time(const std::wstring& path) {
  WIN32_FILE_ATTRIBUTE_DATA a;
  if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a)) return -1;
  return (int64_t(a.ftLastWriteTime.dwHighDateTime) << 32) | a.ftLastWriteTime.dwLowDateTime;
}

bool write_file(const std::wstring& path, const std::string& text) {
  std::wstring tmp = path + L".tmp";
  {
    std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f << text;
  }
  return MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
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

const char* kSampleScript =
    "# A sample for the Script Kiosk: what's using your PC most right now.\r\n"
    "# Any .ps1, .bat, .cmd, .py or .js in this folder shows up on the kiosk's board.\r\n"
    "Get-Process | Sort-Object CPU -Descending | Select-Object -First 15 Name, Id,\r\n"
    "  @{n='CPU (s)'; e={[math]::Round($_.CPU, 1)}}, @{n='Memory (MB)'; e={[math]::Round($_.WorkingSet64 / 1MB)}} |\r\n"
    "  Format-Table -AutoSize\r\n";

}  // namespace

void ShopFront::refresh(double now) {
  if (now - checked_at_ < kCheckMs) return;
  checked_at_ = now;
  int64_t t = write_time(path());
  if (t < 0) {  // the first time: the starter set, and a scripts folder with one to try
    auto starters = starter_shops();
    if (write_file(path(), shops_to_json(starters))) {
      if (log) log("shops: wrote the starter list to shops.json");
      std::wstring scripts = expand(starters[1].scripts);
      CreateDirectoryW(scripts.c_str(), nullptr);
      std::wstring sample = scripts + L"\\whats-running.ps1";
      if (GetFileAttributesW(sample.c_str()) == INVALID_FILE_ATTRIBUTES) write_file(sample, kSampleScript);
    }
    t = write_time(path());
  }
  if (t != file_time_) {
    file_time_ = t;
    load();
  }
  list_scripts();
}

void ShopFront::load() {
  std::ifstream f(path(), std::ios::binary);
  if (!f) return;
  std::stringstream ss;
  ss << f.rdbuf();
  std::vector<Shop> got;
  std::string err;
  std::vector<std::string> warnings;
  if (!parse_shops(ss.str(), got, err, &warnings)) {
    if (log) log("shops: " + err + "; keeping the last good list");
    for (size_t i = 0; i < shops_.size(); ++i) say(int(i), "shops.json: " + err, true);
    return;
  }
  for (auto& w : warnings)
    if (log) log("shops: " + w);
  shops_ = std::move(got);
  said_.clear();
  if (log) log("shops: " + std::to_string(shops_.size()) + " shops");
  lay_out();
}

void ShopFront::list_scripts() {
  bool changed = false;
  for (auto& s : shops_) {
    std::vector<ShopItem> mine;
    for (auto& it : s.items)
      if (!it.from_folder) mine.push_back(it);
    if (!s.scripts.empty()) {
      std::wstring dir = expand(s.scripts);
      std::vector<std::string> files;
      WIN32_FIND_DATAW fd;
      HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
      if (h != INVALID_HANDLE_VALUE) {
        do {
          if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) files.push_back(narrow(fd.cFileName));
        } while (FindNextFileW(h, &fd));
        FindClose(h);
      }
      size_t room = mine.size() < size_t(BoardLayout::kMaxRows) ? BoardLayout::kMaxRows - mine.size() : 0;
      for (auto& it : items_from_folder(narrow(dir), files, room)) mine.push_back(it);
    }
    bool same = mine.size() == s.items.size();
    for (size_t i = 0; same && i < mine.size(); ++i) same = mine[i].run == s.items[i].run;
    if (!same) {
      s.items = std::move(mine);
      changed = true;
    }
  }
  if (changed) lay_out();
}

void ShopFront::place(bool map, Vec3 spawn, float spawn_yaw, float floor_y) {
  if (placed_ && map == map_ && std::fabs(floor_y - floor_y_) < 1e-3f && length(spawn - spawn_) < 1e-3f &&
      std::fabs(spawn_yaw - spawn_yaw_) < 1e-5f)
    return;
  placed_ = true;
  map_ = map, spawn_ = spawn, spawn_yaw_ = spawn_yaw, floor_y_ = floor_y;
  lay_out();
}

void ShopFront::lay_out() {
  boards_.clear();
  posts_.clear();
  post_colours_.clear();
  for (auto& s : shops_) {
    BoardPose pose = board_pose(s.where, map_, spawn_, spawn_yaw_, floor_y_);
    bool round_desk = s.where.kind == ShopPlace::Kind::Desk || !map_;
    // Round the desk, the city's walls decide how far out it can go: it stands in the open, short of the first
    // wall (or shop window) between your desk and it, edges and all. Hemmed in close, it looks a little either
    // side for more room.
    if (round_desk && wall) {
      Vec3 from{0, pose.centre.y, 0};
      Vec3 d0 = pose.centre - from;
      float want = length(Vec3{d0.x, 0, d0.z});
      float yaw0 = std::atan2(d0.x, -d0.z);
      auto room_at = [&](float yaw) {  // how far out a board can stand that way
        Vec3 dir{std::sin(yaw), 0, -std::cos(yaw)};
        Vec3 centre = from + dir * want;
        Vec3 side = cross(Vec3{0, 1, 0}, dir * -1.0f) * (kBoardWidth / 2 + 0.15f);
        float nearest = 1;
        for (Vec3 to : {centre, centre + side, centre - side}) {
          float along;
          if (wall(from, to + (to - from) * (0.4f / std::max(0.4f, length(to - from))), along))
            nearest = std::min(nearest, along);
        }
        return nearest < 1 ? std::max(1.6f, std::min(want, (want + 0.4f) * nearest - 0.7f)) : want;
      };
      float best_yaw = yaw0, best = room_at(yaw0);
      for (int k = 1; k <= 4 && best < std::min(want, 3.5f); ++k)
        for (float sign : {1.0f, -1.0f}) {
          float y = yaw0 + sign * float(k) * 10.0f * kPi / 180;
          float r = room_at(y);
          if (r > best + 0.5f) best = r, best_yaw = y;
        }
      Vec3 dir{std::sin(best_yaw), 0, -std::cos(best_yaw)};
      pose.centre = from + dir * best;
      pose.out = dir * -1.0f;
    }
    // Round the desk, the city's floor may not be the desk's: stand on whatever floor is there.
    float floor = s.where.kind == ShopPlace::Kind::Map && map_ ? pose.centre.y - kBoardRaise : floor_y_;
    if (round_desk && ground) {
      float y;
      if (ground(pose.centre.x, pose.centre.z, floor_y_ + 3.0f, y) && std::fabs(y - floor_y_) < 6) floor = y;
      pose.centre.y = floor + kBoardRaise;
    }
    Board b;
    b.panel.exe = "shop";
    b.panel.title = s.name;
    b.panel.width = kBoardWidth;
    b.panel.aspect = BoardLayout::aspect(s.items.size());
    b.panel.height = 0;
    b.panel.distance = 1.4f;
    b.panel.set_pose(pose.centre, pose.out);
    // Two legs down to the floor, just behind it.
    float bottom = pose.centre.y - b.panel.panel_height() / 2;
    if (bottom - floor > 0.05f) {
      for (float x : {-1.0f, 1.0f}) {
        Panel leg;
        leg.exe = "shop post";
        leg.width = 0.06f;
        leg.aspect = (bottom - floor + 0.02f) / leg.width;
        leg.distance = 1.4f;
        Vec3 at = pose.centre + b.panel.right() * (x * (kBoardWidth / 2 - 0.18f)) - pose.out * 0.015f;
        at.y = (bottom + floor) / 2;
        leg.set_pose(at, pose.out);
        posts_.push_back(leg);
        post_colours_.push_back(s.accent);
      }
    }
    boards_.push_back(b);
  }
}

ID3D11ShaderResourceView* ShopFront::plain(uint32_t rgb) {
  // Darkened toward the boards' background, so the legs read as metal in the shop's colour, not neon.
  auto ch = [&](int shift, int base) { return uint32_t(base + (int((rgb >> shift) & 255) - base) * 35 / 100) & 255; };
  uint32_t c = (ch(16, 30) << 16) | (ch(8, 26) << 8) | ch(0, 40);
  if (auto it = plain_.find(c); it != plain_.end()) return it->second.get();
  uint32_t px[16];
  for (auto& p : px) p = 0xff000000u | c;
  D3D11_TEXTURE2D_DESC td{};
  td.Width = td.Height = 4;
  td.MipLevels = td.ArraySize = 1;
  td.Format = DXGI_FORMAT_B8G8R8A8_TYPELESS;
  td.SampleDesc.Count = 1;
  td.Usage = D3D11_USAGE_IMMUTABLE;
  td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
  D3D11_SUBRESOURCE_DATA sd{px, 16, 0};
  winrt::com_ptr<ID3D11Texture2D> tex;
  winrt::com_ptr<ID3D11ShaderResourceView> srv;
  if (FAILED(device_->CreateTexture2D(&td, &sd, tex.put()))) return nullptr;
  D3D11_SHADER_RESOURCE_VIEW_DESC vd{};
  vd.Format = DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
  vd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
  vd.Texture2D.MipLevels = 1;
  if (FAILED(device_->CreateShaderResourceView(tex.get(), &vd, srv.put()))) return nullptr;
  plain_[c] = srv;
  return srv.get();
}

std::optional<ShopHit> ShopFront::pick(const Ray& ray) const {
  if (boards_.empty()) return std::nullopt;
  Room r;
  for (auto& b : boards_) r.panels.push_back(b.panel);
  auto h = r.pick(ray);
  if (!h || h->handle || h->panel < 0 || h->panel >= (int)shops_.size()) return std::nullopt;
  return ShopHit{h->panel, BoardLayout::row_at(h->v, shops_[h->panel].items.size()), h->t};
}

void ShopFront::say(int shop, const std::string& text, bool bad) {
  said_[shop] = {text, bad, now_ms() + kSaidMs};
}

bool ShopFront::open(int shop, int row) {
  if (shop < 0 || shop >= (int)shops_.size() || row < 0 || row >= (int)shops_[shop].items.size()) return false;
  const ShopItem& item = shops_[shop].items[row];
  std::wstring run = expand(item.run);
  ShopItem it = item;
  it.args = narrow(expand(item.args));
  it.dir = narrow(expand(item.dir));
  Launch l = launch_for(it, narrow(run));

  std::set<uint64_t> before;
  if (item.pin && open_windows)
    for (auto& w : open_windows()) before.insert(w.window);

  std::wstring file = widen(l.file), params = widen(l.params), dir = widen(l.dir), verb = widen(l.verb);
  SHELLEXECUTEINFOW sei{sizeof sei};
  sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC;
  sei.lpVerb = verb.c_str();
  sei.lpFile = file.c_str();
  sei.lpParameters = params.empty() ? nullptr : params.c_str();
  sei.lpDirectory = dir.empty() ? nullptr : dir.c_str();
  sei.nShow = SW_SHOWNORMAL;
  if (!ShellExecuteExW(&sei)) {
    std::string reason = why(GetLastError(), narrow(run));
    if (log) log("shops: couldn't open \"" + item.name + "\" (" + l.file + " " + l.params + "): " + reason);
    say(shop, "Couldn't open " + item.name + ": " + reason, true);
    return false;
  }
  DWORD pid = 0;
  if (sei.hProcess) {
    pid = GetProcessId(sei.hProcess);
    CloseHandle(sei.hProcess);
  }
  if (log) log("shops: opened \"" + item.name + "\" from " + shops_[shop].name + " (" + l.file + " " + l.params + ")");
  say(shop, "Opening " + item.name + "...", false);
  if (item.pin && pin) {
    Pending p;
    p.name = item.name;
    std::string f = lower(l.file);
    auto cut = f.find_last_of("\\/");
    p.exe = cut == std::string::npos ? f : f.substr(cut + 1);
    if (p.exe.size() < 4 || p.exe.substr(p.exe.size() - 4) != ".exe") p.exe.clear();  // a link or a folder
    p.pid = pid;
    p.before = std::move(before);
    p.at = now_ms();
    pending_.push_back(std::move(p));
  }
  return true;
}

void ShopFront::tick(double now) {
  refresh(now);
  // Last frame's hovers are spent; textures not drawn since the last tick go.
  hovered_.clear();
  for (auto it = textures_.begin(); it != textures_.end();) {
    if (!it->second.used) it = textures_.erase(it);
    else {
      it->second.used = false;
      ++it;
    }
  }
  pending_.erase(std::remove_if(pending_.begin(), pending_.end(), [&](auto& p) { return now - p.at > kPendingMs; }),
                 pending_.end());
  if (pending_.empty() || now - pending_at_ < 400 || !open_windows) return;
  pending_at_ = now;
  auto wins = open_windows();
  for (auto p = pending_.begin(); p != pending_.end();) {
    // Its own window (its process, or its program by name) as soon as it shows; any new window after a moment
    // (a link opens in a browser, a script in Windows Terminal).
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
      if (log) log("shops: " + p->name + " opened \"" + found->title + "\"" + (i >= 0 ? ", pinned in front of you" : ""));
      for (auto& q : pending_) q.before.insert(found->window);  // one window, one panel
      p = pending_.erase(p);
    } else {
      ++p;
    }
  }
}

ID3D11ShaderResourceView* ShopFront::draw_board(int shop, int hover_row, const std::wstring& footer,
                                                uint32_t footer_rgb) {
  const Shop& s = shops_[shop];
  size_t rows = std::min<size_t>(s.items.size(), BoardLayout::kMaxRows);
  std::wstring key = widen(s.name) + L'\x1f' + widen(s.sign) + L'\x1f' + std::to_wstring(s.accent) + L'\x1f' +
                     std::to_wstring(hover_row) + L'\x1f' + footer + L'\x1f' + std::to_wstring(footer_rgb);
  for (size_t i = 0; i < rows; ++i) key += L'\x1e' + widen(s.items[i].name) + L'\x1f' + widen(s.items[i].note);
  if (auto it = textures_.find(key); it != textures_.end()) {
    it->second.used = true;
    return it->second.srv.get();
  }

  const int W = BoardLayout::kWidth, H = BoardLayout::height(rows), pad = 40;
  HDC dc = CreateCompatibleDC(nullptr);
  BITMAPINFO bi{};
  bi.bmiHeader.biSize = sizeof bi.bmiHeader;
  bi.bmiHeader.biWidth = W;
  bi.bmiHeader.biHeight = -H;
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  void* bits = nullptr;
  HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
  if (!bmp) {
    DeleteDC(dc);
    return nullptr;
  }
  HGDIOBJ old = SelectObject(dc, bmp);
  auto font = [](int px, int weight) {
    return CreateFontW(-px, 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
  };
  HFONT title = font(66, FW_BOLD), sign = font(34, FW_SEMIBOLD), line = font(38, FW_SEMIBOLD), note = font(27, FW_NORMAL),
        foot = font(28, FW_NORMAL);
  BYTE ar = BYTE((s.accent >> 16) & 255), ag = BYTE((s.accent >> 8) & 255), ab = BYTE(s.accent & 255);
  auto fill = [&](RECT r, COLORREF c) {
    HBRUSH b = CreateSolidBrush(c);
    FillRect(dc, &r, b);
    DeleteObject(b);
  };
  auto mix = [&](int base, BYTE a, float k) { return BYTE(float(base) * (1 - k) + float(a) * k); };

  fill({0, 0, W, H}, RGB(20, 16, 30));
  fill({0, 0, W, 12}, RGB(ar, ag, ab));                             // the awning
  fill({0, BoardLayout::kHeader - 4, W, BoardLayout::kHeader - 2}, RGB(mix(20, ar, 0.4f), mix(16, ag, 0.4f), mix(30, ab, 0.4f)));
  SetBkMode(dc, TRANSPARENT);
  SelectObject(dc, title);
  SetTextColor(dc, RGB(245, 238, 255));
  RECT tr{pad, 22, W - pad, 100};
  DrawTextW(dc, widen(s.name).c_str(), -1, &tr, DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
  SelectObject(dc, sign);
  SetTextColor(dc, RGB(ar, ag, ab));
  RECT sr{pad + 2, 96, W - pad, 140};
  DrawTextW(dc, widen(s.sign).c_str(), -1, &sr, DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);

  for (size_t i = 0; i < rows; ++i) {
    const ShopItem& it = s.items[i];
    int y = BoardLayout::kHeader + int(i) * BoardLayout::kRow;
    if (int(i) == hover_row) {
      fill({0, y, W, y + BoardLayout::kRow}, RGB(mix(20, ar, 0.28f), mix(16, ag, 0.28f), mix(30, ab, 0.28f)));
      fill({0, y, 10, y + BoardLayout::kRow}, RGB(ar, ag, ab));
    } else if (i % 2) {
      fill({0, y, W, y + BoardLayout::kRow}, RGB(26, 21, 38));
    }
    // What kind of thing it is, as a small tag on the right.
    std::string run = lower(it.run);
    const wchar_t* tag = is_script(run) ? L"script"
                         : run.find("://") != std::string::npos || (run.size() > 1 && run.back() == ':') ? L"link"
                         : extension_of(run).empty() && run.find(".exe") == std::string::npos ? L"place"
                                                                                                : L"program";
    if (it.admin) tag = L"admin";
    SelectObject(dc, note);
    SetTextColor(dc, RGB(mix(150, ar, 0.5f), mix(140, ag, 0.5f), mix(170, ab, 0.5f)));
    RECT tg{W - pad - 130, y, W - pad, y + BoardLayout::kRow};
    DrawTextW(dc, tag, -1, &tg, DT_SINGLELINE | DT_VCENTER | DT_RIGHT | DT_NOPREFIX);
    // Its name, and its note after it, as much as fits.
    SelectObject(dc, line);
    SetTextColor(dc, RGB(240, 234, 252));
    std::wstring name = widen(it.name);
    RECT nr{pad, y, W - pad - 150, y + BoardLayout::kRow};
    RECT measure = nr;
    DrawTextW(dc, name.c_str(), -1, &measure, DT_SINGLELINE | DT_NOPREFIX | DT_CALCRECT);
    DrawTextW(dc, name.c_str(), -1, &nr, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
    if (!it.note.empty() && measure.right + 24 < nr.right - 40) {
      SelectObject(dc, note);
      SetTextColor(dc, RGB(165, 155, 190));
      RECT no{measure.right + 22, y + 4, nr.right, y + BoardLayout::kRow};
      DrawTextW(dc, widen(it.note).c_str(), -1, &no, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
    }
  }
  if (!rows) {
    SelectObject(dc, note);
    SetTextColor(dc, RGB(165, 155, 190));
    RECT er{pad, BoardLayout::kHeader, W - pad, BoardLayout::kHeader + 60};
    DrawTextW(dc, L"(nothing here yet)", -1, &er, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
  }
  int fy = H - BoardLayout::kFooter;
  fill({0, fy, W, H}, RGB(14, 11, 22));
  SelectObject(dc, foot);
  SetTextColor(dc, RGB((footer_rgb >> 16) & 255, (footer_rgb >> 8) & 255, footer_rgb & 255));
  RECT fr{pad, fy, W - pad, H};
  DrawTextW(dc, footer.c_str(), -1, &fr, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
  GdiFlush();
  auto* px = static_cast<uint32_t*>(bits);
  for (int i = 0; i < W * H; ++i) px[i] |= 0xff000000u;

  Texture t;
  D3D11_TEXTURE2D_DESC td{};
  td.Width = W;
  td.Height = H;
  td.MipLevels = 1;
  td.ArraySize = 1;
  td.Format = DXGI_FORMAT_B8G8R8A8_TYPELESS;
  td.SampleDesc.Count = 1;
  td.Usage = D3D11_USAGE_IMMUTABLE;
  td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
  D3D11_SUBRESOURCE_DATA sd{bits, UINT(W * 4), 0};
  bool made = SUCCEEDED(device_->CreateTexture2D(&td, &sd, t.tex.put()));
  if (made) {
    D3D11_SHADER_RESOURCE_VIEW_DESC vd{};
    vd.Format = DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    vd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    vd.Texture2D.MipLevels = 1;
    made = SUCCEEDED(device_->CreateShaderResourceView(t.tex.get(), &vd, t.srv.put()));
  }
  SelectObject(dc, old);
  DeleteObject(bmp);
  for (HFONT f : {title, sign, line, note, foot}) DeleteObject(f);
  DeleteDC(dc);
  if (!made) return nullptr;
  auto* srv = t.srv.get();
  textures_[key] = std::move(t);
  return srv;
}

void ShopFront::add_draws(std::vector<PanelDraw>& draws) {
  double now = now_ms();
  for (size_t i = 0; i < posts_.size(); ++i) {
    PanelDraw d;
    d.panel = &posts_[i];
    d.picture = plain(post_colours_[i]);
    d.bare = true;
    draws.push_back(d);
  }
  for (size_t i = 0; i < boards_.size() && i < shops_.size(); ++i) {
    int row = -1;
    for (auto& h : hovered_)
      if (h.first == int(i) && h.second >= 0) row = h.second;
    std::wstring footer = L"Click a line to open it";
    uint32_t colour = 0x8C82A8;
    if (auto s = said_.find(int(i)); s != said_.end() && s->second.until > now) {
      footer = widen(s->second.text);
      colour = s->second.bad ? 0xFF8A80 : 0x9CF0B8;
    } else if (row >= 0) {
      const ShopItem& it = shops_[i].items[row];
      footer = widen(it.admin ? "Opens as administrator: " + it.run : it.run);
    }
    Board& b = boards_[i];
    b.picture = draw_board(int(i), row, footer, colour);
    PanelDraw d;
    d.panel = &b.panel;
    d.picture = b.picture;
    d.bare = true;
    d.hovered = row >= 0;
    draws.push_back(d);
  }
}

void ShopFront::move_live(int shop, Vec3 centre, Vec3 out) {
  if (shop < 0 || shop >= (int)shops_.size()) return;
  // In the map's metres where there's a map, so it stays exactly where it's put; round the desk without one.
  shops_[shop].where = place_at(centre, out, map_, spawn_, spawn_yaw_, floor_y_);
  lay_out();
}

void ShopFront::let_go(int shop) {
  if (shop < 0 || shop >= (int)shops_.size()) return;
  if (write_file(path(), shops_to_json(shops_))) file_time_ = write_time(path());
  if (log) log("shops: " + shops_[shop].name + " carried to a new spot");
}

void ShopFront::put_here(int shop, const ShopPlace& where) {
  if (shop < 0 || shop >= (int)shops_.size()) return;
  shops_[shop].where = where;
  if (write_file(path(), shops_to_json(shops_))) file_time_ = write_time(path());
  lay_out();
  if (log) log("shops: " + shops_[shop].name + " moved here");
  say(shop, "Moved here", false);
}

}  // namespace fi
