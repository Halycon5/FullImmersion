#include "app/things_app.h"
#include <shellapi.h>
#include <commctrl.h>  // commoncontrols.h needs IMAGELISTDRAWPARAMS, IMAGEINFO and ILD_* from here
#include <commoncontrols.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <sstream>

namespace fi {

namespace {

constexpr double kCheckMs = 2000, kSaidMs = 6000;
constexpr int kFrontW = 480, kFrontH = 640, kSpineW = 144, kTopH = 144, kIcon = 256;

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

Vec3 flat(Vec3 v) {
  v.y = 0;
  return length(v) > 1e-4f ? normalize(v) : Vec3{0, 0, 1};
}

uint32_t mix(uint32_t a, uint32_t b, float k) {  // a toward b
  auto ch = [&](int s) {
    float x = float((a >> s) & 255), y = float((b >> s) & 255);
    return uint32_t(std::clamp(x + (y - x) * k, 0.0f, 255.0f)) << s;
  };
  return ch(16) | ch(8) | ch(0);
}
COLORREF cref(uint32_t rgb) { return RGB((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255); }

// A GDI canvas of w x h, 32-bit, top row first.
struct Canvas {
  HDC dc = nullptr;
  HBITMAP bmp = nullptr;
  HGDIOBJ old = nullptr;
  uint32_t* px = nullptr;
  int w = 0, h = 0;
  Canvas(int w_, int h_) : w(w_), h(h_) {
    dc = CreateCompatibleDC(nullptr);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    px = static_cast<uint32_t*>(bits);
    if (bmp) old = SelectObject(dc, bmp);
    SetBkMode(dc, TRANSPARENT);
  }
  ~Canvas() {
    if (bmp) {
      SelectObject(dc, old);
      DeleteObject(bmp);
    }
    DeleteDC(dc);
  }
  bool ok() const { return px != nullptr; }
  void fill(RECT r, uint32_t rgb) {
    HBRUSH b = CreateSolidBrush(cref(rgb));
    FillRect(dc, &r, b);
    DeleteObject(b);
  }
  void text(const std::wstring& s, RECT r, int px_size, int weight, uint32_t rgb, UINT how) {
    HFONT f = CreateFontW(-px_size, 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    HGDIOBJ was = SelectObject(dc, f);
    SetTextColor(dc, cref(rgb));
    DrawTextW(dc, s.c_str(), -1, &r, how | DT_NOPREFIX);
    SelectObject(dc, was);
    DeleteObject(f);
  }
  std::vector<uint32_t> done() {
    GdiFlush();
    std::vector<uint32_t> out(px, px + size_t(w) * h);
    for (auto& p : out) p |= 0xff000000u;  // GDI leaves alpha at 0
    return out;
  }
};

// The program's own icon, as big as Windows has it (the jumbo list: 256 px), drawn over `bg`.
std::vector<uint32_t> icon_of(const std::wstring& path, uint32_t bg) {
  SHFILEINFOW sfi{};
  if (!SHGetFileInfoW(path.c_str(), 0, &sfi, sizeof sfi, SHGFI_SYSICONINDEX)) return {};
  winrt::com_ptr<IImageList> list;
  if (FAILED(SHGetImageList(SHIL_JUMBO, __uuidof(IImageList), list.put_void())) || !list) return {};
  HICON icon = nullptr;
  if (FAILED(list->GetIcon(sfi.iIcon, ILD_TRANSPARENT, &icon)) || !icon) return {};
  Canvas c(kIcon, kIcon);
  std::vector<uint32_t> out;
  if (c.ok()) {
    c.fill({0, 0, kIcon, kIcon}, bg);
    DrawIconEx(c.dc, 0, 0, icon, kIcon, kIcon, 0, nullptr, DI_NORMAL);
    out = c.done();
  }
  DestroyIcon(icon);
  return out;
}

const wchar_t* kind_of(const ShopItem& it) {
  std::string run = it.run;
  for (auto& ch : run) ch = char(std::tolower((unsigned char)ch));
  if (is_script(run)) return L"SCRIPT";
  if (run.find("://") != std::string::npos) return L"LINK";
  std::string ext = extension_of(run);
  if (ext == ".lnk") return L"SHORTCUT";
  if (ext == ".exe") return L"PROGRAM";
  return ext.empty() ? L"PLACE" : L"FILE";
}

}  // namespace

// --- the list ---

void ThingFront::refresh(double now) {
  if (now - checked_at_ < kCheckMs) return;
  checked_at_ = now;
  int64_t t = write_time(path());
  if (t < 0 && !starters.empty()) {
    if (write_file(path(), things_to_json(starters)) && log) log("things: wrote the starter list to things.json");
    t = write_time(path());
  }
  if (t != file_time_) {
    file_time_ = t;
    load();
  }
}

void ThingFront::load() {
  std::ifstream f(path(), std::ios::binary);
  if (!f) return;
  std::stringstream ss;
  ss << f.rdbuf();
  std::vector<Thing> got;
  std::string err;
  std::vector<std::string> warnings;
  if (!parse_things(ss.str(), got, err, &warnings)) {
    if (log) log("things: " + err + "; keeping the last good list");
    for (size_t i = 0; i < things_.size(); ++i) say(int(i), "things.json: " + err, true);
    return;
  }
  for (auto& w : warnings)
    if (log) log("things: " + w);
  things_ = std::move(got);
  said_.clear();
  if (log) log("things: " + std::to_string(things_.size()) + " things");
  lay_out();
}

void ThingFront::save() {
  if (write_file(path(), things_to_json(things_))) file_time_ = write_time(path());
}

// --- where they are ---

void ThingFront::place(bool map, Vec3 spawn, float spawn_yaw, float floor_y) {
  if (placed_ && map == map_ && std::fabs(floor_y - floor_y_) < 1e-3f && length(spawn - spawn_) < 1e-3f &&
      std::fabs(spawn_yaw - spawn_yaw_) < 1e-5f)
    return;
  placed_ = true;
  map_ = map, spawn_ = spawn, spawn_yaw_ = spawn_yaw, floor_y_ = floor_y;
  lay_out();
}

Vec3 ThingFront::settled(Vec3 bottom) const {
  float y;
  if (ground && ground(bottom.x, bottom.z, bottom.y + 0.25f, 40, y)) bottom.y = y;
  else if (!ground || bottom.y < floor_y_) bottom.y = std::max(bottom.y, floor_y_);
  return bottom;
}

ThingFront::Shape ThingFront::shape_of(const Thing& t, const ThingPose& pose) const {
  Shape s;
  s.pose = pose;
  auto rects = faces_of(t, pose);
  for (size_t i = 0; i < rects.size(); ++i) {
    Panel& p = s.faces[i];
    p.exe = "thing";
    p.title = t.item.name;
    p.width = rects[i].width;
    p.aspect = rects[i].height / rects[i].width;
    p.height = 0;
    p.distance = 1.4f;
    p.set_pose(rects[i].centre, rects[i].out, rects[i].toward);
  }
  return s;
}

void ThingFront::lay_out() {
  shapes_.clear();
  for (auto& t : things_) {
    ThingPose pose = thing_pose(t, map_, spawn_, spawn_yaw_, floor_y_);
    // A new one (or one from a hand-written list) stands on whatever is under it: the desk, a shelf, the floor.
    if (t.settle) {
      Vec3 top = pose.bottom;
      top.y = floor_y_ + 1.3f;
      pose.bottom = settled(top);
    }
    shapes_.push_back(shape_of(t, pose));
  }
}

Vec3 ThingFront::spot_ahead(Vec3 eye, float yaw, float ahead) const {
  Vec3 at = eye + Vec3{std::sin(yaw), 0, -std::cos(yaw)} * ahead;
  return settled(at);  // from eye height down: a table in front of you, else the floor
}

// --- using them ---

std::optional<ThingHit> ThingFront::pick(const Ray& ray) const {
  if (shapes_.empty()) return std::nullopt;
  Room r;
  for (auto& s : shapes_)
    for (auto& f : s.faces) r.panels.push_back(f);
  auto h = r.pick(ray);
  if (!h || h->handle) return std::nullopt;
  return ThingHit{h->panel / 5, h->t};
}

void ThingFront::say(int thing, const std::string& text, bool bad) { said_[thing] = {text, bad, now_ms() + kSaidMs}; }

bool ThingFront::open(int k) {
  if (k < 0 || k >= (int)things_.size()) return false;
  const ShopItem& item = things_[k].item;
  if (!watch_.open_windows) watch_.open_windows = open_windows, watch_.pin = pin, watch_.log = log;
  auto before = item.pin ? watch_.snapshot() : std::set<uint64_t>{};
  Opened o = shell_open(item);
  if (!o.ok) {
    if (log) log("things: couldn't open \"" + item.name + "\" (" + o.command + "): " + o.error);
    say(k, "Couldn't open: " + o.error, true);
    return false;
  }
  if (log) log("things: opened \"" + item.name + "\" (" + o.command + ")");
  say(k, "Opening...", false);
  if (item.pin) watch_.expect(item.name, o, std::move(before));
  return true;
}

void ThingFront::tick(double now) {
  refresh(now);
  hovered_ = -1;
  for (auto it = pictures_.begin(); it != pictures_.end();) {
    if (!it->second.used) it = pictures_.erase(it);
    else {
      it->second.used = false;
      ++it;
    }
  }
  watch_.tick(now);
}

// --- putting them about ---

int ThingFront::add(Thing t, Vec3 bottom, Vec3 out) {
  if (!t.colour) t.colour = colour_for(t.item.name);
  set_thing_pose(t, settled(bottom), flat(out), map_, spawn_, spawn_yaw_, floor_y_);
  things_.push_back(t);
  save();
  lay_out();
  if (log) log("things: put \"" + t.item.name + "\" (" + t.item.run + ") in the world");
  return int(things_.size()) - 1;
}

void ThingFront::remove(int k) {
  if (k < 0 || k >= (int)things_.size()) return;
  if (log) log("things: took \"" + things_[k].item.name + "\" out of the world");
  things_.erase(things_.begin() + k);
  said_.clear();
  save();
  lay_out();
}

void ThingFront::resize(int k, float times) {
  if (k < 0 || k >= (int)things_.size()) return;
  things_[k].size = std::clamp(things_[k].size * times, 0.25f, 6.0f);
  save();
  lay_out();
}

void ThingFront::face(int k, Vec3 eye) {
  if (k < 0 || k >= (int)shapes_.size()) return;
  ThingPose p = shapes_[k].pose;
  set_thing_pose(things_[k], p.bottom, flat(eye - p.bottom), map_, spawn_, spawn_yaw_, floor_y_);
  save();
  lay_out();
}

const Panel* ThingFront::front_panel(int k) const {
  return k >= 0 && k < (int)shapes_.size() ? &shapes_[k].faces[0] : nullptr;
}

void ThingFront::move_live(int k, Vec3 centre, Vec3 out, Vec3 eye) {
  if (k < 0 || k >= (int)things_.size()) return;
  const Thing& t = things_[k];
  ThingPose p;
  if (out.y > 0.7f) {  // pressed down onto a table or a shelf: it stands there, facing you
    p.bottom = centre;
    p.out = flat(eye - centre);
  } else {  // held in the air, or backed against a wall: its front where the carried panel is
    p.out = flat(out);
    p.bottom = centre - p.out * (t.depth() / 2) - Vec3{0, t.height() / 2, 0};
  }
  set_thing_pose(things_[k], p.bottom, p.out, map_, spawn_, spawn_yaw_, floor_y_);
  shapes_[k] = shape_of(things_[k], p);
}

void ThingFront::let_go(int k) {
  if (k < 0 || k >= (int)shapes_.size()) return;
  ThingPose p = shapes_[k].pose;
  p.bottom = settled(p.bottom + Vec3{0, 0.02f, 0});
  set_thing_pose(things_[k], p.bottom, p.out, map_, spawn_, spawn_yaw_, floor_y_);
  shapes_[k] = shape_of(things_[k], p);
  save();
  if (log) log("things: \"" + things_[k].item.name + "\" put down");
}

// --- how they look ---

ID3D11ShaderResourceView* ThingFront::picture(int k, Face face, bool hovered) {
  const Thing& t = things_[k];
  uint32_t colour = t.colour ? t.colour : colour_for(t.item.name);
  std::wstring said;
  bool bad = false;
  if (face == Face::Front)
    if (auto s = said_.find(k); s != said_.end() && s->second.until > now_ms()) said = widen(s->second.text), bad = s->second.bad;
  std::wstring name = widen(t.item.name), note = widen(t.item.note);
  std::wstring key = std::to_wstring(int(face)) + L'\x1f' + name + L'\x1f' + note + L'\x1f' + widen(t.item.run) +
                     L'\x1f' + std::to_wstring(colour) + L'\x1f' + (hovered ? L"h" : L"") + L'\x1f' + said +
                     (bad ? L"!" : L"");
  if (auto it = pictures_.find(key); it != pictures_.end()) {
    it->second.used = true;
    return it->second.srv.get();
  }
  uint32_t dark = mix(colour, 0x141018, 0.62f), deep = mix(colour, 0x0A080E, 0.8f), light = mix(colour, 0xFFFFFF, 0.55f);
  std::vector<uint32_t> px;
  int w = 0, h = 0;

  if (face == Face::Front) {
    w = kFrontW, h = kFrontH;
    Canvas c(w, h);
    if (!c.ok()) return nullptr;
    c.fill({0, 0, w, h}, dark);
    c.fill({0, 0, w, 64}, colour);  // the band across the top, with what kind of thing it is
    c.text(kind_of(t.item), {24, 0, w - 24, 64}, 30, FW_BOLD, 0xFFFFFF, DT_SINGLELINE | DT_VCENTER | DT_LEFT);
    std::wstring run = expand_vars(t.item.run);
    auto ic = icons_.find(run);
    if (ic == icons_.end()) ic = icons_.emplace(run, icon_of(run, dark)).first;
    int ix = (w - kIcon) / 2, iy = 96;
    if (!ic->second.empty()) {
      for (int y = 0; y < kIcon; ++y)
        std::copy_n(&ic->second[size_t(y) * kIcon], kIcon, &c.px[size_t(iy + y) * w + ix]);
    } else {  // no icon: its first letter, big
      c.fill({ix + 28, iy + 28, ix + kIcon - 28, iy + kIcon - 28}, colour);
      c.text(name.substr(0, 1), {ix, iy, ix + kIcon, iy + kIcon}, 150, FW_BOLD, 0xFFFFFF,
             DT_SINGLELINE | DT_VCENTER | DT_CENTER);
    }
    c.text(name, {24, 372, w - 24, 500}, 50, FW_BOLD, 0xFFFFFF, DT_CENTER | DT_WORDBREAK | DT_END_ELLIPSIS);
    if (!note.empty()) c.text(note, {24, 500, w - 24, 566}, 30, FW_NORMAL, light, DT_CENTER | DT_WORDBREAK | DT_END_ELLIPSIS);
    c.fill({0, h - 64, w, h}, deep);
    std::wstring foot = said.empty() ? L"click to open \x00B7 drag to move" : said;
    c.text(foot, {16, h - 64, w - 16, h}, 26, FW_NORMAL, said.empty() ? light : bad ? 0xFF8A80 : 0x9CF0B8,
           DT_SINGLELINE | DT_VCENTER | DT_CENTER | DT_END_ELLIPSIS);
    if (hovered) {  // a bright edge round it
      c.fill({0, 0, w, 8}, light), c.fill({0, h - 8, w, h}, light);
      c.fill({0, 0, 8, h}, light), c.fill({w - 8, 0, w, h}, light);
    }
    px = c.done();
  } else if (face == Face::Left || face == Face::Right) {
    // The spine: its name along it, reading top to bottom, drawn across and turned a quarter.
    w = kSpineW, h = kFrontH;
    Canvas c(h, w);
    if (!c.ok()) return nullptr;
    c.fill({0, 0, h, w}, colour);
    c.fill({0, 0, 40, w}, deep);
    c.fill({h - 40, 0, h, w}, deep);
    c.text(name, {60, 0, h - 60, w}, 54, FW_BOLD, 0xFFFFFF, DT_SINGLELINE | DT_VCENTER | DT_CENTER | DT_END_ELLIPSIS);
    auto across = c.done();
    px.resize(size_t(w) * h);
    for (int y = 0; y < w; ++y)  // across: h wide, w tall; turned clockwise into w wide, h tall
      for (int x = 0; x < h; ++x) px[size_t(x) * w + (w - 1 - y)] = across[size_t(y) * h + x];
  } else if (face == Face::Back) {
    w = kFrontW, h = kFrontH;
    Canvas c(w, h);
    if (!c.ok()) return nullptr;
    c.fill({0, 0, w, h}, deep);
    c.fill({0, 0, w, 24}, colour);
    c.text(name, {32, 60, w - 32, 140}, 40, FW_BOLD, 0xFFFFFF, DT_SINGLELINE | DT_END_ELLIPSIS);
    std::wstring what = widen(t.item.run) + (t.item.args.empty() ? L"" : L" " + widen(t.item.args));
    c.text(what, {32, 150, w - 32, 420}, 26, FW_NORMAL, light, DT_WORDBREAK | DT_END_ELLIPSIS);
    c.text(L"Right-click for bigger, smaller, turn to face me, or take it out of the world.", {32, 470, w - 32, 600}, 24,
           FW_NORMAL, mix(light, 0x808080, 0.3f), DT_WORDBREAK);
    px = c.done();
  } else {  // the top
    w = kFrontW, h = kTopH;
    Canvas c(w, h);
    if (!c.ok()) return nullptr;
    c.fill({0, 0, w, h}, colour);
    c.fill({0, h - 18, w, h}, deep);
    c.text(name, {24, 0, w - 24, h - 18}, 40, FW_BOLD, 0xFFFFFF, DT_SINGLELINE | DT_VCENTER | DT_CENTER | DT_END_ELLIPSIS);
    px = c.done();
  }
  Picture p;
  p.srv = make_picture(device_, px.data(), w, h);
  if (!p.srv) return nullptr;
  auto* srv = p.srv.get();
  pictures_[key] = std::move(p);
  return srv;
}

void ThingFront::add_draws(std::vector<PanelDraw>& draws) {
  for (int k = 0; k < (int)shapes_.size() && k < (int)things_.size(); ++k) {
    static const Face kFaces[5] = {Face::Front, Face::Back, Face::Left, Face::Right, Face::Top};
    for (int f = 0; f < 5; ++f) {
      PanelDraw d;
      d.panel = &shapes_[k].faces[f];
      d.picture = picture(k, kFaces[f], k == hovered_);
      d.bare = true;
      d.hovered = f == 0 && k == hovered_;
      draws.push_back(d);
    }
  }
}

}  // namespace fi
