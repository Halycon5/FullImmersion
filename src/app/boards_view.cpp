#include "app/boards_view.h"
#include <algorithm>
#include <chrono>
#include <fstream>
#include <sstream>

namespace fi {

namespace {

std::string read_file(const std::wstring& path) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return {};
  std::stringstream ss;
  ss << f.rdbuf();
  std::string s = ss.str();
  if (s.size() >= 3 && (unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF)
    s = s.substr(3);  // PowerShell's UTF-8 writes a BOM
  return s;
}

bool read_json(const std::wstring& path, json::Value& v) {
  std::string s = read_file(path);
  return !s.empty() && json::parse(s, v);
}

// Files in a folder matching a pattern, with their write time and size: what changing looks like.
void stamp(const std::wstring& pattern, std::string& sig, std::vector<std::wstring>* names = nullptr) {
  WIN32_FIND_DATAW fd;
  HANDLE h = FindFirstFileW(pattern.c_str(), &fd);
  if (h == INVALID_HANDLE_VALUE) return;
  do {
    if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
    sig += narrow(fd.cFileName) + ":" + std::to_string(fd.ftLastWriteTime.dwLowDateTime) + ":" +
           std::to_string(fd.nFileSizeLow) + ";";
    if (names) names->push_back(fd.cFileName);
  } while (FindNextFileW(h, &fd));
  FindClose(h);
}

int64_t now_utc() {
  return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

bool good_id(const std::string& id) {
  if (id.empty() || id.size() > 40) return false;
  return std::all_of(id.begin(), id.end(), [](unsigned char c) { return std::islower(c) || std::isdigit(c) || c == '-'; });
}

COLORREF tone_colour(Tone t) {
  switch (t) {
    case Tone::Good: return RGB(127, 224, 160);
    case Tone::Bad: return RGB(255, 132, 132);
    case Tone::Warn: return RGB(255, 211, 111);
    case Tone::Dim: return RGB(140, 130, 162);
    default: return RGB(240, 232, 255);
  }
}

AgentReply reply(int status, const std::string& body) {
  AgentReply r;
  r.status = status;
  r.body = body;
  return r;
}
AgentReply error(int status, const std::string& msg) { return reply(status, "{\"error\":" + json::quote(msg) + "}"); }

}  // namespace

void BoardsView::init(ID3D11Device* device, std::vector<std::wstring> dirs) {
  device_ = device;
  dirs_ = std::move(dirs);
  for (auto& d : dirs_) CreateDirectoryW(d.c_str(), nullptr);
}

void BoardsView::reload() {
  // Has anything changed in the folders?
  std::string sig;
  for (auto& d : dirs_) {
    sig += narrow(d) + "|";
    stamp(d + L"\\finance\\*.json", sig);
    stamp(d + L"\\era\\*.json", sig);
    stamp(d + L"\\tasks.json", sig);
    stamp(d + L"\\places.json", sig);
    stamp(d + L"\\*.board.json", sig);
  }
  if (sig == seen_) return;
  seen_ = sig;
  from_files_.clear();
  tasks_snap_.reset();

  // The bank, from the first folder that has data for it. finance\bank.json is a whole bank board (core/boards.h's
  // shape) that the refresh job builds from Claude's Personal Finance; it wins over Era's raw answers in era\.
  for (auto& d : dirs_) {
    Board pf;
    std::string err;
    std::string text = read_file(d + L"\\finance\\bank.json");
    if (!text.empty() && board_from_json(text, pf, err)) {
      pf.id = "bank";
      if (pf.title.empty()) pf.title = "Bank";
      if (pf.source.empty()) pf.source = "Claude Personal Finance";
      from_files_.push_back(std::move(pf));
      break;
    }
    json::Value a, r, c;
    bool ha = read_json(d + L"\\era\\accounts.json", a), hr = read_json(d + L"\\era\\recurring.json", r),
         hc = read_json(d + L"\\era\\cashflow.json", c);
    if (!ha && !hr && !hc) continue;
    Board b = bank_from_era(ha ? &a : nullptr, hr ? &r : nullptr, hc ? &c : nullptr);
    from_files_.push_back(std::move(b));
    break;
  }
  for (auto& d : dirs_) {
    json::Value t;
    if (read_json(d + L"\\tasks.json", t)) {
      tasks_snap_ = std::move(t);
      break;
    }
  }
  // Where boards stand, if not where they'd go by themselves: places.json, {"<id>": {"x","y","z","yaw","width"}}.
  places_.clear();
  for (auto it = dirs_.rbegin(); it != dirs_.rend(); ++it) {  // earlier folders win
    json::Value p;
    if (!read_json(*it + L"\\places.json", p) || p.kind != json::Value::Kind::Object) continue;
    for (auto& [id, v] : p.o) {
      if (v.kind != json::Value::Kind::Object) continue;
      BoardPlace pl;
      pl.x = float(v.num("x", 0)), pl.y = float(v.num("y", 0)), pl.z = float(v.num("z", 0));
      pl.yaw = float(v.num("yaw", 0)), pl.width = std::clamp(float(v.num("width", pl.width)), 0.3f, 12.0f);
      places_[id] = pl;
    }
  }
  // Ready-made boards; the same id in an earlier folder wins.
  for (auto& d : dirs_) {
    std::string ignore;
    std::vector<std::wstring> names;
    stamp(d + L"\\*.board.json", ignore, &names);
    for (auto& n : names) {
      Board b;
      std::string err;
      if (!board_from_json(read_file(d + L"\\" + n), b, err)) continue;
      if (b.id == "bank" || b.id == "tasks") continue;
      if (std::any_of(from_files_.begin(), from_files_.end(), [&](const Board& x) { return x.id == b.id; })) continue;
      from_files_.push_back(std::move(b));
    }
  }
}

void BoardsView::frame(double now_ms, const std::vector<Agent>& agents, std::vector<Panel>& panels,
                       std::vector<ID3D11ShaderResourceView*>& pictures) {
  if (!device_) return;
  if (now_ms >= next_read_ && carrying_.empty()) {
    reload();
    next_read_ = now_ms + 3000;
  }
  int64_t now_s = now_utc();
  std::vector<LiveAgent> live;
  for (auto& a : agents) live.push_back({a.name, a.state, a.says});
  std::vector<const Board*> boards;
  for (auto& b : from_files_) boards.push_back(&b);
  Board tasks = tasks_board(tasks_snap_ ? &*tasks_snap_ : nullptr, live, iso_utc(now_s));
  boards.push_back(&tasks);
  // The bank first, then the tasks, then the rest: the order their default places go in.
  std::stable_sort(boards.begin(), boards.end(), [](const Board* x, const Board* y) {
    auto rank = [](const Board* b) { return b->id == "bank" ? 0 : b->id == "tasks" ? 1 : 2; };
    return rank(x) < rank(y);
  });

  ids_up_.clear();
  shown_ids_.clear();
  shown_.clear();
  int extra = 0;
  for (auto* b : boards) {
    ids_up_.push_back(b->id);
    Painted& p = painted_[b->id];
    if (!paint(*b, now_s, p)) continue;
    int slot = b->id == "bank" || b->id == "tasks" ? 0 : extra++;
    auto placed = places_.find(b->id);
    BoardPlace pl = placed != places_.end() ? placed->second : b->place ? *b->place : default_place(b->id, slot);
    Panel c;
    c.exe = "board";
    c.title = b->title;
    c.width = pl.width;
    c.aspect = p.aspect;
    c.distance = 1;
    c.height = 0;
    float yaw = pl.yaw * kPi / 180;
    c.set_pose({pl.x, pl.y, pl.z}, {std::sin(yaw), 0, -std::cos(yaw)});
    panels.push_back(c);
    pictures.push_back(p.srv.get());
    shown_ids_.push_back(b->id);
    shown_.push_back(c);
  }
  for (auto it = painted_.begin(); it != painted_.end();)
    it = std::find(ids_up_.begin(), ids_up_.end(), it->first) == ids_up_.end() ? painted_.erase(it) : std::next(it);
}

void BoardsView::move_live(const std::string& id, Vec3 centre, Vec3 out) {
  carrying_ = id;
  BoardPlace pl;
  if (auto it = places_.find(id); it != places_.end()) pl = it->second;
  else
    for (size_t k = 0; k < shown_ids_.size(); ++k)
      if (shown_ids_[k] == id) pl.width = shown_[k].width;
  pl.x = centre.x, pl.y = centre.y, pl.z = centre.z;
  pl.yaw = std::atan2(out.x, -out.z) * 180 / kPi;  // (the way its face looks, as places.json has it)
  places_[id] = pl;
}

void BoardsView::let_go(const std::string& id) {
  carrying_.clear();
  if (dirs_.empty()) return;
  // places.json in the first folder: what's there kept, this board's spot written over.
  std::wstring file = dirs_[0] + L"\\places.json";
  json::Value all;
  if (!read_json(file, all) || all.kind != json::Value::Kind::Object) all = json::Value{}, all.kind = json::Value::Kind::Object;
  auto it = places_.find(id);
  if (it == places_.end()) return;
  std::string o = "{";
  bool first = true;
  auto put = [&](const std::string& k, const BoardPlace& p) {
    o += std::string(first ? "\n  " : ",\n  ") + json::quote(k) + ": {\"x\": " + json::number(p.x) + ", \"y\": " +
         json::number(p.y) + ", \"z\": " + json::number(p.z) + ", \"yaw\": " + json::number(p.yaw) +
         ", \"width\": " + json::number(p.width) + "}";
    first = false;
  };
  for (auto& [k, v] : all.o) {
    if (k == id || v.kind != json::Value::Kind::Object) continue;
    BoardPlace p;
    p.x = float(v.num("x", 0)), p.y = float(v.num("y", 0)), p.z = float(v.num("z", 0));
    p.yaw = float(v.num("yaw", 0)), p.width = float(v.num("width", p.width));
    put(k, p);
  }
  put(id, it->second);
  o += "\n}\n";
  CreateDirectoryW(dirs_[0].c_str(), nullptr);
  std::ofstream f(file, std::ios::binary | std::ios::trunc);
  f << o;
  next_read_ = 0;
}

// --- painting ---

bool BoardsView::paint(const Board& b, int64_t now_s, Painted& out) {
  // What the picture shows: the board, and how old it is to the minute (the "3 h ago" moves on).
  int64_t at = parse_iso(b.as_of);
  int64_t age = at > 0 ? std::max<int64_t>(0, now_s - at) : -1;
  std::string key = board_to_json(b) + "|" + std::to_string(age < 0 ? -1 : age / 60);
  if (key == out.key && out.srv) return true;

  const int W = 1600, pad = 48, gap = 56, colW = (W - 2 * pad - gap) / 2;
  HDC dc = CreateCompatibleDC(nullptr);
  auto font = [](int px, int weight) {
    return CreateFontW(-px, 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
  };
  HFONT f_title = font(84, FW_BOLD), f_meta = font(32, FW_NORMAL), f_head = font(38, FW_SEMIBOLD),
        f_row = font(36, FW_NORMAL), f_val = font(38, FW_SEMIBOLD), f_note = font(26, FW_NORMAL),
        f_warn = font(30, FW_NORMAL);
  SetBkMode(dc, TRANSPARENT);
  COLORREF accent = RGB((b.accent >> 16) & 255, (b.accent >> 8) & 255, b.accent & 255);

  // How tall a piece of text is in a width.
  auto measure = [&](HFONT f, const std::wstring& s, int w) {
    SelectObject(dc, f);
    RECT r{0, 0, w, 0};
    DrawTextW(dc, s.c_str(), -1, &r, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    return int(r.bottom);
  };
  auto text = [&](HFONT f, const std::wstring& s, RECT r, COLORREF col, UINT flags) {
    SelectObject(dc, f);
    SetTextColor(dc, col);
    DrawTextW(dc, s.c_str(), -1, &r, flags | DT_NOPREFIX);
  };

  // The header's right side: where the data's from and how old it is.
  bool stale = age < 0 || age > int64_t(b.stale_after_s);
  std::wstring meta;
  if (age < 0) meta = L"no date on this data";
  else if (stale) meta = L"not refreshed for " + widen(age_text(age).substr(0, age_text(age).size() - 4));
  else meta = L"updated " + widen(age_text(age));
  if (!b.source.empty()) meta = widen(b.source) + L"  \x00B7  " + meta;

  // Lay out: header, warnings, then sections into two columns, each into the shorter one.
  int y = pad + 12;
  int title_h = measure(f_title, widen(b.title), W - 2 * pad);
  int sub_h = b.subtitle.empty() ? 0 : measure(f_meta, widen(b.subtitle), W - 2 * pad) + 4;
  int header_bottom = y + title_h + sub_h + 18;
  int warn_top = header_bottom + 16, warn_h = 0;
  for (auto& w : b.warnings) warn_h += measure(f_warn, L"\x26A0  " + widen(w), W - 2 * pad - 40) + 8;
  int cols_top = warn_top + (warn_h ? warn_h + 28 : 12);

  struct Placed {
    const BoardSection* s;
    int col, top;
  };
  std::vector<Placed> placed;
  int col_y[2] = {cols_top, cols_top};
  auto row_h = [&](const BoardRow& r) {
    int lh = measure(f_row, widen(r.label), colW - colW * 2 / 5);
    int nh = r.note.empty() ? 0 : measure(f_note, widen(r.note), colW - colW * 2 / 5);
    return std::max(lh + nh, 44) + 14;
  };
  auto section_h = [&](const BoardSection& s) {
    int h = s.heading.empty() ? 0 : measure(f_head, widen(s.heading), colW) + 20;
    for (auto& r : s.rows) h += row_h(r);
    return h + 36;
  };
  for (auto& s : b.sections) {
    int c = col_y[1] < col_y[0] ? 1 : 0;
    placed.push_back({&s, c, col_y[c]});
    col_y[c] += section_h(s);
  }
  int H = std::clamp(std::max(col_y[0], col_y[1]) + pad - 24, 320, 2400);

  BITMAPINFO bi{};
  bi.bmiHeader.biSize = sizeof bi.bmiHeader;
  bi.bmiHeader.biWidth = W;
  bi.bmiHeader.biHeight = -H;
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  void* bits = nullptr;
  HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
  HGDIOBJ old = SelectObject(dc, bmp);
  auto fill = [&](RECT r, COLORREF c) {
    HBRUSH br = CreateSolidBrush(c);
    FillRect(dc, &r, br);
    DeleteObject(br);
  };
  fill({0, 0, W, H}, RGB(20, 16, 30));
  fill({0, 0, W, 12}, accent);                               // a lit strip along the top
  fill({0, header_bottom, W, header_bottom + 2}, RGB(60, 50, 82));
  fill({W / 2 - 1, cols_top, W / 2 + 1, H - pad + 8}, RGB(44, 36, 62));  // between the columns

  text(f_title, widen(b.title), {pad, y, W - pad, y + title_h}, RGB(248, 242, 255), DT_LEFT | DT_SINGLELINE);
  text(f_meta, meta, {pad, y + 18, W - pad, y + title_h}, stale ? tone_colour(Tone::Warn) : RGB(170, 160, 195),
       DT_RIGHT | DT_SINGLELINE | DT_VCENTER);
  if (sub_h) text(f_meta, widen(b.subtitle), {pad, y + title_h, W - pad, y + title_h + sub_h}, RGB(170, 160, 195),
                  DT_LEFT | DT_WORDBREAK);
  int wy = warn_top;
  for (auto& w : b.warnings) {
    std::wstring s = L"\x26A0  " + widen(w);
    int h = measure(f_warn, s, W - 2 * pad - 40);
    text(f_warn, s, {pad, wy, W - pad - 40, wy + h}, tone_colour(Tone::Warn), DT_LEFT | DT_WORDBREAK);
    wy += h + 8;
  }
  for (auto& p : placed) {
    int x = pad + p.col * (colW + gap), yy = p.top;
    if (!p.s->heading.empty()) {
      int h = measure(f_head, widen(p.s->heading), colW);
      text(f_head, widen(p.s->heading), {x, yy, x + colW, yy + h}, accent, DT_LEFT | DT_WORDBREAK);
      yy += h + 6;
      fill({x, yy, x + colW, yy + 2}, RGB(52, 44, 72));
      yy += 14;
    }
    for (auto& r : p.s->rows) {
      int h = row_h(r), lw = colW - colW * 2 / 5;
      int lh = measure(f_row, widen(r.label), lw);
      text(f_row, widen(r.label), {x, yy + 4, x + lw, yy + 4 + lh},
           r.tone == Tone::Dim ? tone_colour(Tone::Dim) : RGB(236, 228, 250), DT_LEFT | DT_WORDBREAK);
      if (!r.note.empty())
        text(f_note, widen(r.note), {x, yy + 4 + lh, x + lw, yy + h}, RGB(150, 140, 175), DT_LEFT | DT_WORDBREAK);
      text(f_val, widen(r.value), {x + lw, yy + 4, x + colW, yy + 4 + 48}, tone_colour(r.tone),
           DT_RIGHT | DT_SINGLELINE | DT_END_ELLIPSIS);
      yy += h;
    }
  }
  GdiFlush();
  auto* px = static_cast<uint32_t*>(bits);
  for (int i = 0; i < W * H; ++i) px[i] |= 0xff000000u;

  Painted np;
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
  bool made = SUCCEEDED(device_->CreateTexture2D(&td, &sd, np.tex.put()));
  if (made) {
    D3D11_SHADER_RESOURCE_VIEW_DESC vd{};
    vd.Format = DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    vd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    vd.Texture2D.MipLevels = 1;
    made = SUCCEEDED(device_->CreateShaderResourceView(np.tex.get(), &vd, np.srv.put()));
  }
  SelectObject(dc, old);
  DeleteObject(bmp);
  for (HFONT f : {f_title, f_meta, f_head, f_row, f_val, f_note, f_warn}) DeleteObject(f);
  DeleteDC(dc);
  if (!made) return out.srv != nullptr;  // keep the old picture if there was one
  np.key = key;
  np.aspect = float(H) / float(W);
  out = std::move(np);
  return true;
}

// --- the door ---

std::optional<AgentReply> BoardsView::handle(const AgentRequest& req) {
  if (req.path == "/boards" && req.method == "GET") {
    std::string o = "{\"boards\":[";
    for (size_t i = 0; i < ids_up_.size(); ++i) o += (i ? "," : "") + json::quote(ids_up_[i]);
    o += "],\"folders\":[";
    for (size_t i = 0; i < dirs_.size(); ++i) o += (i ? "," : "") + json::quote(narrow(dirs_[i]));
    return reply(200, o + "]}");
  }
  if ((req.path == "/board" || req.path == "/unboard") && req.method != "POST") return error(405, "POST it");
  if (req.path == "/board") {
    if (dirs_.empty()) return error(500, "no boards folder");
    Board b;
    std::string err;
    if (!board_from_json(req.body, b, err)) return error(400, err);
    if (!good_id(b.id)) return error(400, "id: lower-case letters, digits and dashes, up to 40");
    if (b.id == "bank" || b.id == "tasks") return error(403, "the bank and the task board come from their own data");
    std::ofstream f(dirs_[0] + L"\\" + widen(b.id) + L".board.json", std::ios::binary | std::ios::trunc);
    f << board_to_json(b);
    if (!f) return error(500, "couldn't save the board");
    f.close();
    seen_.clear();
    next_read_ = 0;
    return reply(200, "{\"id\":" + json::quote(b.id) + "}");
  }
  if (req.path == "/unboard") {
    json::Value v;
    if (!json::parse(req.body, v)) return error(400, "not JSON");
    std::string id = v.str("id");
    if (!good_id(id) || id == "bank" || id == "tasks") return error(400, "no such board to take down");
    if (dirs_.empty() || !DeleteFileW((dirs_[0] + L"\\" + widen(id) + L".board.json").c_str()))
      return error(404, "no such board to take down");
    seen_.clear();
    next_read_ = 0;
    return reply(200, "{}");
  }
  return std::nullopt;
}

}  // namespace fi
