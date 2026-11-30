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

std::string Tv::showing() const { return cap_ ? app_ + ": " + title_ : ""; }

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
  if (now - checked_at_ > 500) {
    checked_at_ = now;
    auto sessions = media_.sessions();
    int i = pick_session(sessions, app_);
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
  if (cap_) {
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
  if (cap_ && cap_->width() && cap_->height())
    aspect = ((crop_.v1 - crop_.v0) * float(cap_->height())) / std::max(1e-3f, (crop_.u1 - crop_.u0) * float(cap_->width()));
  aspect = std::clamp(aspect, 0.2f, 2.5f);
  TvSpot s = *spot_;
  if (aspect > 9.0f / 16) s.width = spot_->width * (9.0f / 16) / aspect;  // a tall picture: as high, narrower
  tv_panels(s, aspect, frame_, screen_, stand_);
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
  s.picture = cap_ && cap_->texture() ? cap_->srv(true) : nullptr;  // none: the TV is off, a dark screen
  s.uv[0] = crop_.u0, s.uv[1] = crop_.v0, s.uv[2] = crop_.u1, s.uv[3] = crop_.v1;
  draws.push_back(s);
}

}  // namespace fi
