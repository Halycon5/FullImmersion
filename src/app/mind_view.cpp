#include "app/mind_view.h"
#include "core/scene_build.h"
#include <windowsx.h>
#include <shellapi.h>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>

namespace fi {

namespace {

constexpr float kTopDown = -1.553f;  // radians: as near straight down as the camera's basis likes

// --- a one-line question: a small window with a text box, OK and Cancel ---
struct Ask {
  HWND edit = nullptr;
  bool done = false, ok = false;
  std::wstring text;
};

LRESULT CALLBACK ask_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
  auto* a = reinterpret_cast<Ask*>(GetWindowLongPtrW(h, GWLP_USERDATA));
  switch (msg) {
    case WM_CREATE: {
      a = reinterpret_cast<Ask*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
      SetWindowLongPtrW(h, GWLP_USERDATA, LONG_PTR(a));
      HFONT font = HFONT(GetStockObject(DEFAULT_GUI_FONT));
      UINT dpi = GetDpiForWindow(h);
      auto s = [&](int v) { return MulDiv(v, int(dpi), 96); };
      a->edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", a->text.c_str(), WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                                s(12), s(12), s(396), s(24), h, HMENU(100), nullptr, nullptr);
      HWND ok = CreateWindowExW(0, L"BUTTON", L"OK", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, s(236),
                                s(48), s(84), s(28), h, HMENU(IDOK), nullptr, nullptr);
      HWND no = CreateWindowExW(0, L"BUTTON", L"Cancel", WS_CHILD | WS_VISIBLE | WS_TABSTOP, s(324), s(48), s(84),
                                s(28), h, HMENU(IDCANCEL), nullptr, nullptr);
      for (HWND c : {a->edit, ok, no}) SendMessageW(c, WM_SETFONT, WPARAM(font), TRUE);
      SendMessageW(a->edit, EM_SETSEL, 0, -1);
      SetFocus(a->edit);
      return 0;
    }
    case WM_COMMAND:
      if (a && (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL)) {
        if (LOWORD(wp) == IDOK) {
          int n = GetWindowTextLengthW(a->edit);
          std::wstring t(size_t(n) + 1, L'\0');
          GetWindowTextW(a->edit, t.data(), n + 1);
          t.resize(size_t(n));
          a->text = t;
          a->ok = true;
        }
        a->done = true;
      }
      return 0;
    case WM_CLOSE:
      if (a) a->done = true;
      return 0;
  }
  return DefWindowProcW(h, msg, wp, lp);
}

// Asks for a line of text over the room. False if she cancels.
bool ask_text(HWND owner, const std::wstring& question, std::wstring& text) {
  static bool registered = false;
  if (!registered) {
    WNDCLASSEXW wc{sizeof wc};
    wc.lpfnWndProc = ask_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = HBRUSH(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"FullImmersionAsk";
    RegisterClassExW(&wc);
    registered = true;
  }
  Ask a;
  a.text = text;
  UINT dpi = GetDpiForWindow(owner);
  RECT r{0, 0, MulDiv(420, int(dpi), 96), MulDiv(88, int(dpi), 96)};
  AdjustWindowRectExForDpi(&r, WS_CAPTION | WS_SYSMENU, FALSE, WS_EX_DLGMODALFRAME, dpi);
  POINT c;
  GetCursorPos(&c);
  int w = r.right - r.left, h = r.bottom - r.top;
  HWND win = CreateWindowExW(WS_EX_DLGMODALFRAME | WS_EX_TOPMOST, L"FullImmersionAsk", question.c_str(),
                             WS_POPUP | WS_CAPTION | WS_SYSMENU, c.x - w / 2, c.y - h / 2, w, h, owner, nullptr,
                             GetModuleHandleW(nullptr), &a);
  if (!win) return false;
  ShowWindow(win, SW_SHOW);
  SetForegroundWindow(win);
  SetFocus(a.edit);
  MSG m;
  while (!a.done && GetMessageW(&m, nullptr, 0, 0)) {
    if (m.message == WM_QUIT) {
      PostQuitMessage(int(m.wParam));
      break;
    }
    if (!IsDialogMessageW(win, &m)) {  // Enter is OK, Esc is Cancel, Tab moves
      TranslateMessage(&m);
      DispatchMessageW(&m);
    }
  }
  DestroyWindow(win);
  if (!a.ok) return false;
  text = a.text;
  return true;
}

std::wstring w(const std::string& s) { return widen(s); }

bool file_time(const std::wstring& path, FILETIME& t) {
  WIN32_FILE_ATTRIBUTE_DATA d;
  if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &d)) return false;
  t = d.ftLastWriteTime;
  return true;
}

const wchar_t* status_label(StarStatus s) {
  switch (s) {
    case StarStatus::Idea: return L"Idea";
    case StarStatus::Planned: return L"Planned";
    case StarStatus::Active: return L"Active";
    case StarStatus::Waiting: return L"Waiting";
    case StarStatus::Blocked: return L"Blocked";
    case StarStatus::Done: return L"Done";
    default: return L"Dropped";
  }
}
const wchar_t* kind_label(StarKind k) {
  switch (k) {
    case StarKind::Project: return L"Project";
    case StarKind::Goal: return L"Goal";
    case StarKind::Idea: return L"Idea";
    default: return L"Subtask";
  }
}
const wchar_t* link_label(LinkKind k) {
  switch (k) {
    case LinkKind::Part: return L"is part of";
    case LinkKind::Needs: return L"needs";
    case LinkKind::Leads: return L"leads to";
    default: return L"relates to";
  }
}

constexpr UINT kStatus = 100, kKind = 120, kRename = 140, kNote = 141, kOpenSet = 142, kOpen = 143, kSubtask = 144,
               kDelete = 145, kAdd = 160, kFit = 170, kTop = 171, kLegend = 172, kEdit = 173, kLeave = 174,
               kLinkKind = 180, kUnlink = 190, kUnpin = 146, kCentre = 175, kOrbit = 176;

UINT track(HWND hwnd, HMENU m) {
  POINT c;
  GetCursorPos(&c);
  SetForegroundWindow(hwnd);
  UINT cmd = UINT(TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, c.x, c.y, 0, hwnd, nullptr));
  PostMessageW(hwnd, WM_NULL, 0, 0);
  DestroyMenu(m);
  return cmd;
}

}  // namespace

// --- the file ---

void MindView::init(const std::wstring& dir) {
  path_ = dir + L"\\mind.json";
  std::ifstream f(path_, std::ios::binary);
  if (f) {
    std::stringstream ss;
    ss << f.rdbuf();
    std::string err;
    if (map_.from_json(ss.str(), &err)) {
      if (log) log("mind space: " + std::to_string(map_.stars.size()) + " stars, " + std::to_string(map_.links.size()) +
                   " links from mind.json");
      file_time(path_, known_);
    } else {
      file_time(path_, known_);  // (read again only once it changes)
      if (log) log("mind space: mind.json isn't readable (" + err + "); fix it and it's read again");
    }
  } else {
    map_ = starter_mind();
    save();
    if (log) log("mind space: no mind.json yet, wrote a first one");
  }
  cam_.fov_y = 60.0f * kPi / 180.0f;
  library_.log = log;
  library_.start(dir);
}

void MindView::save() {
  if (read_only) {
    save_due_ = false;
    return;
  }
  std::wstring tmp = path_ + L".tmp";
  {
    std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
    f << map_.to_json();
  }
  MoveFileExW(tmp.c_str(), path_.c_str(), MOVEFILE_REPLACE_EXISTING);
  file_time(path_, known_);
  save_due_ = false;
}

void MindView::flush() {
  if (save_due_) save();
}

void MindView::changed() {
  dirty_ = true;
  save_due_ = true;
  save_at_ = double(GetTickCount64()) + 400;
}

void MindView::reload_if_changed() {
  double now = double(GetTickCount64());
  if (save_due_ && now >= save_at_) save();
  if (now - checked_ < 700) return;
  checked_ = now;
  FILETIME t;
  if (!file_time(path_, t) || CompareFileTime(&t, &known_) == 0) return;
  std::ifstream f(path_, std::ios::binary);
  if (!f) return;
  std::stringstream ss;
  ss << f.rdbuf();
  if (ss.str().empty()) return;  // caught mid-write: next time
  known_ = t;
  MindMap m;
  std::string err;
  if (!m.from_json(ss.str(), &err)) {
    if (log) log("mind space: mind.json changed but isn't readable (" + err + "); keeping what's shown");
    return;
  }
  std::string chosen_id = chosen_ >= 0 && chosen_ < (int)map_.stars.size() ? map_.stars[size_t(chosen_)].id : "";
  map_ = std::move(m);
  chosen_ = chosen_id.empty() ? -1 : map_.find(chosen_id);
  hovered_ = -1;
  dirty_ = true;
  if (log) log("mind space: mind.json read again (" + std::to_string(map_.stars.size()) + " stars)");
}

std::optional<AgentReply> MindView::handle(const AgentRequest& req) {
  if (auto lr = library_.handle(req)) return lr;
  bool ch = false;
  auto r = mind_handle(map_, req, ch);
  if (ch) {
    chosen_ = hovered_ = -1;
    dirty_ = true;
    save();
    if (log) log("mind space: " + req.agent + " " + req.path + " " + req.body.substr(0, 160));
  }
  return r;
}

// --- coming and going ---

void MindView::enter(Renderer& r) {
  on_ = true;
  leave_ = false;
  drag_ = Drag::None;
  r.set_space(true);
  aspect_ = r.height() ? float(r.width()) / float(r.height()) : aspect_;
  if (!fitted_) fit(aspect_);
  fitted_ = true;
  dirty_ = true;
  rebuild(r);
}

void MindView::leave(Renderer& r) {
  on_ = false;
  leave_ = false;
  if (drag_ != Drag::None) ReleaseCapture();
  drag_ = Drag::None;
  r.set_space(false);
  flush();
}

View MindView::view(float aspect) const { return View::of_camera(cam_, aspect); }

void MindView::look_at(Vec3 p) {
  Vec3 d = p - cam_.pos;
  if (length(d) < 1e-3f) return;
  d = normalize(d);
  cam_.yaw = std::atan2(d.x, -d.z);
  cam_.pitch = std::clamp(std::asin(std::clamp(d.y, -1.0f, 1.0f)), -1.5f, 1.5f);
}

void MindView::fit(float aspect) {
  // Back from the globe until all of it is in view, looking at its centre a little from above.
  float r = map_.outer() + 6;
  float t = std::tan(cam_.fov_y / 2) * std::min(1.0f, aspect);
  float d = std::clamp(r / std::sin(std::atan(t)) * 0.78f, 20.0f, 3000.0f);  // (the far edge may clip: the stars sit nearer)
  Vec3 from = normalize(Vec3{0, 0.32f, 1});
  cam_.pos = from * d;
  look_at({0, 0, 0});
}

// Where a ray points on a sphere of radius `r` round the centre: its nearer meeting, else the closest it comes.
Vec3 MindView::on_sphere(const Ray& ray, float r) const {
  Vec3 oc = ray.origin;
  float b = dot(oc, ray.dir), c = dot(oc, oc) - r * r, disc = b * b - c;
  if (disc >= 0) {
    float t = -b - std::sqrt(disc);
    if (t < 0) t = -b + std::sqrt(disc);
    if (t > 0) return ray.origin + ray.dir * t;
  }
  float t = std::max(0.0f, -b);
  Vec3 p = ray.origin + ray.dir * t;
  return length(p) > 1e-3f ? normalize(p) * r : Vec3{0, 0, -r};
}

// --- each frame ---

void MindView::frame(float dt, bool keys, HWND hwnd, Renderer& r, Cards& cards) {
  reload_if_changed();
  if (library_.poll()) dirty_ = true;
  aspect_ = r.height() ? float(r.width()) / float(r.height()) : aspect_;
  if (orbit_ && drag_ != Drag::Spin && drag_ != Drag::Star) {  // the globe turns slowly: once round in six minutes
    spin_ = quat_axis_angle({0, 1, 0}, dt * 2 * kPi / 360.0f) * spin_;
    moving_ = true;
  }
  if (keys && library_.reading()) {  // an open book has the keys: turning its pages, Esc to close it
    auto key = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };
    auto pressed = [&](int vk) {
      bool d = key(vk), was = was_down_[vk];
      was_down_[vk] = d;
      return d && !was;
    };
    if (pressed(VK_RIGHT) || pressed(VK_NEXT) || pressed(VK_SPACE) || pressed('D')) library_.turn(1);
    if (pressed(VK_LEFT) || pressed(VK_PRIOR) || pressed(VK_BACK) || pressed('A')) library_.turn(-1);
    if (pressed(VK_ESCAPE)) library_.close();
  } else if (keys) {
    auto key = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };
    auto pressed = [&](int vk) {
      bool d = key(vk), was = was_down_[vk];
      was_down_[vk] = d;
      return d && !was;
    };
    library_keys(hwnd, pressed, key);
    Vec3 f, right, up;
    cam_.basis(f, right, up);
    float ahead = float(key('W') || key(VK_UP)) - float(key('S') || key(VK_DOWN));
    float across = float(key('D') || key(VK_RIGHT)) - float(key('A') || key(VK_LEFT));
    float rise = float(key(VK_SPACE) || key(VK_PRIOR)) - float(key('C') || key(VK_NEXT));
    float turn = float(key('E')) - float(key('Q'));
    // Quicker far out, slower near the stars.
    float speed = std::max(6.0f, length(cam_.pos) * 0.45f) * (key(VK_SHIFT) ? 3.0f : 1.0f);
    if (library_.among_shelves(cam_.pos)) speed = key(VK_SHIFT) ? 9.0f : 3.0f;  // among the shelves: a walk
    Vec3 step = (f * ahead + right * across + Vec3{0, 1, 0} * rise) * (speed * dt);
    if (length(step) > 0) {
      cam_.pos = cam_.pos + step;
      if (length(cam_.pos) > 4000) cam_.pos = normalize(cam_.pos) * 4000;
    }
    cam_.yaw += turn * 1.6f * dt;
    if (pressed('F') && !key(VK_CONTROL)) fit(aspect_);
    if (pressed('T')) look_at({0, 0, 0});
    if (pressed('G')) {  // into the middle, looking out
      cam_.pos = {0, 0, 0};
      cam_.pitch = 0;
    }
    if (pressed('O')) orbit_ = !orbit_;
    if (pressed('H')) legend_ = !legend_;
    if (pressed('N') && pointer_.x >= 0) {
      Ray ray = r.ray_through(cam_, float(pointer_.x), float(pointer_.y));
      if (int s = map_.pick(ray, spin_); s >= 0) add_star(hwnd, StarKind::Task, {}, map_.stars[size_t(s)].id);
      else add_star(hwnd, StarKind::Project, on_sphere(ray, kMindCore));
    }
    if (pressed(VK_F2) && chosen_ >= 0) rename(hwnd, chosen_);
    if (pressed(VK_DELETE) && chosen_ >= 0 && chosen_ < (int)map_.stars.size()) {
      std::wstring q = L"Remove \"" + w(map_.stars[size_t(chosen_)].title) + L"\" and its links?";
      if (MessageBoxW(hwnd, q.c_str(), L"Mind space", MB_YESNO | MB_ICONQUESTION | MB_TOPMOST) == IDYES) {
        map_.remove_star(map_.stars[size_t(chosen_)].id);
        chosen_ = hovered_ = -1;
        changed();
      }
    }
    bool esc = pressed(VK_ESCAPE);
    if (esc && library_.has_found()) {  // the found books settle first
      library_.clear_found();
    } else if (esc && drag_ == Drag::Link) {
      drag_ = Drag::None, link_to_.reset();
      ReleaseCapture();
    } else if (esc) {
      leave_ = true;
    }
  } else {
    was_down_.clear();
  }
  rebuild(r);

  // Names under the stars, facing you; the legend in the corner.
  Vec3 f, right, up;
  cam_.basis(f, right, up);
  labels_.clear();
  std::vector<ID3D11ShaderResourceView*> pics;
  std::vector<bool> tops;
  labels_.reserve(map_.stars.size() + 1);
  for (size_t i = 0; i < map_.stars.size(); ++i) {
    const Star& s = map_.stars[i];
    Vec3 c = rotate(spin_, s.pos);
    float dist = length(c - cam_.pos);
    if (dot(c - cam_.pos, f) < 0) continue;  // behind you
    bool close_by = int(i) == hovered_ || int(i) == chosen_;
    if (!close_by && library_.among_shelves(cam_.pos)) continue;  // among the shelves, the cases' names come first
    std::wstring body = std::wstring(status_label(s.status)) + L" " + kind_label(s.kind);
    if (!s.note.empty()) body += L"  ·  " + w(s.note);
    if (close_by && !s.open.empty()) body += L"\nDouble-click: " + w(s.open);
    Panel p;
    p.exe = "mind";
    p.width = s.kind == StarKind::Goal ? 8.4f : s.kind == StarKind::Project ? 7.4f : s.kind == StarKind::Idea ? 4.6f : 5.6f;
    // Far off, names grow a little so the far side of the globe still reads; never past twice their size.
    p.width *= std::clamp(dist / 70.0f, 1.0f, 2.0f) * (close_by ? 1.15f : 1.0f);
    auto* pic = cards.get(w(s.title), body, status_srgb(s.status), p.aspect);
    float r_ = star_radius(s.kind);
    Vec3 centre = c - up * (r_ * 1.15f + 0.4f + p.panel_height() / 2);
    p.set_pose(centre, f * -1.0f, {std::sin(cam_.yaw), 0, -std::cos(cam_.yaw)});
    labels_.push_back(p);
    pics.push_back(pic);
    tops.push_back(false);
  }
  if (legend_ && !library_.reading() && !library_.among_shelves(cam_.pos)) {  // (among the shelves it'd hide them)
    Panel p;
    p.exe = "mind";
    auto* pic = cards.get(
        L"Mind space",
        L"Green active · amber waiting · red blocked · blue planned · lavender idea · teal done "
        L"· grey dropped\nInnermost: a project's base · each layer out: a layer deeper\nLines: white part of "
        L"· orange needs · gold leads to · blue relates\nWASD fly · Space/C up/down · wheel zoom "
        L"· right-drag look · drag space to turn the globe · drag a star round its shell · Ctrl+drag "
        L"star to star to link · right-click for more · N new star · F see all · T face the middle "
        L"· G go to the middle · O orbit on/off · H hide this · Home back\nThe Library in the middle: L go "
        L"there · click a book to read it · right-click for its links · Ctrl+F find",
        0xC08CFF, p.aspect);
    float d = 2.0f, t = std::tan(cam_.fov_y / 2);
    p.width = 0.95f * d * t;
    Vec3 centre = cam_.pos + f * d - right * (d * t * aspect_ - p.width / 2 - 0.04f * d) -
                  up * (d * t - p.panel_height() / 2 - 0.04f * d);
    p.set_pose(centre, f * -1.0f, {std::sin(cam_.yaw), 0, -std::cos(cam_.yaw)});
    labels_.push_back(p);
    pics.push_back(pic);
    tops.push_back(false);
  }
  library_.labels(cards, cam_, aspect_, labels_, pics, tops);
  draws_.clear();
  for (size_t i = 0; i < labels_.size(); ++i) {
    PanelDraw d;
    d.panel = &labels_[i];
    d.picture = pics[i];
    d.bare = true;
    d.on_top = i < tops.size() && tops[i];
    draws_.push_back(d);
  }
  beams_.clear();
  // Among the shelves the stars' lines stay away (they'd cross the books), unless a star is pointed at or chosen.
  const bool shelves = library_.among_shelves(cam_.pos) && hovered_ < 0 && chosen_ < 0;
  for (auto& l : shelves ? std::vector<MindLine>{} : mind_lines(map_, hovered_ >= 0 ? hovered_ : chosen_, spin_)) {
    Beam b;
    b.from = l.from, b.to = l.to;
    // Lines keep a visible width far off (a beam is metres wide).
    float away = length((l.from + l.to) * 0.5f - cam_.pos);
    b.width = l.width * std::clamp(away / 60.0f, 1.0f, 3.0f);
    for (int k = 0; k < 4; ++k) b.rgba[k] = l.rgba[k];
    b.behind = true;
    beams_.push_back(b);
  }
  if (drag_ == Drag::Link && link_to_ && drag_star_ >= 0 && drag_star_ < (int)map_.stars.size()) {
    Beam b;
    b.from = rotate(spin_, map_.stars[size_t(drag_star_)].pos);
    b.to = *link_to_;
    b.width = 0.3f;
    b.rgba[0] = 1, b.rgba[1] = 1, b.rgba[2] = 1, b.rgba[3] = 0.9f;
    beams_.push_back(b);
  }
}

void MindView::rebuild(Renderer& r) {
  // The stars face you, so they're made again whenever you or the globe move (a few thousand triangles).
  Vec3 f, right, up;
  cam_.basis(f, right, up);
  bool same_view = length(cam_.pos - built_pos_) < 1e-4f && std::fabs(cam_.yaw - built_yaw_) < 1e-5f &&
                   std::fabs(cam_.pitch - built_pitch_) < 1e-5f;
  if (!dirty_ && !moving_ && same_view && built_hover_ == hovered_ && built_chosen_ == chosen_ &&
      built_lib_ == library_.version())
    return;
  scene_ = mind_scene(map_, hovered_, chosen_, spin_, right, up);
  if (library_.ready()) append_scene(scene_, library_.scene());  // the Library stands still in the middle
  built_lib_ = library_.version();
  if (on_) r.set_scene(scene_.indices.empty() ? nullptr : &scene_, L"");
  dirty_ = moving_ = false;
  built_hover_ = hovered_, built_chosen_ = chosen_;
  built_pos_ = cam_.pos, built_yaw_ = cam_.yaw, built_pitch_ = cam_.pitch;
}

// --- the Library ---

void MindView::library_keys(HWND hwnd, const std::function<bool(int)>& pressed, const std::function<bool(int)>& key) {
  bool find = pressed(VK_F3);
  if (key(VK_CONTROL) && pressed('F')) find = true;
  if (find && library_.ready()) {
    std::wstring words;
    if (ask_text(hwnd, L"Find in the Library", words)) {
      if (words.empty()) library_.clear_found();
      else library_.find(narrow(words));
    }
    was_down_.clear();  // (the dialog had the keys)
  }
  if (pressed('L')) go_to_library();
}

void MindView::go_to_library() {
  // Into the middle, at a reader's height, facing the fullest case (the heart of the biggest wing)
  if (!library_.ready()) return;
  const auto& lay = library_.layout();
  cam_.pos = {0, lay.floor_y + 2.2f, 0};
  const CasePlace* best = nullptr;
  for (auto& c : lay.cases)
    if (!best || c.pages.size() > best->pages.size()) best = &c;
  if (best) look_at(best->base + Vec3{0, 2.0f, 0});
  else cam_.pitch = 0;
}

// --- the mouse ---

void MindView::hover_at(POINT local, Renderer& r) {
  pointer_ = local;
  Ray ray = r.ray_through(cam_, float(local.x), float(local.y));
  float ts = 1e30f, tb = 1e30f;
  hovered_ = map_.pick(ray, spin_, &ts);
  int book = library_.pick(ray, &tb);
  if (hovered_ < 0) ts = 1e30f;
  if (book >= 0 && tb < ts) hovered_ = -1;  // the book is nearer
  else book = -1;
  library_.hover(book);
}

void MindView::on_mouse(HWND hwnd, UINT msg, WPARAM wp, POINT local, Renderer& r,
                        const std::function<void()>& take_keys) {
  Ray ray = r.ray_through(cam_, float(local.x), float(local.y));
  bool ctrl = (GET_KEYSTATE_WPARAM(wp) & MK_CONTROL) != 0;
  if (library_.reading()) {  // an open book: clicks and the wheel turn its pages, right-click for its menu
    if (msg == WM_MOUSEWHEEL) library_.turn(GET_WHEEL_DELTA_WPARAM(wp) > 0 ? -1 : 1);
    else if (msg == WM_LBUTTONDOWN) take_keys(), library_.click_page(local.x >= LONG(r.width() / 2));
    else if (msg == WM_RBUTTONUP) library_.reader_menu(hwnd);
    else if (msg == WM_MBUTTONDOWN) library_.close();
    return;
  }
  if (msg == WM_MOUSEWHEEL && drag_ == Drag::None) {
    // Towards what's under the pointer (a star, else the globe's surface there), or away from it.
    float steps = float(GET_WHEEL_DELTA_WPARAM(wp)) / WHEEL_DELTA;
    Vec3 target;
    if (int s = map_.pick(ray, spin_); s >= 0) target = rotate(spin_, map_.stars[size_t(s)].pos);
    else target = ray.origin + ray.dir * std::max(8.0f, std::fabs(length(cam_.pos) - kMindCore));
    Vec3 next = target + (cam_.pos - target) * std::pow(0.8f, steps);
    if (length(next - target) < 3.0f || length(next) > 4000) return;
    cam_.pos = next;
    return;
  }
  switch (msg) {
    case WM_MOUSEMOVE: {
      int dx = local.x - down_.x, dy = local.y - down_.y;
      if (std::abs(dx) + std::abs(dy) > 4) moved_ = true;
      if (drag_ == Drag::Spin) {
        // Turn the globe as if your pointer held it: across turns it round your up, up and down round your right.
        Vec3 f, right, up;
        cam_.basis(f, right, up);
        int mx = local.x - last_.x, my = local.y - last_.y;
        last_ = local;
        Quat q = quat_axis_angle(up, float(mx) * 0.005f) * quat_axis_angle(right, float(my) * 0.005f);
        spin_ = q * spin_;
        moving_ = true;
      } else if (drag_ == Drag::Star && drag_star_ >= 0 && drag_star_ < (int)map_.stars.size()) {
        if (moved_) {  // round its own shell, under the pointer
          Star& s = map_.stars[size_t(drag_star_)];
          Vec3 at = on_sphere(ray, length(s.pos));
          lon_lat_of(rotate(conjugate(spin_), at), s.lon, s.lat);
          s.pinned = true;
          map_.layout();
          changed();
        }
      } else if (drag_ == Drag::Link) {
        hover_at(local, r);
        if (hovered_ >= 0 && hovered_ != drag_star_) {
          link_to_ = rotate(spin_, map_.stars[size_t(hovered_)].pos);
        } else {
          float shell = drag_star_ >= 0 ? map_.shell_of(drag_star_) : kMindCore;
          link_to_ = on_sphere(ray, shell);
        }
        return;
      } else if (drag_ == Drag::Look) {
        cam_.yaw = look_yaw_ + float(dx) * 0.004f;
        cam_.pitch = std::clamp(look_pitch_ - float(dy) * 0.004f, -1.5f, 1.5f);
      }
      if (drag_ == Drag::None) hover_at(local, r);
      return;
    }
    case WM_LBUTTONDOWN: {
      take_keys();
      SetCapture(hwnd);
      down_ = last_ = local;
      moved_ = false;
      hover_at(local, r);
      if (library_.hovered() >= 0) {  // a book: open it
        ReleaseCapture();
        library_.open(library_.hovered());
        return;
      }
      DWORD now = GetTickCount();
      bool twice = hovered_ >= 0 && hovered_ == last_click_star_ && now - last_click_ms_ <= GetDoubleClickTime();
      last_click_ms_ = now, last_click_star_ = hovered_;
      if (twice) {
        ReleaseCapture();
        open_star(hwnd, hovered_);
        last_click_star_ = -1;
        return;
      }
      if (hovered_ >= 0) {
        chosen_ = hovered_;
        drag_star_ = hovered_;
        drag_ = ctrl ? Drag::Link : Drag::Star;
        link_to_.reset();
      } else {
        chosen_ = -1;
        drag_ = Drag::Spin;
      }
      return;
    }
    case WM_LBUTTONUP: {
      Drag was = drag_;
      drag_ = Drag::None;
      ReleaseCapture();
      if (was == Drag::Link) {
        hover_at(local, r);
        link_to_.reset();
        if (hovered_ >= 0 && hovered_ != drag_star_) link_menu(hwnd, drag_star_, hovered_);
      }
      if (was == Drag::Star && moved_ && log && drag_star_ >= 0 && drag_star_ < (int)map_.stars.size())
        log("mind space: moved " + map_.stars[size_t(drag_star_)].id);
      return;
    }
    case WM_RBUTTONDOWN:
    case WM_MBUTTONDOWN:
      take_keys();
      SetCapture(hwnd);
      down_ = last_ = local;
      moved_ = false;
      drag_ = Drag::Look;
      look_yaw_ = cam_.yaw, look_pitch_ = cam_.pitch;
      return;
    case WM_MBUTTONUP:
      drag_ = Drag::None;
      ReleaseCapture();
      return;
    case WM_RBUTTONUP: {
      bool menu = drag_ == Drag::Look && !moved_;
      drag_ = Drag::None;
      ReleaseCapture();
      if (!menu) return;
      hover_at(local, r);
      if (library_.hovered() >= 0) library_.book_menu(hwnd, library_.hovered());
      else if (hovered_ >= 0) star_menu(hwnd, hovered_, local, r);
      else board_menu(hwnd, local, r);
      return;
    }
    default: return;
  }
}

// --- editing ---

void MindView::add_star(HWND hwnd, StarKind kind, Vec3 at, const std::string& part_of) {
  std::wstring title;
  std::wstring q = kind == StarKind::Project ? L"A new project" : kind == StarKind::Goal ? L"A new goal"
                   : kind == StarKind::Idea  ? L"A new idea"
                                             : L"A new subtask";
  if (!ask_text(hwnd, q, title) || title.empty()) return;
  Star s;
  s.title = narrow(title);
  s.id = map_.new_id(s.title);
  s.kind = kind;
  s.status = kind == StarKind::Idea ? StarStatus::Idea : StarStatus::Planned;
  if (part_of.empty() && length(at) > 1e-3f) {  // a base, the way she pointed (in the globe's own turn)
    lon_lat_of(rotate(conjugate(spin_), at), s.lon, s.lat);
    s.pinned = true;
  }
  map_.stars.push_back(s);
  if (!part_of.empty()) map_.links.push_back({s.id, part_of, LinkKind::Part});
  map_.layout();
  chosen_ = int(map_.stars.size()) - 1;
  changed();
  if (log) log("mind space: added " + s.id);
}

void MindView::rename(HWND hwnd, int i) {
  if (i < 0 || i >= (int)map_.stars.size()) return;
  std::wstring t = w(map_.stars[size_t(i)].title);
  if (!ask_text(hwnd, L"Rename", t) || t.empty()) return;
  map_.stars[size_t(i)].title = narrow(t);
  changed();
}

void MindView::open_star(HWND hwnd, int i) {
  if (i < 0 || i >= (int)map_.stars.size()) return;
  const Star& s = map_.stars[size_t(i)];
  if (s.open.empty()) return rename(hwnd, i);
  if (log) log("mind space: opening " + s.open);
  ShellExecuteW(nullptr, L"open", w(s.open).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void MindView::link_menu(HWND hwnd, int from, int to) {
  if (from < 0 || to < 0 || from >= (int)map_.stars.size() || to >= (int)map_.stars.size()) return;
  const std::string a = map_.stars[size_t(from)].id, b = map_.stars[size_t(to)].id;
  auto it = std::find_if(map_.links.begin(), map_.links.end(), [&](const StarLink& l) {
    return (l.from == a && l.to == b) || (l.from == b && l.to == a);
  });
  HMENU m = CreatePopupMenu();
  std::wstring head = w(map_.stars[size_t(from)].title) + L" ...";
  AppendMenuW(m, MF_STRING | MF_GRAYED, 0, head.c_str());
  for (LinkKind k : {LinkKind::Part, LinkKind::Needs, LinkKind::Leads, LinkKind::Relates}) {
    bool now = it != map_.links.end() && it->kind == k && it->from == a;
    std::wstring item = std::wstring(L"... ") + link_label(k) + L" " + w(map_.stars[size_t(to)].title);
    AppendMenuW(m, MF_STRING | (now ? MF_CHECKED : 0), kLinkKind + UINT(k), item.c_str());
  }
  if (it != map_.links.end()) {
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, kUnlink, L"Take the link away");
  }
  UINT cmd = track(hwnd, m);
  if (cmd >= kLinkKind && cmd < kLinkKind + 4) {
    LinkKind k = LinkKind(cmd - kLinkKind);
    if (it != map_.links.end()) *it = {a, b, k};
    else map_.links.push_back({a, b, k});
    changed();
  } else if (cmd == kUnlink && it != map_.links.end()) {
    map_.links.erase(it);
    changed();
  }
}

void MindView::star_menu(HWND hwnd, int i, POINT local, Renderer& r) {
  (void)local, (void)r;
  chosen_ = i;
  Star s = map_.stars[size_t(i)];
  HMENU m = CreatePopupMenu();
  AppendMenuW(m, MF_STRING | MF_GRAYED, 0, w(s.title).c_str());
  AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
  HMENU st = CreatePopupMenu();
  for (int k = 0; k <= int(StarStatus::Dropped); ++k)
    AppendMenuW(st, MF_STRING | (int(s.status) == k ? MF_CHECKED : 0), kStatus + UINT(k), status_label(StarStatus(k)));
  AppendMenuW(m, MF_POPUP, UINT_PTR(st), L"Status");
  HMENU kd = CreatePopupMenu();
  for (int k = 0; k <= int(StarKind::Idea); ++k)
    AppendMenuW(kd, MF_STRING | (int(s.kind) == k ? MF_CHECKED : 0), kKind + UINT(k), kind_label(StarKind(k)));
  AppendMenuW(m, MF_POPUP, UINT_PTR(kd), L"Kind");
  AppendMenuW(m, MF_STRING, kRename, L"Rename...\tF2");
  AppendMenuW(m, MF_STRING, kNote, L"Note...");
  AppendMenuW(m, MF_STRING, kOpenSet, L"What it opens (a link, file or folder)...");
  if (!s.open.empty()) AppendMenuW(m, MF_STRING, kOpen, (L"Open " + w(s.open).substr(0, 60) + L"\tdouble-click").c_str());
  AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(m, MF_STRING, kSubtask, L"Add a subtask...");
  AppendMenuW(m, MF_STRING | MF_GRAYED, 0, L"Link: Ctrl+drag onto another star");
  AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
  if (s.pinned) AppendMenuW(m, MF_STRING, kUnpin, L"Let it find its own place");
  AppendMenuW(m, MF_STRING, kDelete, L"Remove\tDelete");
  UINT cmd = track(hwnd, m);
  if (i >= (int)map_.stars.size() || map_.stars[size_t(i)].id != s.id) return;  // (the file changed meanwhile)
  Star& t = map_.stars[size_t(i)];
  if (cmd >= kStatus && cmd <= kStatus + UINT(StarStatus::Dropped)) {
    t.status = StarStatus(cmd - kStatus);
    changed();
  } else if (cmd >= kKind && cmd <= kKind + UINT(StarKind::Idea)) {
    t.kind = StarKind(cmd - kKind);
    changed();
  } else if (cmd == kRename) {
    rename(hwnd, i);
  } else if (cmd == kNote) {
    std::wstring n = w(t.note);
    if (ask_text(hwnd, L"Note", n)) map_.stars[size_t(i)].note = narrow(n), changed();
  } else if (cmd == kOpenSet) {
    std::wstring o = w(t.open);
    if (ask_text(hwnd, L"Opens (a link, file or folder)", o)) map_.stars[size_t(i)].open = narrow(o), changed();
  } else if (cmd == kOpen) {
    open_star(hwnd, i);
  } else if (cmd == kSubtask) {
    add_star(hwnd, StarKind::Task, {}, t.id);
  } else if (cmd == kUnpin) {
    map_.stars[size_t(i)].pinned = false;
    map_.layout();
    changed();
  } else if (cmd == kDelete) {
    map_.remove_star(t.id);
    chosen_ = hovered_ = -1;
    changed();
  }
}

void MindView::board_menu(HWND hwnd, POINT local, Renderer& r) {
  Vec3 at = on_sphere(r.ray_through(cam_, float(local.x), float(local.y)), kMindCore);
  HMENU m = CreatePopupMenu();
  AppendMenuW(m, MF_STRING, kAdd + UINT(StarKind::Project), L"A project this way...\tN");
  AppendMenuW(m, MF_STRING, kAdd + UINT(StarKind::Goal), L"A goal this way...");
  AppendMenuW(m, MF_STRING, kAdd + UINT(StarKind::Idea), L"An idea this way...");
  AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(m, MF_STRING, kFit, L"See everything\tF");
  AppendMenuW(m, MF_STRING, kTop, L"Face the middle\tT");
  AppendMenuW(m, MF_STRING, kCentre, L"Go to the middle\tG");
  AppendMenuW(m, MF_STRING | (orbit_ ? MF_CHECKED : 0), kOrbit, L"Slowly turning\tO");
  AppendMenuW(m, MF_STRING | (legend_ ? MF_CHECKED : 0), kLegend, L"The legend\tH");
  AppendMenuW(m, MF_STRING, kEdit, L"Edit the map (mind.json)");
  AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(m, MF_STRING, kLeave, L"Back to the city\tHome");
  UINT cmd = track(hwnd, m);
  if (cmd >= kAdd && cmd <= kAdd + UINT(StarKind::Idea)) add_star(hwnd, StarKind(cmd - kAdd), at);
  else if (cmd == kFit) fit(aspect_);
  else if (cmd == kTop) look_at({0, 0, 0});
  else if (cmd == kCentre) cam_.pos = {0, 0, 0}, cam_.pitch = 0;
  else if (cmd == kOrbit) orbit_ = !orbit_;
  else if (cmd == kLegend) legend_ = !legend_;
  else if (cmd == kEdit) {
    flush();
    ShellExecuteW(nullptr, L"open", L"notepad.exe", (L"\"" + path_ + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
  } else if (cmd == kLeave) leave_ = true;
}

}  // namespace fi
