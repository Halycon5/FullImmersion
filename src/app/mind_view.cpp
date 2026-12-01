#include "app/mind_view.h"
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
               kLinkKind = 180, kUnlink = 190;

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
      int placed = map_.place_unplaced();
      if (log) log("mind space: " + std::to_string(map_.stars.size()) + " stars, " + std::to_string(map_.links.size()) +
                   " links from mind.json");
      file_time(path_, known_);
      if (placed) save();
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
  if (map_.place_unplaced()) changed();
  dirty_ = true;
  if (log) log("mind space: mind.json read again (" + std::to_string(map_.stars.size()) + " stars)");
}

std::optional<AgentReply> MindView::handle(const AgentRequest& req) {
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
  built_hover_ = built_chosen_ = -2;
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

View MindView::view(float aspect) const {
  View v = View::of_camera(cam_, aspect);
  v.floor_y = 0;  // the board
  return v;
}

void MindView::fit(float aspect) {
  float cx, cz, half;
  map_.bounds(cx, cz, half);
  // Each way: the board's extent across against the view's width, along against its height.
  float lx = 1e30f, hx = -1e30f, lz = 1e30f, hz = -1e30f;
  for (auto& s : map_.stars) lx = std::min(lx, s.x), hx = std::max(hx, s.x), lz = std::min(lz, s.z), hz = std::max(hz, s.z);
  float hw = map_.stars.empty() ? half : (hx - lx) / 2 + 8, hd = map_.stars.empty() ? half : (hz - lz) / 2 + 8;
  float t = std::tan(cam_.fov_y / 2);
  float h = std::max(hd / t, hw / (t * aspect));
  cam_.pos = {cx, std::clamp(h, 8.0f, 800.0f), cz};
  cam_.yaw = 0;
  cam_.pitch = kTopDown;
}

void MindView::top_down() {
  // Straight down onto what's in the middle of the view now.
  Vec3 f, rr, u;
  cam_.basis(f, rr, u);
  if (auto p = on_board({cam_.pos, f})) {
    float h = std::max(4.0f, length(*p - cam_.pos));
    cam_.pos = {p->x, h, p->z};
  }
  cam_.pitch = kTopDown;
}

std::optional<Vec3> MindView::on_board(const Ray& ray, float y) const {
  if (std::fabs(ray.dir.y) < 1e-4f) return std::nullopt;
  float t = (y - ray.origin.y) / ray.dir.y;
  if (t <= 0) return std::nullopt;
  return ray.origin + ray.dir * t;
}

// --- each frame ---

void MindView::frame(float dt, bool keys, HWND hwnd, Renderer& r, Cards& cards) {
  reload_if_changed();
  aspect_ = r.height() ? float(r.width()) / float(r.height()) : aspect_;
  if (keys) {
    auto key = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };
    auto pressed = [&](int vk) {
      bool d = key(vk), was = was_down_[vk];
      was_down_[vk] = d;
      return d && !was;
    };
    Vec3 flat{std::sin(cam_.yaw), 0, -std::cos(cam_.yaw)}, side{std::cos(cam_.yaw), 0, std::sin(cam_.yaw)};
    float ahead = float(key('W') || key(VK_UP)) - float(key('S') || key(VK_DOWN));
    float across = float(key('D') || key(VK_RIGHT)) - float(key('A') || key(VK_LEFT));
    float rise = float(key(VK_SPACE) || key(VK_PRIOR)) - float(key('C') || key(VK_NEXT));
    float turn = float(key('E')) - float(key('Q'));
    float speed = std::max(4.0f, cam_.pos.y * 0.9f) * (key(VK_SHIFT) ? 3.0f : 1.0f);
    cam_.pos = cam_.pos + (flat * ahead + side * across) * (speed * dt);
    cam_.pos.y = std::clamp(cam_.pos.y + rise * speed * dt, 1.5f, 800.0f);
    cam_.yaw += turn * 1.6f * dt;
    if (pressed('F')) fit(aspect_);
    if (pressed('T')) top_down();
    if (pressed('H')) legend_ = !legend_;
    if (pressed('N') && pointer_.x >= 0) {
      Ray ray = r.ray_through(cam_, float(pointer_.x), float(pointer_.y));
      if (auto p = on_board(ray)) add_star(hwnd, StarKind::Task, *p);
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
    if (esc && drag_ == Drag::Link) {
      drag_ = Drag::None, link_to_.reset();
      ReleaseCapture();
    } else if (esc) {
      leave_ = true;
    }
  } else {
    was_down_.clear();
  }
  rebuild(r);

  // What's drawn besides the stars: their names, the links, the legend.
  Vec3 f, right, up;
  cam_.basis(f, right, up);
  labels_.clear();
  std::vector<ID3D11ShaderResourceView*> pics;
  labels_.reserve(map_.stars.size() + 1);
  for (size_t i = 0; i < map_.stars.size(); ++i) {
    const Star& s = map_.stars[i];
    bool close_by = int(i) == hovered_ || int(i) == chosen_;
    std::wstring body = std::wstring(status_label(s.status)) + L" " + kind_label(s.kind);
    if (!s.note.empty()) body += L"  ·  " + w(s.note);
    if (close_by && !s.open.empty()) body += L"\nDouble-click: " + w(s.open);
    Panel p;
    p.exe = "mind";
    p.width = s.kind == StarKind::Goal ? 8.4f : s.kind == StarKind::Project ? 7.4f : s.kind == StarKind::Idea ? 4.6f : 5.6f;
    if (close_by) p.width *= 1.15f;
    auto* pic = cards.get(w(s.title), body, status_srgb(s.status), p.aspect);
    float r_ = star_radius(s.kind);
    Vec3 centre = s.core() - up * (r_ * 1.15f + 0.4f + p.panel_height() / 2);
    p.set_pose(centre, f * -1.0f, {std::sin(cam_.yaw), 0, -std::cos(cam_.yaw)});
    labels_.push_back(p);
    pics.push_back(pic);
  }
  if (legend_) {  // in the corner of the view, as if held up in front of you
    Panel p;
    p.exe = "mind";
    auto* pic = cards.get(
        L"Mind space",
        L"Green active · amber waiting · red blocked · blue planned · lavender idea · teal done "
        L"· grey dropped\nLines: white part of · orange needs · gold leads to · blue relates "
        L"(brighter at the end it points to)\nWASD fly · Space/C up/down · Q/E turn · wheel zoom · drag "
        L"a star to move it · Ctrl+drag star to star to link · right-click for more · N new star · F "
        L"see all · H hide this · Home back",
        0xC08CFF, p.aspect);
    float d = 2.0f, t = std::tan(cam_.fov_y / 2);
    p.width = 0.95f * d * t;  // about a quarter of the view's width on a wide monitor
    Vec3 centre = cam_.pos + f * d - right * (d * t * aspect_ - p.width / 2 - 0.04f * d) -
                  up * (d * t - p.panel_height() / 2 - 0.04f * d);
    p.set_pose(centre, f * -1.0f, {std::sin(cam_.yaw), 0, -std::cos(cam_.yaw)});
    labels_.push_back(p);
    pics.push_back(pic);
  }
  draws_.clear();
  for (size_t i = 0; i < labels_.size(); ++i) {
    PanelDraw d;
    d.panel = &labels_[i];
    d.picture = pics[i];
    d.bare = true;
    draws_.push_back(d);
  }
  beams_.clear();
  for (auto& l : mind_lines(map_, hovered_ >= 0 ? hovered_ : chosen_)) {
    Beam b;
    b.from = l.from, b.to = l.to, b.width = l.width;
    for (int k = 0; k < 4; ++k) b.rgba[k] = l.rgba[k];
    b.behind = true;
    beams_.push_back(b);
  }
  if (drag_ == Drag::Link && link_to_ && drag_star_ >= 0 && drag_star_ < (int)map_.stars.size()) {
    Beam b;
    b.from = map_.stars[size_t(drag_star_)].core();
    b.to = *link_to_;
    b.width = 0.14f;
    b.rgba[0] = 1, b.rgba[1] = 1, b.rgba[2] = 1, b.rgba[3] = 0.9f;
    beams_.push_back(b);
  }
}

void MindView::rebuild(Renderer& r) {
  if (!dirty_ && built_hover_ == hovered_ && built_chosen_ == chosen_) return;
  scene_ = mind_scene(map_, hovered_, chosen_);
  if (on_) r.set_scene(scene_.indices.empty() ? nullptr : &scene_, L"");
  dirty_ = false;
  built_hover_ = hovered_, built_chosen_ = chosen_;
}

// --- the mouse ---

void MindView::hover_at(POINT local, Renderer& r) {
  pointer_ = local;
  hovered_ = map_.pick(r.ray_through(cam_, float(local.x), float(local.y)));
}

void MindView::on_mouse(HWND hwnd, UINT msg, WPARAM wp, POINT local, Renderer& r,
                        const std::function<void()>& take_keys) {
  Ray ray = r.ray_through(cam_, float(local.x), float(local.y));
  bool ctrl = (GET_KEYSTATE_WPARAM(wp) & MK_CONTROL) != 0;
  if (msg == WM_MOUSEWHEEL && drag_ == Drag::None) {
    // Towards the point under the pointer (or away from it), like a map.
    float steps = float(GET_WHEEL_DELTA_WPARAM(wp)) / WHEEL_DELTA;
    Vec3 target;
    if (int s = map_.pick(ray); s >= 0) target = map_.stars[size_t(s)].core();
    else if (auto p = on_board(ray)) target = *p;
    else target = cam_.pos + ray.dir * 20.0f;
    Vec3 to = cam_.pos - target;
    float k = std::pow(0.8f, steps);
    Vec3 next = target + to * k;
    if (next.y < 1.5f || next.y > 800.0f || length(next - target) < 1.0f) return;
    cam_.pos = next;
    return;
  }
  switch (msg) {
    case WM_MOUSEMOVE: {
      int dx = local.x - down_.x, dy = local.y - down_.y;
      if (std::abs(dx) + std::abs(dy) > 4) moved_ = true;
      if (drag_ == Drag::Pan) {
        if (auto p = on_board(ray)) {
          Vec3 d = grab_ - *p;
          cam_.pos.x += d.x, cam_.pos.z += d.z;
        }
      } else if (drag_ == Drag::Star && drag_star_ >= 0 && drag_star_ < (int)map_.stars.size()) {
        if (auto p = on_board(ray, kStarHeight); p && moved_) {
          Star& s = map_.stars[size_t(drag_star_)];
          s.x = p->x + grab_.x, s.z = p->z + grab_.z;
          s.placed = true;
          changed();
        }
      } else if (drag_ == Drag::Link) {
        hover_at(local, r);
        if (hovered_ >= 0 && hovered_ != drag_star_) link_to_ = map_.stars[size_t(hovered_)].core();
        else link_to_ = on_board(ray, kStarHeight);
        return;
      } else if (drag_ == Drag::Look) {
        cam_.yaw = look_yaw_ + float(dx) * 0.004f;
        cam_.pitch = std::clamp(look_pitch_ - float(dy) * 0.004f, kTopDown, 0.6f);
      }
      if (drag_ == Drag::None) hover_at(local, r);
      return;
    }
    case WM_LBUTTONDOWN: {
      take_keys();
      SetCapture(hwnd);
      down_ = local;
      moved_ = false;
      hover_at(local, r);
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
        if (ctrl) {
          drag_ = Drag::Link;
          link_to_.reset();
        } else {
          drag_ = Drag::Star;
          const Star& s = map_.stars[size_t(hovered_)];
          Vec3 at = on_board(ray, kStarHeight).value_or(s.core());
          grab_ = {s.x - at.x, 0, s.z - at.z};
        }
      } else {
        chosen_ = -1;
        if (auto p = on_board(ray)) {
          grab_ = *p;
          drag_ = Drag::Pan;
        }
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
      down_ = local;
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
      if (hovered_ >= 0) star_menu(hwnd, hovered_, local, r);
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
  s.x = at.x, s.z = at.z;
  s.placed = part_of.empty();
  map_.stars.push_back(s);
  if (!part_of.empty()) {
    map_.links.push_back({s.id, part_of, LinkKind::Part});
    map_.place_unplaced();
  }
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
    add_star(hwnd, StarKind::Task, t.core(), t.id);
  } else if (cmd == kDelete) {
    map_.remove_star(t.id);
    chosen_ = hovered_ = -1;
    changed();
  }
}

void MindView::board_menu(HWND hwnd, POINT local, Renderer& r) {
  std::optional<Vec3> at = on_board(r.ray_through(cam_, float(local.x), float(local.y)));
  HMENU m = CreatePopupMenu();
  UINT here = at ? 0 : MF_GRAYED;
  AppendMenuW(m, MF_STRING | here, kAdd + UINT(StarKind::Project), L"A project here...");
  AppendMenuW(m, MF_STRING | here, kAdd + UINT(StarKind::Task), L"A subtask here...\tN");
  AppendMenuW(m, MF_STRING | here, kAdd + UINT(StarKind::Goal), L"A goal here...");
  AppendMenuW(m, MF_STRING | here, kAdd + UINT(StarKind::Idea), L"An idea here...");
  AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(m, MF_STRING, kFit, L"See everything\tF");
  AppendMenuW(m, MF_STRING, kTop, L"Look straight down\tT");
  AppendMenuW(m, MF_STRING | (legend_ ? MF_CHECKED : 0), kLegend, L"The legend\tH");
  AppendMenuW(m, MF_STRING, kEdit, L"Edit the map (mind.json)");
  AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(m, MF_STRING, kLeave, L"Back to the city\tHome");
  UINT cmd = track(hwnd, m);
  if (cmd >= kAdd && cmd <= kAdd + UINT(StarKind::Idea) && at) add_star(hwnd, StarKind(cmd - kAdd), *at);
  else if (cmd == kFit) fit(aspect_);
  else if (cmd == kTop) top_down();
  else if (cmd == kLegend) legend_ = !legend_;
  else if (cmd == kEdit) {
    flush();
    ShellExecuteW(nullptr, L"open", L"notepad.exe", (L"\"" + path_ + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
  } else if (cmd == kLeave) leave_ = true;
}

}  // namespace fi
