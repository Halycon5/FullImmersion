#include "app/tv.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

namespace fi {

Tv::Tv(ID3D11Device* device, std::wstring save_path, Log log) : save_path_(std::move(save_path)), log_(std::move(log)) {
  device_.copy_from(device);
  device->GetImmediateContext(ctx_.put());
}

void Tv::place(const Scene& scene, const float desk[4]) {
  std::copy(desk, desk + 4, desk_);
  spot_.reset();
  walls_ = solid_walls(scene);
  const Collider& c = walls_;
  if (c.empty()) {
    log_("TV: no walls here to hang it on");
    return;
  }
  std::ifstream f(save_path_, std::ios::binary);
  if (f) {
    std::stringstream ss;
    ss << f.rdbuf();
    spot_ = tv_spot_from_text(ss.str(), desk_);
    if (spot_) log_("TV: hung where you put it");
  }
  if (!spot_) {
    spot_ = find_wall_for_tv(c, {0, 0, 0});
    if (spot_) {
      char buf[160];
      snprintf(buf, sizeof buf, "TV: %s at %.1f %.1f %.1f, facing %.2f %.2f, %.1f m wide",
               spot_->stand > 0 ? "on a stand" : "on a wall", spot_->centre.x, spot_->centre.y, spot_->centre.z,
               spot_->out.x, spot_->out.z, spot_->width);
      log_(buf);
    } else {
      log_("TV: no wall near the desk fits it; right-click a wall and choose \"Put the TV here\"");
    }
  }
}

bool Tv::hang(const Ray& r) {
  auto s = wall_on_ray(walls_, r, spot_ ? spot_->width : 2.4f);
  if (!s) return false;
  spot_ = s;
  save();
  log_("TV: hung on a new wall");
  return true;
}

void Tv::move_live(Vec3 centre, Vec3 out) {
  if (!spot_) return;
  spot_->centre = centre;
  spot_->out = out;
  spot_->stand = 0;
  float aspect = screen_.aspect > 0 ? screen_.aspect : 9.0f / 16;
  TvSpot s = *spot_;
  if (aspect > 9.0f / 16) s.width = spot_->width * (9.0f / 16) / aspect;
  tv_panels(s, aspect, frame_, screen_, stand_);
}

void Tv::save() const {
  if (!spot_ || save_path_.empty()) return;
  std::ofstream f(save_path_, std::ios::binary | std::ios::trunc);
  f << tv_spot_text(desk_, *spot_);
}

std::string Tv::showing() const {
  if (own_) return "radio: " + own_->now.title;
  return cap_ ? app_ + ": " + title_ : "";
}

void Tv::watch(HWND w) {
  cap_.reset();
  try {
    cap_ = std::make_unique<WindowCapture>(device_.get(), w, true);
  } catch (...) {
    log_("TV: couldn't capture that window");
    cap_.reset();
  }
  motion_.reset();
  crop_ = candidate_ = UvRect{};
  staging_ = nullptr;
  staging_w_ = staging_h_ = 0;
  staged_ = false;
}

void Tv::update(HWND own) {
  if (!spot_) {
    cap_.reset();
    return;
  }
  double now = now_ms();
  if (own_) {  // the video radio: its pictures, its remote; the PC's own media wait
    if (cap_) {
      cap_.reset();
      app_.clear(), title_.clear();
      log_("TV: showing the video radio");
    }
    remote_shown_ = true;
    remote_now_ = own_->now;
    remote_app_ = "radio";
    remote_read_at_ = own_->read_at;
    crop_ = UvRect{};
  } else if (now - checked_at_ > 500) {
    checked_at_ = now;
    auto sessions = media_.sessions();
    int i = pick_session(sessions, app_);
    {  // the remote: what's on the TV, else whatever plays
      int k = pick_remote_session(sessions, i >= 0 ? sessions[i].app : "", remote_app_);
      remote_shown_ = k >= 0;
      if (k >= 0) {
        remote_now_ = sessions[k];
        remote_app_ = remote_now_.app;
        remote_read_at_ = now;
      }
    }
    HWND w = nullptr;
    if (i >= 0) {
      std::vector<OpenWindow> open;
      for (auto& wi : list_windows())
        if (wi.hwnd != own) open.push_back({(uint64_t)(uintptr_t)wi.hwnd, narrow(wi.exe), narrow(wi.title)});
      w = (HWND)(uintptr_t)match_window(sessions[i], open);
    }
    if (w) {
      lost_at_ = 0;
      if (!cap_ || cap_->hwnd() != w) {
        watch(w);
        if (cap_) log_("TV: showing " + sessions[i].app + " \"" + sessions[i].title + "\"");
      }
      app_ = sessions[i].app, title_ = sessions[i].title;
      // A window filling its monitor is all video already (a fullscreen player): nothing to crop.
      RECT fr = frame_bounds(w);
      MONITORINFO mi{sizeof mi};
      GetMonitorInfoW(MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST), &mi);
      fullscreen_ = fr.left <= mi.rcMonitor.left && fr.top <= mi.rcMonitor.top && fr.right >= mi.rcMonitor.right &&
                    fr.bottom >= mi.rcMonitor.bottom;
    } else if (cap_) {  // stopped, closed: off after a moment (a playlist's next video comes in between)
      if (!lost_at_) lost_at_ = now;
      else if (now - lost_at_ > 3000) {
        log_("TV: off");
        cap_.reset();
        app_.clear(), title_.clear();
        crop_ = candidate_ = UvRect{};
      }
    }
  }
  if (cap_ && !own_) {
    try {
      cap_->poll();
    } catch (...) {  // the window went away under us
      cap_.reset();
      return;
    }
    read_motion();
    if (now - crop_at_ > 1000) {
      crop_at_ = now;
      UvRect r = fullscreen_ || !cap_->height() ? UvRect{} : motion_.rect(float(cap_->width()) / float(cap_->height()));
      auto close = [](const UvRect& a, const UvRect& b) {
        return std::fabs(a.u0 - b.u0) < 0.02f && std::fabs(a.v0 - b.v0) < 0.02f && std::fabs(a.u1 - b.u1) < 0.02f &&
               std::fabs(a.v1 - b.v1) < 0.02f;
      };
      if (close(r, candidate_) && !close(r, crop_)) {  // the same twice running: settled
        crop_ = r;
        char buf[120];
        snprintf(buf, sizeof buf, "TV: picture %.2f %.2f to %.2f %.2f of the window", r.u0, r.v0, r.u1, r.v1);
        log_(buf);
      }
      candidate_ = r;
    }
  }
  // The screen's shape follows the picture's, inside a 16:9 box as wide as the spot.
  float aspect = 9.0f / 16;
  if (own_) aspect = own_->aspect;
  else if (cap_ && cap_->width() && cap_->height())
    aspect = ((crop_.v1 - crop_.v0) * float(cap_->height())) / std::max(1e-3f, (crop_.u1 - crop_.u0) * float(cap_->width()));
  aspect = std::clamp(aspect, 0.2f, 2.5f);
  TvSpot s = *spot_;
  if (aspect > 9.0f / 16) s.width = spot_->width * (9.0f / 16) / aspect;  // a tall picture: as high, narrower
  tv_panels(s, aspect, frame_, screen_, stand_);
  // The remote hangs just under the frame, half its width, as far out as the screen.
  remote_ = screen_;
  remote_.exe = "tv remote";
  remote_.width = std::clamp(frame_.width * 0.5f, 0.6f, 1.6f);
  remote_.aspect = float(kRemoteH) / float(kRemoteW);
  float below = frame_.panel_height() / 2 + 0.05f + remote_.panel_height() / 2;
  remote_.set_pose(screen_.centre() - Vec3{0, below, 0}, spot_->out);
  if (remote_shown_) draw_remote();
}

std::optional<RemoteHit> Tv::remote_at(const Ray& r) const {
  if (!spot_ || !remote_shown_) return std::nullopt;
  Room one;
  one.panels.push_back(remote_);
  auto h = one.pick(r);
  if (!h) return std::nullopt;
  return remote_hit(h->u, h->v);
}

void Tv::hover(const Ray* r) {
  auto h = r ? remote_at(*r) : std::nullopt;
  hovered_ = h ? h->part : RemoteHit::Part::None;
}

bool Tv::click(const Ray& r) {
  auto h = remote_at(r);
  if (!h) return false;
  using P = RemoteHit::Part;
  if (own_) {  // the video radio's remote
    MediaCommand c = MediaCommand::TogglePlay;
    double secs = 0;
    switch (h->part) {
      case P::TogglePlay: c = MediaCommand::TogglePlay; break;
      case P::Stop: c = MediaCommand::Stop; break;
      case P::Next: c = MediaCommand::Next; break;
      case P::Previous: c = MediaCommand::Previous; break;
      case P::Back: c = MediaCommand::Back; break;
      case P::Ahead: c = MediaCommand::Ahead; break;
      case P::Progress:
        if (remote_now_.duration <= 0) return true;
        c = MediaCommand::SeekTo, secs = h->fraction * remote_now_.duration;
        break;
      case P::None: return true;
    }
    if (own_->send) own_->send(c, secs);
    return true;
  }
  const char* what = nullptr;
  switch (h->part) {
    case P::TogglePlay:
      media_.send(remote_app_, MediaCommand::TogglePlay);
      // Shown at once; the next read says if it took.
      remote_now_.status = remote_now_.status == MediaSession::Status::Playing ? MediaSession::Status::Paused
                                                                               : MediaSession::Status::Playing;
      remote_read_at_ = now_ms();
      what = "play/pause";
      break;
    case P::Stop: media_.send(remote_app_, MediaCommand::Stop), what = "stop"; break;
    case P::Next: media_.send(remote_app_, MediaCommand::Next), what = "next"; break;
    case P::Previous: media_.send(remote_app_, MediaCommand::Previous), what = "previous"; break;
    case P::Back: media_.send(remote_app_, MediaCommand::Back), what = "back 10 s"; break;
    case P::Ahead: media_.send(remote_app_, MediaCommand::Ahead), what = "ahead 10 s"; break;
    case P::Progress:
      if (remote_now_.duration > 0) {
        media_.send(remote_app_, MediaCommand::SeekTo, h->fraction * remote_now_.duration);
        what = "seek";
      }
      break;
    case P::None: break;
  }
  if (what) log_(std::string("TV remote: ") + what + " (" + remote_app_ + ")");
  return true;
}

void Tv::draw_remote() {
  const MediaSession& m = remote_now_;
  bool playing = m.status == MediaSession::Status::Playing;
  double pos = m.position;
  if (pos >= 0 && playing) pos += (now_ms() - remote_read_at_) / 1000.0;
  if (m.duration > 0) pos = std::min(pos, m.duration);
  std::string title = m.title.empty() ? exe_hint(m.app) : m.title;
  if (!m.artist.empty()) title += "  \xC2\xB7  " + m.artist;  // a middle dot
  std::string times = m.duration > 0 && pos >= 0 ? media_clock_text(pos) + " / " + media_clock_text(m.duration) : "";
  std::string key = title + "|" + times + "|" + (playing ? "1" : "0") + "|" + std::to_string(int(hovered_)) + "|" +
                    std::to_string(m.duration > 0 ? int(pos * 4) : -1);  // the bar moves in quarter seconds
  if (key == remote_drawn_ && remote_srv_) return;
  remote_drawn_ = key;

  const int W = kRemoteW, H = kRemoteH;
  BITMAPINFO bi{};
  bi.bmiHeader.biSize = sizeof bi.bmiHeader;
  bi.bmiHeader.biWidth = W;
  bi.bmiHeader.biHeight = -H;  // top row first
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  void* bits = nullptr;
  HDC dc = CreateCompatibleDC(nullptr);
  HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
  if (!bmp) {
    DeleteDC(dc);
    return;
  }
  HGDIOBJ old = SelectObject(dc, bmp);
  auto fill = [&](int x0, int y0, int x1, int y1, COLORREF c) {
    RECT r{x0, y0, x1, y1};
    HBRUSH b = CreateSolidBrush(c);
    FillRect(dc, &r, b);
    DeleteObject(b);
  };
  fill(0, 0, W, H, RGB(18, 14, 26));
  fill(0, 0, W, 4, RGB(192, 140, 255));  // a neon edge along the top
  SetBkMode(dc, TRANSPARENT);
  HFONT bold = CreateFontW(-40, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
  HFONT subfont = CreateFontW(-32, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
  HFONT icons = CreateFontW(-58, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                            L"Segoe MDL2 Assets");
  // The title, and the time on the right.
  SelectObject(dc, subfont);
  std::wstring wt = widen(times);
  RECT tr{40, 18, W - 40, 72};
  SetTextColor(dc, RGB(190, 180, 210));
  DrawTextW(dc, wt.c_str(), -1, &tr, DT_RIGHT | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
  SIZE ts{};
  GetTextExtentPoint32W(dc, wt.c_str(), int(wt.size()), &ts);
  SelectObject(dc, bold);
  std::wstring wtitle = widen(title);
  RECT nr{40, 14, W - 40 - (wt.empty() ? 0 : ts.cx + 30), 74};
  SetTextColor(dc, RGB(240, 235, 250));
  DrawTextW(dc, wtitle.c_str(), -1, &nr, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
  // The bar.
  int bx0, by0, bx1, by1;
  remote_bar_rect(bx0, by0, bx1, by1);
  int my = (by0 + by1) / 2;
  fill(bx0, my - 3, bx1, my + 3, RGB(60, 50, 80));
  if (m.duration > 0 && pos >= 0) {
    int at = bx0 + int(double(bx1 - bx0) * pos / m.duration);
    fill(bx0, my - 3, at, my + 3, RGB(192, 140, 255));
    fill(at - 7, my - 7, at + 7, my + 7, hovered_ == RemoteHit::Part::Progress ? RGB(255, 255, 255) : RGB(225, 200, 255));
  }
  // The buttons: previous, back 10, play/pause, stop, ahead 10, next.
  const wchar_t* glyphs[6] = {L"\xE892", L"\xEB9E", playing ? L"\xE769" : L"\xE768", L"\xE71A", L"\xEB9D", L"\xE893"};
  SelectObject(dc, icons);
  for (int i = 0; i < 6; ++i) {
    int x0, y0, x1, y1;
    remote_button_rect(i, x0, y0, x1, y1);
    bool lit = int(hovered_) == i + 1;
    fill(x0, y0, x1, y1, lit ? RGB(70, 52, 104) : RGB(32, 26, 44));
    RECT r{x0, y0, x1, y1};
    SetTextColor(dc, lit ? RGB(255, 255, 255) : i == 2 ? RGB(205, 165, 255) : RGB(200, 190, 220));
    DrawTextW(dc, glyphs[i], -1, &r, DT_CENTER | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
  }
  GdiFlush();
  std::vector<uint32_t> px(static_cast<uint32_t*>(bits), static_cast<uint32_t*>(bits) + size_t(W) * H);
  for (auto& p : px) p |= 0xff000000u;  // GDI leaves alpha at 0
  SelectObject(dc, old);
  DeleteObject(bmp);
  DeleteObject(bold);
  DeleteObject(subfont);
  DeleteObject(icons);
  DeleteDC(dc);

  if (!remote_tex_) {
    D3D11_TEXTURE2D_DESC td{};
    td.Width = W, td.Height = H, td.MipLevels = 1, td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_TYPELESS;
    td.SampleDesc.Count = 1, td.Usage = D3D11_USAGE_DEFAULT, td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(device_->CreateTexture2D(&td, nullptr, remote_tex_.put()))) return;
    D3D11_SHADER_RESOURCE_VIEW_DESC vd{};
    vd.Format = DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;  // GDI's colours are sRGB
    vd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    vd.Texture2D.MipLevels = 1;
    if (FAILED(device_->CreateShaderResourceView(remote_tex_.get(), &vd, remote_srv_.put()))) {
      remote_tex_ = nullptr;
      return;
    }
  }
  ctx_->UpdateSubresource(remote_tex_.get(), 0, nullptr, px.data(), W * 4, 0);
}

void Tv::read_motion() {
  ID3D11Texture2D* tex = cap_->texture();
  if (!tex || fullscreen_) return;
  if (staged_) {  // last time's copy, if the GPU has done it
    D3D11_MAPPED_SUBRESOURCE m{};
    HRESULT hr = ctx_->Map(staging_.get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &m);
    if (hr == DXGI_ERROR_WAS_STILL_DRAWING) return;
    staged_ = false;
    if (SUCCEEDED(hr)) {
      std::vector<uint32_t> px(size_t(staging_w_) * staging_h_);
      for (UINT y = 0; y < staging_h_; ++y)
        memcpy(&px[size_t(y) * staging_w_], static_cast<const uint8_t*>(m.pData) + size_t(y) * m.RowPitch,
               size_t(staging_w_) * 4);
      ctx_->Unmap(staging_.get(), 0);
      motion_.add(grey_cells(px, int(staging_w_), int(staging_h_), motion_.width(), motion_.height()));
    }
  }
  double now = now_ms();
  if (now - motion_at_ < 250) return;
  motion_at_ = now;
  D3D11_TEXTURE2D_DESC d{};
  tex->GetDesc(&d);
  UINT mip = 0;
  while (mip + 1 < d.MipLevels && (d.Width >> mip) > 480) ++mip;
  UINT w = std::max(1u, d.Width >> mip), h = std::max(1u, d.Height >> mip);
  if (!staging_ || w != staging_w_ || h != staging_h_) {
    if (staging_w_) motion_.reset();  // the window changed size: start again
    D3D11_TEXTURE2D_DESC sd{};
    sd.Width = w, sd.Height = h, sd.MipLevels = 1, sd.ArraySize = 1, sd.Format = d.Format;
    sd.SampleDesc.Count = 1, sd.Usage = D3D11_USAGE_STAGING, sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    staging_ = nullptr;
    if (FAILED(device_->CreateTexture2D(&sd, nullptr, staging_.put()))) return;
    staging_w_ = w, staging_h_ = h, staging_mip_ = mip;
  }
  ctx_->CopySubresourceRegion(staging_.get(), 0, 0, 0, 0, tex, D3D11CalcSubresource(mip, 0, d.MipLevels), nullptr);
  staged_ = true;
}

void Tv::add_draws(std::vector<PanelDraw>& draws) const {
  if (!spot_) return;
  if (stand_.width > 0) {
    PanelDraw st;
    st.panel = &stand_;
    st.bare = true;
    draws.push_back(st);
  }
  PanelDraw f;
  f.panel = &frame_;
  f.bare = true;
  draws.push_back(f);
  PanelDraw s;
  s.panel = &screen_;
  s.bare = true;
  s.picture = own_ ? own_->picture : cap_ && cap_->texture() ? cap_->srv(true) : nullptr;  // none: off, a dark screen
  s.uv[0] = crop_.u0, s.uv[1] = crop_.v0, s.uv[2] = crop_.u1, s.uv[3] = crop_.v1;
  draws.push_back(s);
  if (remote_shown_ && remote_srv_) {
    PanelDraw r;
    r.panel = &remote_;
    r.bare = true;
    r.picture = remote_srv_.get();
    draws.push_back(r);
  }
}

}  // namespace fi
