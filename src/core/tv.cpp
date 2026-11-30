#include "core/tv.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace fi {

namespace {

std::string lower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
  return s;
}
std::string stem(const std::string& exe) {
  std::string e = lower(exe);
  if (e.size() > 4 && e.compare(e.size() - 4, 4, ".exe") == 0) e.resize(e.size() - 4);
  return e;
}

}  // namespace

int pick_session(const std::vector<MediaSession>& sessions, const std::string& current) {
  int best = -1, best_score = 0;
  for (int i = 0; i < (int)sessions.size(); ++i) {
    const auto& s = sessions[i];
    // A song in Spotify isn't for the TV. Browsers call everything music (Chromium tells Windows every tab
    // is), so for them it says nothing.
    if (s.kind == MediaSession::Kind::Music && !is_browser(s.app)) continue;
    int score = 0;
    if (s.status == MediaSession::Status::Playing) score = s.kind == MediaSession::Kind::Video ? 5 : 4;
    else if (s.status == MediaSession::Status::Paused) score = s.app == current ? 3 : 1;
    // On a tie, what's showing stays.
    if (score > best_score || (score == best_score && score > 0 && s.app == current)) best = i, best_score = score;
  }
  return best;
}

int pick_remote_session(const std::vector<MediaSession>& sessions, const std::string& tv, const std::string& current) {
  int best = -1, best_score = 0;
  for (int i = 0; i < (int)sessions.size(); ++i) {
    const auto& s = sessions[i];
    bool playing = s.status == MediaSession::Status::Playing, paused = s.status == MediaSession::Status::Paused;
    int score = 0;
    if (!tv.empty() && s.app == tv) score = 6;
    else if (playing) score = s.app == current ? 5 : 4;
    else if (paused) score = s.app == current ? 3 : 1;
    if (score > best_score) best = i, best_score = score;
  }
  return best;
}

namespace {
constexpr int kBarY0 = 86, kBarY1 = 104, kBarX0 = 40, kBarX1 = kRemoteW - 40;  // the progress bar
constexpr int kButtonsY0 = 122, kButtonsY1 = kRemoteH - 10;
}  // namespace

void remote_button_rect(int i, int& x0, int& y0, int& x1, int& y1) {
  int w = (kBarX1 - kBarX0) / 6;
  x0 = kBarX0 + i * w + 6, x1 = kBarX0 + (i + 1) * w - 6;
  y0 = kButtonsY0, y1 = kButtonsY1;
}

void remote_bar_rect(int& x0, int& y0, int& x1, int& y1) { x0 = kBarX0, y0 = kBarY0, x1 = kBarX1, y1 = kBarY1; }

RemoteHit remote_hit(float u, float v) {
  RemoteHit h;
  float x = u * kRemoteW, y = v * kRemoteH;
  if (y >= kBarY0 - 14 && y <= kBarY1 + 8 && x >= kBarX0 && x <= kBarX1) {  // the bar, a little taller to hit
    h.part = RemoteHit::Part::Progress;
    h.fraction = (x - kBarX0) / float(kBarX1 - kBarX0);
    return h;
  }
  for (int i = 0; i < 6; ++i) {
    int x0, y0, x1, y1;
    remote_button_rect(i, x0, y0, x1, y1);
    if (x >= x0 - 6 && x <= x1 + 6 && y >= y0 && y <= y1) {
      h.part = RemoteHit::Part(i + 1);
      return h;
    }
  }
  return h;
}

std::string media_clock_text(double seconds) {
  long t = seconds < 0 ? 0 : long(seconds + 0.5);
  char buf[32];
  if (t >= 3600) std::snprintf(buf, sizeof buf, "%ld:%02ld:%02ld", t / 3600, (t / 60) % 60, t % 60);
  else std::snprintf(buf, sizeof buf, "%ld:%02ld", t / 60, t % 60);
  return buf;
}

std::string exe_hint(const std::string& app) {
  std::string a = lower(app);
  if (a.empty()) return "";
  if (a == "chrome" || a.rfind("chrome.", 0) == 0) return "chrome";
  if (a == "msedge" || a.find("microsoftedge") != std::string::npos) return "msedge";
  if (a == "308046b0af4a39cb" || a.rfind("firefox", 0) == 0 || a.find("mozilla") != std::string::npos) return "firefox";
  if (a.find("brave") != std::string::npos) return "brave";
  if (a.find("opera") != std::string::npos) return "opera";
  if (a.find("vivaldi") != std::string::npos) return "vivaldi";
  if (a.find('!') != std::string::npos) return "applicationframehost";  // a Store app (Films & TV, ...)
  auto slash = a.find_last_of("\\/");
  if (slash != std::string::npos) a = a.substr(slash + 1);
  return stem(a);
}

bool is_browser(const std::string& app) {
  std::string e = exe_hint(app);
  for (const char* b : {"chrome", "msedge", "firefox", "brave", "opera", "vivaldi"})
    if (e == b) return true;
  return false;
}

uint64_t match_window(const MediaSession& s, const std::vector<OpenWindow>& windows) {
  std::string want = exe_hint(s.app), title = lower(s.title);
  uint64_t best = 0;
  int best_score = 0;
  for (auto& w : windows) {
    std::string e = stem(w.exe), t = lower(w.title);
    bool exe_fits = !want.empty() && (e == want || e.find(want) != std::string::npos ||
                                      (e.size() >= 3 && want.find(e) != std::string::npos));
    bool title_fits = title.size() >= 2 && t.find(title) != std::string::npos;
    int score = (title_fits ? 2 : 0) + (exe_fits ? 1 : 0);
    if (score > best_score) best = w.window, best_score = score;
  }
  return best;
}

void MotionMap::reset() {
  std::fill(heat_.begin(), heat_.end(), 0.0f);
  last_.clear();
  samples_ = 0;
}

namespace {
constexpr float kDecay = 0.96f;  // per sample: at about 4 a second, what moved in the last ten seconds or so
}

void MotionMap::add(const std::vector<uint8_t>& grey) {
  if (grey.size() != heat_.size()) return;
  if (last_.size() != grey.size()) {
    last_ = grey;
    return;
  }
  for (size_t i = 0; i < grey.size(); ++i) {
    bool moved = std::abs(int(grey[i]) - int(last_[i])) > 6;
    heat_[i] = heat_[i] * kDecay + (moved ? 1.0f : 0.0f);
  }
  last_ = grey;
  ++samples_;
}

UvRect MotionMap::rect(float aspect) const {
  UvRect whole;
  if (samples_ < 8) return whole;
  float full = (1 - std::pow(kDecay, float(samples_))) / (1 - kDecay);  // a cell that changed every time
  float hot_at = std::max(1.5f, full * 0.2f);
  std::vector<uint8_t> hot(heat_.size());
  for (size_t i = 0; i < heat_.size(); ++i) hot[i] = heat_[i] >= hot_at;
  // The biggest patch of hot cells: the video. A spinner or a blinking caret is a small one.
  std::vector<int> comp(heat_.size(), -1);
  int best_n = 0, bx0 = 0, by0 = 0, bx1 = -1, by1 = -1;
  std::vector<int> stack;
  for (int start = 0; start < (int)hot.size(); ++start) {
    if (!hot[start] || comp[start] >= 0) continue;
    int n = 0, x0 = w_, y0 = h_, x1 = -1, y1 = -1;
    stack.assign(1, start);
    comp[start] = start;
    while (!stack.empty()) {
      int k = stack.back();
      stack.pop_back();
      int x = k % w_, y = k / w_;
      ++n;
      x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
      // Neighbours up to two cells off: a still patch inside the video (a dark scene's corner) doesn't split it.
      for (int dy = -2; dy <= 2; ++dy)
        for (int dx = -2; dx <= 2; ++dx) {
          int nx = x + dx, ny = y + dy;
          if (nx < 0 || ny < 0 || nx >= w_ || ny >= h_) continue;
          int j = ny * w_ + nx;
          if (hot[j] && comp[j] < 0) comp[j] = start, stack.push_back(j);
        }
    }
    if (n > best_n) best_n = n, bx0 = x0, by0 = y0, bx1 = x1, by1 = y1;
  }
  if (best_n == 0) return whole;
  UvRect r{float(bx0) / w_, float(by0) / h_, float(bx1 + 1) / w_, float(by1 + 1) / h_};
  float area = (r.u1 - r.u0) * (r.v1 - r.v0);
  if (area < 0.06f || area > 0.85f) return whole;  // too small to trust, or the window is all video anyway
  // Round to the nearest usual shape when it's close: what moved may stop short of a still edge of the video.
  float rw = (r.u1 - r.u0) * aspect, rh = r.v1 - r.v0;
  for (float shape : {16.0f / 9, 4.0f / 3, 21.0f / 9}) {
    float ratio = (rw / rh) / shape;
    if (ratio > 0.87f && ratio < 1.15f) {
      if (ratio < 1) {  // too narrow: widen round the middle
        float want = rh * shape / aspect, mid = (r.u0 + r.u1) / 2;
        r.u0 = mid - want / 2, r.u1 = mid + want / 2;
        if (r.u0 < 0) r.u1 -= r.u0, r.u0 = 0;
        if (r.u1 > 1) r.u0 -= r.u1 - 1, r.u1 = 1;
        r.u0 = std::max(0.0f, r.u0);
      } else {  // too short: heighten round the middle
        float want = rw / shape, mid = (r.v0 + r.v1) / 2;
        r.v0 = mid - want / 2, r.v1 = mid + want / 2;
        if (r.v0 < 0) r.v1 -= r.v0, r.v0 = 0;
        if (r.v1 > 1) r.v0 -= r.v1 - 1, r.v1 = 1;
        r.v0 = std::max(0.0f, r.v0);
      }
      break;
    }
  }
  return r;
}

std::vector<uint8_t> grey_cells(const std::vector<uint32_t>& px, int pw, int ph, int w, int h) {
  std::vector<uint8_t> out(size_t(w) * h, 0);
  if (pw <= 0 || ph <= 0 || px.size() < size_t(pw) * ph) return out;
  for (int cy = 0; cy < h; ++cy)
    for (int cx = 0; cx < w; ++cx) {
      int sum = 0, n = 0;
      for (int sy = 0; sy < 3; ++sy)  // nine pixels spread over the cell
        for (int sx = 0; sx < 3; ++sx) {
          int x = std::min(pw - 1, int((cx + (sx + 0.5f) / 3) * pw / w));
          int y = std::min(ph - 1, int((cy + (sy + 0.5f) / 3) * ph / h));
          uint32_t p = px[size_t(y) * pw + x];
          int b = p & 255, g = (p >> 8) & 255, r = (p >> 16) & 255;
          sum += (2 * r + 5 * g + b) / 8, ++n;
        }
      out[size_t(cy) * w + cx] = uint8_t(sum / n);
    }
  return out;
}

namespace {

// A screen this far off its wall, its frame half as far: far walls are drawn with little depth to spare.
constexpr float kOffWall = 0.12f;

Vec3 flat_right(Vec3 out) { return normalize(Vec3{-out.z, 0, out.x}); }  // to your right as you face the screen

// A wall square to `out` right behind the whole of a width x 9/16 screen at `p` (a grid of points, each within a
// few centimetres of the same plane: nothing sticks out, nothing's missing), and nothing between it and `eye`.
bool fits(const Collider& c, Vec3 p, Vec3 out, float width, Vec3 eye) {
  Vec3 r = flat_right(out);
  float hw = width * 0.5f * 0.97f, hh = width * 9.0f / 16.0f * 0.5f * 0.97f;
  float depth0 = 0;
  for (int iy = 0; iy < 3; ++iy)
    for (int ix = 0; ix < 5; ++ix) {
      Vec3 q = p + r * (hw * (float(ix) / 2 - 1)) + Vec3{0, hh * (float(iy) - 1), 0};
      float along = 0;
      Vec3 n;
      if (!c.wall_on(q + out * 0.5f, q - out * 0.5f, along, n)) return false;
      if (dot(n, out) < 0.95f) return false;
      if (ix == 0 && iy == 0) depth0 = along;
      else if (std::fabs(along - depth0) > 0.04f) return false;  // 4 cm either way over the metre
      if (ix % 2 == 0 && iy != 1) {  // the corners and the middles of the long edges: can you see them?
        Vec3 front = q + out * (0.5f - along + 0.1f);
        if (c.wall_on(eye, front, along, n) && along < 0.98f) return false;
      }
    }
  return true;
}

}  // namespace

Collider solid_walls(const Scene& s) {
  Scene solid;
  solid.vertices = s.vertices;
  solid.indices = s.indices;
  for (auto& b : s.batches) {
    if (b.shade != Shade::Lit) continue;  // glass, signs, screens
    if (step_kind(b.material.empty() ? b.texture : b.material) == StepKind::Glass) continue;
    solid.batches.push_back(b);
  }
  Collider c;
  c.build(solid);
  return c;
}

std::optional<TvSpot> find_wall_for_tv(const Collider& c, Vec3 eye, float width, float distance) {
  // Round you in 5 degree steps, out to the first wall; along that wall and up it a little for a clear, flat
  // stretch. Farther walls get bigger TVs (it should look the same size as one `width` wide at `distance`, up to
  // twice as wide); if nothing that big fits anywhere, smaller ones.
  std::optional<TvSpot> far;  // a wall a long way off, if that's all there is
  for (float shrink : {1.0f, 0.75f, 0.55f}) {
    std::optional<TvSpot> best;
    float best_score = 1e9f;
    for (int deg = -180; deg < 180; deg += 5) {
      float yaw = float(deg) * kPi / 180;
      Vec3 dir{std::sin(yaw), 0, -std::cos(yaw)};
      float reach = distance * 4;
      Vec3 a = eye + Vec3{0, 0.15f, 0}, b = a + dir * reach;
      float along = 0;
      Vec3 n;
      if (!c.wall_on(a, b, along, n)) continue;
      float d = along * reach;
      if (d < 2.5f || dot(n, dir * -1.0f) < 0.7f) continue;
      float w = std::clamp(width * d / distance, width, width * 2) * shrink;
      Vec3 out = normalize(Vec3{n.x, 0, n.z}), right = flat_right(out);
      Vec3 hit = a + dir * d;
      for (float lift : {0.0f, 0.5f, 1.0f, 1.6f})
        for (float slide : {0.0f, -0.6f, 0.6f, -1.2f, 1.2f, -1.8f, 1.8f, -2.4f, 2.4f}) {
          Vec3 q = hit + right * slide + Vec3{0, lift, 0};
          if (!c.wall_on(q + out * 0.5f, q - out * 0.5f, along, n)) continue;
          Vec3 p = q + out * (0.5f - along);
          if (!fits(c, p, out, w, eye)) continue;
          float dist = length(Vec3{p.x - eye.x, 0, p.z - eye.z});
          // Near `distance`; off to a side rather than dead ahead (the panels are there) or behind you.
          float side = std::fabs(std::fabs(float(deg)) - 60.0f) / 60.0f;
          float score = std::fabs(dist - distance) / distance + 0.3f * side + 0.1f * std::fabs(slide) + 0.2f * lift;
          if (score < best_score) best_score = score, best = TvSpot{p + out * kOffWall, out, w};
        }
    }
    if (best && length(Vec3{best->centre.x - eye.x, 0, best->centre.z - eye.z}) < distance * 1.8f) return best;
    if (best && shrink == 1.0f) far = best;
  }
  // No wall near enough: a TV on a stand on the floor a few metres off to a side, facing you.
  for (float d : {distance * 0.8f, distance * 0.6f, distance})
    for (int deg : {60, -60, 90, -90, 40, -40, 120, -120}) {
      float yaw = float(deg) * kPi / 180;
      Vec3 dir{std::sin(yaw), 0, -std::cos(yaw)};
      float floor_y = 0;
      Vec3 at = eye + dir * d;
      if (!c.ground(at.x, at.z, eye.y + 0.5f, 4.0f, floor_y)) continue;
      Vec3 aim = Vec3{at.x, floor_y, at.z} - eye;
      if (auto s = wall_on_ray(c, {eye, normalize(aim)}, width, length(aim) + 0.5f)) {
        if (std::fabs(length(Vec3{s->centre.x - at.x, 0, s->centre.z - at.z})) < 0.3f) return s;  // on the floor there
      }
    }
  return far;
}

std::optional<TvSpot> wall_on_ray(const Collider& c, const Ray& r, float width, float reach) {
  float along = 0;
  Vec3 n;
  if (c.wall_on(r.origin, r.origin + r.dir * reach, along, n)) {
    Vec3 out = normalize(Vec3{n.x, 0, n.z});
    Vec3 p = r.origin + r.dir * (along * reach);
    if (dot(out, r.dir * -1.0f) >= 0.2f && fits(c, p, out, width, r.origin)) return TvSpot{p + out * kOffWall, out, width};
    reach = along * reach;  // the floor, if it's this side of the wall
  }
  // On the floor: a TV on a stand there, facing you, its bottom a metre up.
  float h = width * 9.0f / 16.0f;
  for (float t = 0.5f; t < reach; t += 0.1f) {
    Vec3 p = r.origin + r.dir * t;
    float g = 0;
    if (!c.ground(p.x, p.z, p.y + 0.05f, 0.15f, g)) continue;
    Vec3 out{r.origin.x - p.x, 0, r.origin.z - p.z};
    if (length(out) < 0.5f) return std::nullopt;  // at your feet: too near to face you
    out = normalize(out);
    Vec3 centre{p.x, g + 1.0f + h / 2, p.z}, right = flat_right(out);
    for (float y : {-0.5f, 0.0f, 0.5f}) {  // nothing through it
      Vec3 a = centre + Vec3{0, y * h, 0} - right * (width / 2), b = centre + Vec3{0, y * h, 0} + right * (width / 2);
      float al;
      Vec3 nn;
      if (c.wall_on(a, b, al, nn) || c.wall_on(centre + out * 0.3f + Vec3{0, y * h, 0}, centre - out * 0.3f + Vec3{0, y * h, 0}, al, nn))
        return std::nullopt;
    }
    return TvSpot{centre, out, width, 1.0f};
  }
  return std::nullopt;
}

void tv_panels(const TvSpot& s, float aspect, Panel& frame, Panel& screen, Panel& stand) {
  screen = Panel{};
  screen.exe = "tv";
  screen.distance = 1.0f;
  screen.height = 0;
  screen.width = s.width;
  screen.aspect = aspect;
  screen.set_pose(s.centre, s.out);
  constexpr float kBezel = 0.06f;
  frame = screen;
  frame.exe = "tv frame";
  frame.width = s.width + 2 * kBezel;
  frame.aspect = (s.width * aspect + 2 * kBezel) / frame.width;
  frame.set_pose(s.centre - s.out * (kOffWall / 2), s.out);
  stand = frame;
  stand.exe = "tv stand";
  stand.width = 0;
  if (s.stand > 0) {  // a post from the floor up behind the screen, as tall as the 16:9 TV's bottom is high
    float bottom = screen.panel_height() / 2;
    stand.width = 0.1f;
    stand.aspect = (s.stand + bottom) / stand.width;
    stand.set_pose(s.centre - s.out * kOffWall + Vec3{0, -(s.stand + bottom) / 2, 0}, s.out);
  }
}

std::string tv_spot_text(const float desk[4], const TvSpot& s) {
  char buf[256];
  std::snprintf(buf, sizeof buf, "desk %.3f %.3f %.3f %.3f\ntv %.4f %.4f %.4f %.4f %.4f %.3f %.3f\n", desk[0],
                desk[1], desk[2], desk[3], s.centre.x, s.centre.y, s.centre.z, s.out.x, s.out.z, s.width, s.stand);
  return buf;
}

std::optional<TvSpot> tv_spot_from_text(const std::string& text, const float desk[4]) {
  std::istringstream in(text);
  std::string word;
  float d[4];
  TvSpot s;
  if (!(in >> word) || word != "desk" || !(in >> d[0] >> d[1] >> d[2] >> d[3])) return std::nullopt;
  for (int i = 0; i < 4; ++i)
    if (std::fabs(d[i] - desk[i]) > 0.01f) return std::nullopt;  // hung for another desk
  if (!(in >> word) || word != "tv" || !(in >> s.centre.x >> s.centre.y >> s.centre.z >> s.out.x >> s.out.z >> s.width))
    return std::nullopt;
  if (!(in >> s.stand)) s.stand = 0;
  s.out.y = 0;
  if (length(s.out) < 0.5f || s.width < 0.2f || s.width > 20) return std::nullopt;
  s.out = normalize(s.out);
  return s;
}

}  // namespace fi
