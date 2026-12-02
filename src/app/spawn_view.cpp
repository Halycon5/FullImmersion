// FullImmersion: drawing the spawn menu (see spawn_view.h).
#include "app/spawn_view.h"

#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>

#include "common/desktop.h"

namespace fi {
namespace {

constexpr COLORREF kBack = RGB(22, 18, 32), kSide = RGB(30, 25, 44), kText = RGB(240, 232, 255),
                   kDim = RGB(170, 160, 195), kAccent = RGB(192, 140, 255);

COLORREF rgb_of(uint32_t c) { return RGB((c >> 16) & 255, (c >> 8) & 255, c & 255); }
COLORREF mix(COLORREF a, COLORREF b, float t) {
  auto m = [&](int x, int y) { return BYTE(x + (y - x) * t); };
  return RGB(m(GetRValue(a), GetRValue(b)), m(GetGValue(a), GetGValue(b)), m(GetBValue(a), GetBValue(b)));
}

void fill(HDC dc, const SpawnMenu::Rect& r, COLORREF c, int round = 14) {
  HBRUSH b = CreateSolidBrush(c);
  HPEN p = CreatePen(PS_SOLID, 1, c);
  HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, p);
  RoundRect(dc, r.x, r.y, r.x + r.w, r.y + r.h, round, round);
  SelectObject(dc, ob), SelectObject(dc, op);
  DeleteObject(b), DeleteObject(p);
}
void outline(HDC dc, const SpawnMenu::Rect& r, COLORREF c, int width = 3, int round = 14) {
  HPEN p = CreatePen(PS_SOLID, width, c);
  HGDIOBJ op = SelectObject(dc, p), ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
  RoundRect(dc, r.x, r.y, r.x + r.w, r.y + r.h, round, round);
  SelectObject(dc, op), SelectObject(dc, ob);
  DeleteObject(p);
}
void text(HDC dc, const std::wstring& s, RECT r, HFONT f, COLORREF c, UINT how) {
  SelectObject(dc, f);
  SetTextColor(dc, c);
  DrawTextW(dc, s.c_str(), -1, &r, how | DT_NOPREFIX);
}
HFONT font(int px, int weight) {
  return CreateFontW(-px, 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
}

}  // namespace

SpawnView::~SpawnView() {
  for (HICON i : owned_) DestroyIcon(i);
}

void SpawnView::forget_icons() {
  for (auto it = icons_.begin(); it != icons_.end();)
    it = it->first.rfind("hwnd:", 0) == 0 ? icons_.erase(it) : std::next(it);
}

HICON SpawnView::icon_of(const std::string& source) {
  if (source.empty()) return nullptr;
  if (auto it = icons_.find(source); it != icons_.end()) return it->second;
  HICON icon = nullptr;
  if (source.rfind("hwnd:", 0) == 0) {
    HWND w = (HWND)(uintptr_t)std::stoull(source.substr(5));
    DWORD_PTR r = 0;
    if (SendMessageTimeoutW(w, WM_GETICON, ICON_BIG, 0, SMTO_ABORTIFHUNG, 50, &r) && r) icon = (HICON)r;
    if (!icon) icon = (HICON)GetClassLongPtrW(w, GCLP_HICON);
    if (!icon) {  // the program's own, from its file
      DWORD pid = 0;
      GetWindowThreadProcessId(w, &pid);
      if (HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        wchar_t path[MAX_PATH];
        DWORD n = MAX_PATH;
        if (QueryFullProcessImageNameW(p, 0, path, &n)) {
          HICON big = nullptr;
          if (SHDefExtractIconW(path, 0, 0, &big, nullptr, MAKELONG(64, 16)) == S_OK && big) icon = big, owned_.push_back(big);
        }
        CloseHandle(p);
      }
    }
  } else {  // a file: an exe's own icon, or what Explorer shows for it (a folder, a script, a link)
    wchar_t path[MAX_PATH * 2];
    ExpandEnvironmentStringsW(widen(source).c_str(), path, MAX_PATH * 2);
    HICON big = nullptr;
    if (SHDefExtractIconW(path, 0, 0, &big, nullptr, MAKELONG(64, 16)) == S_OK && big) {
      icon = big;
    } else {
      SHFILEINFOW fi{};
      if (SHGetFileInfoW(path, 0, &fi, sizeof fi, SHGFI_ICON | SHGFI_LARGEICON) && fi.hIcon) icon = fi.hIcon;
    }
    if (icon) owned_.push_back(icon);
  }
  icons_[source] = icon;
  return icon;
}

ID3D11ShaderResourceView* SpawnView::picture(const SpawnMenu& menu, const std::vector<SpawnTile>& tiles,
                                             const SpawnMenu::Hit& hover) {
  auto list = menu.shown(tiles);
  int first = menu.scroll * menu.columns(), slots = menu.rows() * menu.columns();
  // What's on it, as a key: drawn again only when this changes.
  std::string key = std::to_string(menu.category) + "|" + menu.search + "|" + std::to_string(menu.scroll) + "|" +
                    std::to_string(int(hover.kind)) + ":" + std::to_string(hover.index) + "|";
  for (auto& c : menu.categories) key += c + "/";
  for (int s = 0; s < slots && first + s < (int)list.size(); ++s) {
    const SpawnTile& t = tiles[list[first + s]];
    key += t.label + "/" + t.detail + "/" + t.icon + (t.on ? "*" : "") + "|";
  }
  if (srv_ && key == drawn_) return srv_.get();

  const int W = SpawnMenu::kW, H = SpawnMenu::kH;
  HDC dc = CreateCompatibleDC(nullptr);
  BITMAPINFO bi{};
  bi.bmiHeader.biSize = sizeof bi.bmiHeader;
  bi.bmiHeader.biWidth = W;
  bi.bmiHeader.biHeight = -H;
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  void* bits = nullptr;
  HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
  HGDIOBJ old = SelectObject(dc, bmp);
  SetBkMode(dc, TRANSPARENT);
  HFONT big = font(34, FW_SEMIBOLD), mid = font(24, FW_SEMIBOLD), name = font(20, FW_SEMIBOLD), little = font(18, FW_NORMAL),
        glyph = font(36, FW_BOLD);

  RECT all{0, 0, W, H};
  HBRUSH back = CreateSolidBrush(kBack);
  FillRect(dc, &all, back);
  DeleteObject(back);
  fill(dc, {0, 0, SpawnMenu::kSide, H}, kSide, 0);
  outline(dc, {1, 1, W - 2, H - 2}, mix(kBack, kAccent, 0.45f), 3, 0);

  // The side: what it is, the categories, how it works.
  text(dc, L"Spawn", {SpawnMenu::kPad, SpawnMenu::kPad, SpawnMenu::kSide - SpawnMenu::kPad, SpawnMenu::kTop - 8}, big,
       kText, DT_SINGLELINE | DT_VCENTER);
  bool searching = menu.search.find_first_not_of(' ') != std::string::npos;
  for (int i = 0; i < (int)menu.categories.size(); ++i) {
    auto r = menu.category_rect(i);
    if (r.y + r.h > H - 150) break;
    bool on = i == menu.category && !searching, lit = hover.kind == SpawnMenu::Hit::Category && hover.index == i;
    if (on || lit) fill(dc, r, on ? mix(kSide, kAccent, 0.55f) : mix(kSide, kAccent, 0.22f), 12);
    text(dc, widen(menu.categories[i]), {r.x + 16, r.y, r.x + r.w - 8, r.y + r.h}, mid, on ? RGB(255, 255, 255) : kText,
         DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
  }
  text(dc, L"Click a tile and it comes to your hand: click again to put it down. Type to search. Esc or Tab closes.",
       {SpawnMenu::kPad, H - 146, SpawnMenu::kSide - SpawnMenu::kPad, H - 10}, little, kDim, DT_WORDBREAK);

  // The search box and the buttons.
  auto sr = menu.search_rect();
  fill(dc, sr, RGB(38, 32, 54), 12);
  outline(dc, sr, searching ? kAccent : RGB(70, 60, 96), 2, 12);
  text(dc, searching ? widen(menu.search) + L"|" : L"Type to search everything...", {sr.x + 18, sr.y, sr.x + sr.w - 12, sr.y + sr.h},
       mid, searching ? kText : kDim, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
  auto button = [&](const SpawnMenu::Rect& r, const wchar_t* label, bool lit, bool can) {
    fill(dc, r, lit && can ? mix(kBack, kAccent, 0.5f) : RGB(38, 32, 54), 12);
    text(dc, label, {r.x, r.y, r.x + r.w, r.y + r.h}, mid, can ? kText : RGB(80, 72, 100),
         DT_SINGLELINE | DT_VCENTER | DT_CENTER);
  };
  int more = menu.max_scroll(list.size());
  button(menu.up_rect(), L"▲", hover.kind == SpawnMenu::Hit::Up, menu.scroll > 0);
  button(menu.down_rect(), L"▼", hover.kind == SpawnMenu::Hit::Down, menu.scroll < more);
  button(menu.close_rect(), L"✕", hover.kind == SpawnMenu::Hit::Close, true);

  // The tiles.
  if (list.empty())
    text(dc, searching ? L"Nothing matches." : L"Nothing here yet.",
         {SpawnMenu::kSide + SpawnMenu::kPad, SpawnMenu::kTop, W - SpawnMenu::kPad, SpawnMenu::kTop + 60}, mid, kDim,
         DT_SINGLELINE);
  for (int s = 0; s < slots && first + s < (int)list.size(); ++s) {
    int idx = list[first + s];
    const SpawnTile& t = tiles[idx];
    auto r = menu.tile_rect(s);
    bool lit = hover.kind == SpawnMenu::Hit::Tile && hover.index == idx;
    COLORREF tone = rgb_of(t.rgb);
    fill(dc, r, mix(RGB(34, 28, 48), tone, lit ? 0.42f : 0.2f));
    if (lit || t.on) outline(dc, r, t.on ? RGB(255, 255, 255) : tone, lit ? 3 : 2);
    int cx = r.x + r.w / 2, iy = r.y + 12;
    if (HICON i = icon_of(t.icon)) {
      DrawIconEx(dc, cx - 28, iy, i, 56, 56, 0, nullptr, DI_NORMAL);
    } else {
      fill(dc, {cx - 30, iy - 1, 60, 60}, mix(RGB(34, 28, 48), tone, 0.75f), 30);
      std::wstring g = widen(t.glyph.empty() ? t.label.substr(0, 1) : t.glyph);
      text(dc, g, {cx - 30, iy - 1, cx + 30, iy + 59}, glyph, RGB(255, 255, 255), DT_SINGLELINE | DT_VCENTER | DT_CENTER);
    }
    if (t.on) text(dc, L"✔", {r.x + r.w - 36, r.y + 6, r.x + r.w - 6, r.y + 36}, mid, RGB(255, 255, 255), DT_SINGLELINE);
    // The name on up to two lines, the detail on one under it.
    text(dc, widen(t.label), {r.x + 8, iy + 64, r.x + r.w - 8, iy + 64 + 56}, name, kText,
         DT_CENTER | DT_WORDBREAK | DT_END_ELLIPSIS | DT_EDITCONTROL);
    if (!t.detail.empty())
      text(dc, widen(t.detail), {r.x + 8, r.y + r.h - 25, r.x + r.w - 8, r.y + r.h - 3}, little, kDim,
           DT_CENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
  }
  if (more > 0) {  // where you are in a long list
    int track = H - SpawnMenu::kTop - SpawnMenu::kPad, bar = std::max(40, track * menu.rows() / (menu.rows() + more));
    int y = SpawnMenu::kTop + (track - bar) * menu.scroll / more;
    fill(dc, {W - 10, y, 5, bar}, mix(kBack, kAccent, 0.6f), 4);
  }

  GdiFlush();
  auto* px = static_cast<uint32_t*>(bits);
  for (int i = 0; i < W * H; ++i) px[i] |= 0xff000000u;  // GDI leaves alpha at 0
  pixels_.assign(px, px + W * H);
  if (!tex_) {
    D3D11_TEXTURE2D_DESC td{};
    td.Width = W;
    td.Height = H;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_TYPELESS;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (SUCCEEDED(device_->CreateTexture2D(&td, nullptr, tex_.put()))) {
      D3D11_SHADER_RESOURCE_VIEW_DESC vd{};
      vd.Format = DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;  // GDI's colours are sRGB
      vd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
      vd.Texture2D.MipLevels = 1;
      if (FAILED(device_->CreateShaderResourceView(tex_.get(), &vd, srv_.put()))) tex_ = nullptr;
    }
  }
  if (tex_) {
    winrt::com_ptr<ID3D11DeviceContext> ctx;
    device_->GetImmediateContext(ctx.put());
    ctx->UpdateSubresource(tex_.get(), 0, nullptr, bits, UINT(W * 4), 0);
    drawn_ = key;
  }
  SelectObject(dc, old);
  DeleteObject(bmp);
  for (HFONT f : {big, mid, name, little, glyph}) DeleteObject(f);
  DeleteDC(dc);
  return srv_.get();
}

}  // namespace fi
