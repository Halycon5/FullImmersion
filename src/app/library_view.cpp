#include "app/library_view.h"
#include "core/json.h"
#include <shellapi.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>

namespace fi {

namespace {

constexpr int kPageW = 900, kPageH = 1200, kMarginX = 80, kMarginTop = 90, kMarginBottom = 120;
constexpr UINT kMenuRead = 1, kMenuNotepad = 2, kMenuExplorer = 3, kMenuCopy = 4, kMenuClose = 5, kMenuLink = 100,
               kMenuFrom = 400;

std::wstring w(const std::string& s) { return widen(s); }

std::string days_ago(double days) {
  if (days < 0) return "";
  if (days < 1) return "today";
  if (days < 2) return "yesterday";
  return std::to_string(int(days)) + " days ago";
}

UINT track(HWND hwnd, HMENU m) {
  POINT c;
  GetCursorPos(&c);
  SetForegroundWindow(hwnd);
  UINT cmd = UINT(TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, c.x, c.y, 0, hwnd, nullptr));
  PostMessageW(hwnd, WM_NULL, 0, 0);
  DestroyMenu(m);
  return cmd;
}

void copy_text(HWND hwnd, const std::wstring& s) {
  if (!OpenClipboard(hwnd)) return;
  EmptyClipboard();
  HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, (s.size() + 1) * sizeof(wchar_t));
  if (g) {
    memcpy(GlobalLock(g), s.c_str(), (s.size() + 1) * sizeof(wchar_t));
    GlobalUnlock(g);
    if (!SetClipboardData(CF_UNICODETEXT, g)) GlobalFree(g);
  }
  CloseClipboard();
}

HFONT font_for(int kind) {
  switch (kind) {
    case 1: return CreateFontW(-38, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Georgia");
    case 2: return CreateFontW(-24, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Consolas");
    case 3: return CreateFontW(-60, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Georgia");
    case 4: return CreateFontW(-27, 0, 0, 0, FW_NORMAL, TRUE, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Georgia");
    case 5: return CreateFontW(-27, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Georgia");
    case 7: return CreateFontW(-30, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Georgia");
    case 6: return CreateFontW(-27, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Georgia");
    default: return CreateFontW(-30, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Georgia");
  }
}
UINT text_flags(int kind) {
  // (DT_EDITCONTROL: a word longer than the line, a link say, breaks onto the next rather than running off the page)
  return DT_WORDBREAK | DT_EDITCONTROL | DT_NOPREFIX | DT_EXPANDTABS | (kind == 3 || kind == 4 ? DT_CENTER : 0);
}

}  // namespace

LibraryView::~LibraryView() {
  stop_ = true;
  if (thread_.joinable()) thread_.join();
}

void LibraryView::start(const std::wstring& data_dir) {
  namespace fs = std::filesystem;
  std::error_code ec;
  wchar_t env[1024];
  if (DWORD n = GetEnvironmentVariableW(L"FI_LIBRARY", env, 1024); n > 0 && n < 1024) root_ = env;
  if (root_.empty()) {
    std::wifstream f(data_dir + L"\\library_root.txt");
    std::wstring line;
    if (f && std::getline(f, line)) {
      while (!line.empty() && (line.back() == L'\r' || line.back() == L' ')) line.pop_back();
      root_ = line;
    }
  }
  if (root_.empty() && fs::is_directory(L"E:\\Library", ec)) root_ = L"E:\\Library";
  if (root_.empty()) root_ = L"E:\\RZ Engine Optimized\\out\\switchboard\\knowledge";
  if (log) log("library: " + narrow(root_));
  thread_ = std::thread([this] { loader(); });
}

void LibraryView::loader() {
  // Read it, then wait for the folder to change (a page written, added, moved) and read it again, half a second
  // after the last change so a burst of writes is read once.
  HANDLE watch = FindFirstChangeNotificationW(root_.c_str(), TRUE,
                                              FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME |
                                                  FILE_NOTIFY_CHANGE_LAST_WRITE);
  bool due = true;
  ULONGLONG due_at = 0;
  while (!stop_) {
    if (due && GetTickCount64() >= due_at) {
      due = false;
      auto lib = std::make_unique<Library>();
      DWORD t0 = GetTickCount();
      int n = lib->read(narrow(root_));
      lib->finish();
      std::string said = "library: read " + std::to_string(n) + " pages in " + std::to_string(lib->wings.size()) +
                         " wings (" + std::to_string(GetTickCount() - t0) + " ms)";
      std::lock_guard<std::mutex> lk(mu_);
      incoming_ = std::move(lib);
      incoming_said_ = said;
    }
    if (watch == INVALID_HANDLE_VALUE) {
      Sleep(250);
      if (!due) {  // no watching (the folder isn't there yet): look again every so often
        static ULONGLONG next = 0;
        if (GetTickCount64() > next) next = GetTickCount64() + 15000, due = true, due_at = 0;
      }
      continue;
    }
    if (WaitForSingleObject(watch, 250) == WAIT_OBJECT_0) {
      due = true;
      due_at = GetTickCount64() + 500;
      FindNextChangeNotification(watch);
    }
  }
  if (watch != INVALID_HANDLE_VALUE) FindCloseChangeNotification(watch);
}

bool LibraryView::poll() {
  std::unique_ptr<Library> got;
  std::string said;
  {
    std::lock_guard<std::mutex> lk(mu_);
    got = std::move(incoming_);
    said = std::move(incoming_said_);
  }
  if (!got) return false;
  if (log && !said.empty()) log(said);
  std::string hot = hovered_ >= 0 && hovered_ < (int)lib_.pages.size() ? lib_.pages[size_t(hovered_)].full_id() : "";
  lib_ = std::move(*got);
  lay_ = library_layout(lib_, days_now());
  ready_ = true;
  hovered_ = hot.empty() ? -1 : lib_.find(hot);
  chosen_ = -1;
  if (!found_what_.empty() && found_what_[0] != '#') find(found_what_);  // a search stays found
  else found_.clear(), found_what_.clear();
  if (!reading_id_.empty()) {  // the open book stays open, as it's written now
    int i = lib_.find(reading_id_);
    if (i < 0) close();
    else reading_ = i, paginated_ = false, drawn_spread_ = -1;
  }
  rebuild_glow();
  ++version_;
  return true;
}

const Scene& LibraryView::scene() {
  if (built_ != version_) {
    scene_ = library_scene(lib_, lay_, hovered_, reading_ >= 0 ? reading_ : chosen_, glow_);
    built_ = version_;
  }
  return scene_;
}

int LibraryView::pick(const Ray& ray, float* t) const {
  if (!ready_) {
    if (t) *t = 1e30f;
    return -1;
  }
  return library_pick(lay_, ray, t);
}

void LibraryView::hover(int page) {
  if (page == hovered_) return;
  hovered_ = page;
  ++version_;
}

bool LibraryView::among_shelves(Vec3 p) const {
  return ready_ && std::sqrt(p.x * p.x + p.z * p.z) < lay_.radius + 6 && p.y > lay_.floor_y - 4 && p.y < lay_.floor_y + 12;
}

// --- finding ---

void LibraryView::find(const std::string& words) {
  found_ = lib_.search(words, 40);
  found_what_ = words;
  rebuild_glow();
  ++version_;
  if (log) log("library: \"" + words + "\" found " + std::to_string(found_.size()));
}

void LibraryView::show(const std::vector<std::pair<int, float>>& hits, const std::string& what) {
  found_ = hits;
  found_what_ = what;
  rebuild_glow();
  ++version_;
}

void LibraryView::clear_found() {
  found_.clear();
  found_what_.clear();
  rebuild_glow();
  ++version_;
}

void LibraryView::rebuild_glow() {
  glow_.assign(lib_.pages.size(), 0.0f);
  for (auto& [i, s] : found_)
    if (i >= 0 && size_t(i) < glow_.size()) glow_[size_t(i)] = s;
}

// --- names and cards ---

void LibraryView::labels(Cards& cards, const Camera& cam, float aspect, std::vector<Panel>& out,
                         std::vector<ID3D11ShaderResourceView*>& pics, std::vector<bool>& on_top) {
  if (!ready_) return;
  Vec3 f, right, up;
  cam.basis(f, right, up);
  Vec3 flat_toward{std::sin(cam.yaw), 0, -std::cos(cam.yaw)};
  double now = days_now();
  // a name board over each case, facing the middle
  for (auto& c : lay_.cases) {
    Vec3 top = c.base + Vec3{0, c.height + 0.55f, 0} - c.out * (c.depth / 2);
    if (dot(top - cam.pos, f) < 0 || length(top - cam.pos) > 90) continue;
    int dusty = 0, lit = 0;
    for (int pi : c.pages) {
      dusty += dust_of(lib_.pages[size_t(pi)], now) > 0;
      lit += size_t(pi) < glow_.size() && glow_[size_t(pi)] > 0;
    }
    std::wstring body = std::to_wstring(c.pages.size()) + (c.pages.size() == 1 ? L" page" : L" pages");
    if (c.shelves.size() > 1) body += L" in " + std::to_wstring(c.shelves.size()) + L" folders";
    if (dusty) body += L"  ·  " + std::to_wstring(dusty) + L" dusty";
    if (c.shelves.size() > 2) {  // a shared case: which folders, so they can be told apart
      std::wstring names;
      for (size_t k = 0; k < c.shelves.size(); ++k) {
        const LibShelf& sh = lib_.shelves[size_t(c.shelves[k])];
        if (k == 12) {
          names += L", …";
          break;
        }
        names += (k ? L", " : L"") + w(sh.name.empty() ? std::string("top") : sh.name);
      }
      body += L"\n" + names;
    }
    if (lit) body += L"\n" + std::to_wstring(lit) + L" found here";
    Panel p;
    p.exe = "library";
    p.width = 2.0f;  // every board alike, so their letters are one size
    pics.push_back(cards.get(w(c.label), body, lit ? 0xFFD24A : 0xD9A35A, p.aspect));
    p.set_pose(top + c.out * 0.02f, c.out, c.out * -1.0f);
    out.push_back(p);
    on_top.push_back(false);
  }
  // a card over the reading table: what the papers are
  {
    int notes = 0, dusty = 0;
    for (auto& s : lib_.shelves)
      if (s.pile)
        for (int pi : s.pages) ++notes, dusty += dust_of(lib_.pages[size_t(pi)], now) > 0;
    Vec3 top = lay_.table + Vec3{0, 1.6f, 0};
    if (notes > 0 && dot(top - cam.pos, f) > 0 && length(top - cam.pos) < 40) {
      Panel p;
      p.exe = "library";
      p.width = 1.6f;
      std::wstring body = std::to_wstring(notes) + L" loose notes, not yet filed";
      if (dusty) body += L"\n" + std::to_wstring(dusty) + L" of them dusty";
      pics.push_back(cards.get(L"The pile", body, 0xCFC6A8, p.aspect));
      p.set_pose(top, f * -1.0f, flat_toward);
      out.push_back(p);
      on_top.push_back(false);
    }
  }
  // the card of the book pointed at
  if (hovered_ >= 0 && hovered_ < (int)lib_.pages.size() && reading_ < 0) {
    int bi = lay_.book_of(hovered_);
    if (bi >= 0) {
      const BookPlace& b = lay_.books[size_t(bi)];
      const LibPage& pg = lib_.pages[size_t(hovered_)];
      std::wstring body = w(pg.full_id());
      std::string who = pg.by.empty() ? "" : "by " + pg.by;
      double at = iso_days(pg.at), checked = iso_days(pg.checked);
      if (at >= 0) who += (who.empty() ? "written " : ", written ") + days_ago(now - at);
      if (checked >= 0) who += ", checked " + days_ago(now - checked);
      if (!who.empty()) body += L"\n" + w(who);
      if (b.dust > 0) body += L"\nDusty: untouched for " + std::to_wstring(int(now - pg.touched())) + L" days";
      if (!pg.tags.empty()) {
        std::string t;
        for (auto& x : pg.tags) t += (t.empty() ? "" : ", ") + x;
        body += L"\n" + w(t);
      }
      body += L"\n" + std::to_wstring(pg.links.size()) + L" links  ·  click to read  ·  right-click for more";
      Panel p;
      p.exe = "library";
      p.width = 1.5f;
      pics.push_back(cards.get(w(pg.title), body, b.dust > 0 ? 0x8A857C : 0xE8C36A, p.aspect));
      Vec3 at_book = b.centre + b.out * (b.half[2] + 0.5f) + Vec3{0, b.half[1] + 0.15f + p.panel_height() / 2, 0};
      p.set_pose(at_book, f * -1.0f, flat_toward);
      out.push_back(p);
      on_top.push_back(true);
    }
  }
  // what was found, in the corner
  if (!found_.empty() && reading_ < 0) {
    Panel p;
    p.exe = "library";
    std::wstring head = found_what_.empty()    ? L"Found"
                        : found_what_[0] == '#' ? L"Shown by " + w(found_what_.substr(1))
                                                : L"Found: " + w(found_what_);
    std::wstring body = std::to_wstring(found_.size()) + L" books glow on the shelves";
    for (size_t k = 0; k < found_.size() && k < 5; ++k) body += L"\n" + w(lib_.pages[size_t(found_[k].first)].title);
    body += L"\nEsc lets them settle";
    pics.push_back(cards.get(head, body, 0xFFC857, p.aspect));
    float d = 2.0f, t = std::tan(cam.fov_y / 2);
    p.width = 0.65f * d * t;
    Vec3 centre = cam.pos + f * d + right * (d * t * aspect - p.width / 2 - 0.04f * d) -
                  up * (d * t - p.panel_height() / 2 - 0.04f * d);
    p.set_pose(centre, f * -1.0f, flat_toward);
    out.push_back(p);
    on_top.push_back(true);
  }
  // the open book, filling most of the view
  if (reading_ >= 0) {
    if (auto* pic = spread(cards)) {
      Panel p;
      p.exe = "library";
      p.aspect = float(kPageH) / float(2 * kPageW);
      float d = 2.0f, t = std::tan(cam.fov_y / 2);
      float fit_h = 2 * d * t * 0.9f, fit_w = 2 * d * t * aspect * 0.9f;
      p.width = std::min(fit_w, fit_h / p.aspect);
      p.set_pose(cam.pos + f * d, f * -1.0f, flat_toward);
      out.push_back(p);
      pics.push_back(pic);
      on_top.push_back(true);
    }
  }
}

// --- reading ---

void LibraryView::open(int page, const std::string& who) {
  if (page < 0 || page >= (int)lib_.pages.size()) return;
  reading_ = page;
  reading_id_ = lib_.pages[size_t(page)].full_id();
  spread_ = 0;
  paginated_ = false;
  drawn_spread_ = -1;
  ++version_;
  if (log) log("library: " + (who.empty() ? std::string("reading ") : who + " opened ") + reading_id_);
}

void LibraryView::close() {
  if (log && !reading_id_.empty()) log("library: closed " + reading_id_);
  reading_ = -1;
  reading_id_.clear();
  blocks_.clear();
  pages_.clear();
  srv_ = nullptr, tex_ = nullptr;
  ++version_;
}

void LibraryView::turn(int by) {
  if (reading_ < 0) return;
  int spreads = std::max(1, int(pages_.size() + 1) / 2);
  spread_ = std::clamp(spread_ + by, 0, spreads - 1);
}

void LibraryView::paginate(Cards& cards) {
  (void)cards;
  paginated_ = true;
  blocks_.clear();
  pages_.clear();
  tables_.clear();
  const LibPage& pg = lib_.pages[size_t(reading_)];
  double now = days_now();
  // the flyleaf: its title, where it is, who wrote it, when, its tags and links
  blocks_.push_back({L"\n\n" + w(pg.title), 3});
  blocks_.push_back({w(pg.full_id()), 4});
  std::string meta;
  if (!pg.by.empty()) meta += "by " + pg.by;
  if (iso_days(pg.at) >= 0) meta += (meta.empty() ? "written " : ", written ") + pg.at.substr(0, 10);
  if (iso_days(pg.checked) >= 0) meta += ", checked " + pg.checked.substr(0, 10);
  if (!meta.empty()) blocks_.push_back({w(meta), 4});
  float dust = dust_of(pg, now);
  if (dust > 0) blocks_.push_back({L"untouched for " + std::to_wstring(int(now - pg.touched())) + L" days", 4});
  if (!pg.tags.empty()) {
    std::string t;
    for (auto& x : pg.tags) t += (t.empty() ? "" : ", ") + x;
    blocks_.push_back({w(t), 4});
  }
  if (!pg.source.empty()) blocks_.push_back({L"from " + w(pg.source), 4});
  if (!pg.links.empty()) blocks_.push_back({std::to_wstring(pg.links.size()) + L" links (right-click to follow)", 4});
  blocks_.push_back({L"", 9});
  // the text
  std::string plain = library_plain(pg.text);
  size_t at = 0;
  bool was_blank = true;
  while (at < plain.size()) {
    size_t nl = plain.find('\n', at);
    std::string line = plain.substr(at, nl == std::string::npos ? std::string::npos : nl - at);
    at = nl == std::string::npos ? plain.size() : nl + 1;
    int kind = 0;
    if (!line.empty() && line[0] == '\x01') kind = 1, line.erase(0, 1);
    else if (!line.empty() && line[0] == '\x02') kind = 5, line.erase(0, 1);  // a table's head row
    else if (!line.empty() && line[0] == '\x03') kind = 6, line.erase(0, 1);  // one of its rows
    else if (line.rfind("    ", 0) == 0) kind = 2;
    bool blank = line.find_first_not_of(" \t") == std::string::npos;
    if (blank && was_blank) continue;
    was_blank = blank;
    blocks_.push_back({w(line), kind});
  }
  // measure, then fill pages
  HDC dc = CreateCompatibleDC(nullptr);
  HFONT fonts[8] = {font_for(0), font_for(1), font_for(2), font_for(3), font_for(4), font_for(5), font_for(6), font_for(7)};
  const int width = kPageW - 2 * kMarginX, avail = kPageH - kMarginTop - kMarginBottom;
  auto measure = [&](const std::wstring& t, int kind) {
    SelectObject(dc, fonts[kind == 9 ? 0 : kind]);
    RECT r{0, 0, width, 0};
    DrawTextW(dc, t.empty() ? L" " : t.c_str(), -1, &r, DT_CALCRECT | text_flags(kind));
    return int(r.bottom) + (kind == 1 ? 22 : kind == 3 ? 30 : kind == 5 || kind == 6 || kind == 7 ? 6 : 8);
  };
  // Tables: each run of rows split into cells, its columns as wide as their widest cell (shared out if the page is
  // narrower), each row as tall as its tallest cell.
  constexpr int kCellPad = 18;
  for (size_t i = 0; i < blocks_.size();) {
    if (blocks_[i].kind != 5 && blocks_[i].kind != 6) {
      ++i;
      continue;
    }
    Table t;
    size_t j = i;
    std::vector<int> natural, word;  // a column's widest cell on one line, and its longest word
    bool tall = false;
    for (; j < blocks_.size() && (blocks_[j].kind == 5 || blocks_[j].kind == 6); ++j) {
      Block& b = blocks_[j];
      if (b.kind == 5 && j > i) break;  // a second head: a second table
      b.table = int(tables_.size());
      if (b.kind == 5) t.head = int(j);
      size_t from = 0;
      for (;;) {
        size_t sep = b.text.find(L'\x1f', from);
        b.cells.push_back(b.text.substr(from, sep == std::wstring::npos ? std::wstring::npos : sep - from));
        if (sep == std::wstring::npos) break;
        from = sep + 1;
      }
      SelectObject(dc, fonts[b.kind]);
      for (size_t c = 0; c < b.cells.size(); ++c) {
        RECT r{0, 0, 0, 0};
        DrawTextW(dc, b.cells[c].empty() ? L" " : b.cells[c].c_str(), -1, &r, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
        if (natural.size() <= c) natural.resize(c + 1, 0), word.resize(c + 1, 0);
        natural[c] = std::max(natural[c], int(r.right) + kCellPad);
        const std::wstring& txt = b.cells[c];
        for (size_t a = 0; a < txt.size();) {
          size_t e = txt.find(L' ', a);
          if (e == std::wstring::npos) e = txt.size();
          if (e > a) {
            RECT wr{0, 0, 0, 0};
            DrawTextW(dc, txt.c_str() + a, int(e - a), &wr, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
            word[c] = std::max(word[c], std::min(int(wr.right) + kCellPad, width * 2 / 5));
          }
          a = e + 1;
        }
      }
    }
    int sum = 0;
    for (int n : natural) sum += n;
    t.cols = natural;
    if (sum > width && !t.cols.empty()) {
      // Too wide for the page: a column that needs no more than its fair share keeps its width; the rest share
      // what is left, each at least its longest word, the wide ones taking more as they need more.
      int n = int(t.cols.size()), fair = width / n, left = width;
      std::vector<bool> fixed(size_t(n), false);
      for (bool again = true; again;) {  // (one fixed may leave the others a bigger fair share)
        again = false;
        int open = 0;
        for (int c = 0; c < n; ++c) open += !fixed[size_t(c)];
        if (open == 0) break;
        fair = left / open;
        for (int c = 0; c < n; ++c)
          if (!fixed[size_t(c)] && natural[size_t(c)] <= fair) fixed[size_t(c)] = true, left -= natural[size_t(c)], again = true;
      }
      int need = 0, extra = 0;
      for (int c = 0; c < n; ++c)
        if (!fixed[size_t(c)]) need += word[size_t(c)], extra += natural[size_t(c)] - word[size_t(c)];
      for (int c = 0; c < n; ++c) {
        size_t k = size_t(c);
        if (fixed[k]) continue;
        if (left <= need) t.cols[k] = std::max(40, word[k] * left / std::max(1, need));  // (squeezed: words shrink alike)
        else t.cols[k] = word[k] + (extra > 0 ? int(double(left - need) * (natural[k] - word[k]) / extra) : 0);
      }
    }
    for (size_t k = i; k < j; ++k) {
      Block& b = blocks_[k];
      SelectObject(dc, fonts[b.kind]);
      int h = 0;
      for (size_t c = 0; c < b.cells.size() && c < t.cols.size(); ++c) {
        RECT r{0, 0, t.cols[c] - kCellPad, 0};
        DrawTextW(dc, b.cells[c].empty() ? L" " : b.cells[c].c_str(), -1, &r, DT_CALCRECT | DT_WORDBREAK | DT_EDITCONTROL | DT_NOPREFIX);
        h = std::max(h, int(r.bottom));
      }
      b.h = std::min(avail - 40, h + 14);
      tall = tall || h + 14 > avail * 2 / 5;
    }
    if (!tall) {
      tables_.push_back(t);
      i = j;
      continue;
    }
    // Rows too long for a grid (one would fill most of a page): each row instead as a little record, its first
    // cell in bold, then "Column: what it says" for the rest, which read and break over pages like any text.
    std::vector<std::wstring> heads;
    if (t.head >= 0) heads = blocks_[size_t(t.head)].cells;
    std::vector<Block> recs;
    for (size_t k = i; k < j; ++k) {
      const Block& b = blocks_[k];
      if (b.kind == 5) continue;
      if (!recs.empty()) recs.push_back({L"", 0});
      for (size_t c = 0; c < b.cells.size(); ++c) {
        if (b.cells[c].empty()) continue;
        std::wstring name = c < heads.size() ? heads[c] : L"";
        if (name == L"#" || name == L"No." || name == L"No") name.clear();  // ("L1", not "#: L1")
        if (c == 0) recs.push_back({name.empty() ? b.cells[c] : name + L": " + b.cells[c], 7});
        else recs.push_back({name.empty() ? b.cells[c] : name + L": " + b.cells[c], 0});
      }
    }
    blocks_.erase(blocks_.begin() + long(i), blocks_.begin() + long(j));
    blocks_.insert(blocks_.begin() + long(i), recs.begin(), recs.end());
    i += recs.size();
  }
  std::vector<Block> fitted;
  for (auto& b : blocks_) {
    if (b.kind == 9 || b.table >= 0) {
      fitted.push_back(b);
      continue;
    }
    b.h = measure(b.text, b.kind);
    // a paragraph longer than a page: cut it, near a space, into pieces that fit
    while (b.h > avail && b.text.size() > 40) {
      size_t cut = size_t(double(b.text.size()) * double(avail) / double(b.h) * 0.85);
      size_t sp = b.text.rfind(L' ', cut);
      if (sp != std::wstring::npos && sp > cut / 2) cut = sp;
      Block head{b.text.substr(0, cut), b.kind};
      head.h = measure(head.text, head.kind);
      fitted.push_back(head);
      b.text = b.text.substr(cut);
      b.h = measure(b.text, b.kind);
    }
    fitted.push_back(b);
  }
  blocks_ = std::move(fitted);
  pages_.push_back({});
  int y = 0;
  for (size_t i = 0; i < blocks_.size(); ++i) {
    const Block& b = blocks_[i];
    if (b.kind == 9) {
      pages_.push_back({}), y = 0;
      continue;
    }
    if (y > 0 && y + b.h > avail) pages_.push_back({}), y = 0;
    if (y == 0 && b.text.empty()) continue;  // no blank line at a page's top
    // a heading (or a table's head) never ends a page: it goes over with what follows
    // (a short line ending in a colon leads into what follows, as a heading does)
    auto leads = [&](const Block& x) {
      return x.kind == 1 || x.kind == 5 || x.kind == 7 ||
             (x.kind == 0 && !x.text.empty() && x.text.size() < 90 && x.text.back() == L':');
    };
    if (leads(b) && y > 0) {
      // what must come with it: blank lines, then the first thing under it (a table's head and its first row, a
      // record's bold line and the line after it)
      int with = b.h;
      for (size_t k = i + 1; k < blocks_.size() && blocks_[k].kind != 9; ++k) {
        with += blocks_[k].h;
        if (blocks_[k].text.empty() && blocks_[k].table < 0) continue;
        if (leads(blocks_[k]) && k + 1 < blocks_.size()) continue;
        break;
      }
      if (y + with > avail) pages_.push_back({}), y = 0;
    }
    // a table running onto a new page has its head again
    if (y == 0 && b.kind == 6 && b.table >= 0 && tables_[size_t(b.table)].head >= 0) {
      int hd = tables_[size_t(b.table)].head;
      pages_.back().push_back({hd, y});
      y += blocks_[size_t(hd)].h;
    }
    pages_.back().push_back({int(i), y});
    y += b.h;
  }
  for (HFONT fnt : fonts) DeleteObject(fnt);
  DeleteDC(dc);
}

ID3D11ShaderResourceView* LibraryView::spread(Cards& cards) {
  if (reading_ < 0 || reading_ >= (int)lib_.pages.size() || !cards.device()) return nullptr;
  if (!paginated_) {
    paginate(cards), drawn_spread_ = -1;
    spread_ = std::clamp(spread_, 0, std::max(0, int(pages_.size() + 1) / 2 - 1));
  }
  if (drawn_spread_ == spread_ && srv_) return srv_.get();
  const int W = 2 * kPageW, H = kPageH;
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
  RECT all{0, 0, W, H};
  HBRUSH paper = CreateSolidBrush(RGB(244, 236, 216)), gutter = CreateSolidBrush(RGB(214, 202, 176)),
         edge = CreateSolidBrush(RGB(120, 70, 40));
  FillRect(dc, &all, paper);
  RECT g{kPageW - 6, 0, kPageW + 6, H}, top{0, 0, W, 6}, bottom{0, H - 6, W, H}, l{0, 0, 6, H}, r{W - 6, 0, W, H};
  FillRect(dc, &g, gutter);
  for (RECT* e : {&top, &bottom, &l, &r}) FillRect(dc, e, edge);
  SetBkMode(dc, TRANSPARENT);
  HFONT fonts[8] = {font_for(0), font_for(1), font_for(2), font_for(3), font_for(4), font_for(5), font_for(6), font_for(7)};
  HFONT number_font = CreateFontW(-24, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Georgia");
  for (int side = 0; side < 2; ++side) {
    size_t pi = size_t(spread_ * 2 + side);
    if (pi >= pages_.size()) break;
    int x0 = side * kPageW + kMarginX;
    for (auto& [bi_, y] : pages_[pi]) {
      const Block& b = blocks_[size_t(bi_)];
      SelectObject(dc, fonts[b.kind]);
      COLORREF ink = RGB(38, 30, 24);
      if (b.kind == 1 || b.kind == 3 || b.kind == 5 || b.kind == 7) ink = RGB(70, 28, 18);
      else if (b.kind == 4) ink = RGB(110, 90, 70);
      else if (b.kind == 2) ink = RGB(40, 60, 70);
      SetTextColor(dc, ink);
      RECT tr{x0, kMarginTop + y, side * kPageW + kPageW - kMarginX, kMarginTop + y + b.h + 4};
      if (b.table >= 0) {  // a table's row: its cells in columns, a band under the head, a hairline under each row
        const Table& t = tables_[size_t(b.table)];
        int right = x0;
        for (int cw : t.cols) right += cw;
        RECT band{x0 - 8, tr.top, std::min(right, int(tr.right)) + 8, tr.top + b.h - 4};
        HBRUSH br = CreateSolidBrush(b.kind == 5 ? RGB(226, 212, 184) : RGB(214, 200, 172));
        if (b.kind == 5) FillRect(dc, &band, br);
        RECT hair{band.left, band.bottom, band.right, band.bottom + 1};
        FillRect(dc, &hair, br);
        DeleteObject(br);
        int cx = x0;
        for (size_t c = 0; c < b.cells.size() && c < t.cols.size(); ++c) {
          RECT cr{cx, tr.top + 5, cx + t.cols[c] - 18, tr.top + b.h};
          DrawTextW(dc, b.cells[c].c_str(), -1, &cr, DT_WORDBREAK | DT_EDITCONTROL | DT_NOPREFIX);  // (a long word breaks, not cut)
          cx += t.cols[c];
        }
        continue;
      }
      DrawTextW(dc, b.text.c_str(), -1, &tr, text_flags(b.kind));
    }
    // its number at the foot
    SelectObject(dc, number_font);
    SetTextColor(dc, RGB(140, 120, 95));
    std::wstring num = std::to_wstring(pi + 1) + L" / " + std::to_wstring(pages_.size());
    RECT nr{side * kPageW, H - kMarginBottom + 40, side * kPageW + kPageW, H - 20};
    DrawTextW(dc, num.c_str(), -1, &nr, DT_CENTER | DT_SINGLELINE | DT_NOPREFIX);
  }
  GdiFlush();
  auto* px = static_cast<uint32_t*>(bits);
  for (int i = 0; i < W * H; ++i) px[i] |= 0xff000000u;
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
  winrt::com_ptr<ID3D11Texture2D> tex;
  winrt::com_ptr<ID3D11ShaderResourceView> srv;
  if (SUCCEEDED(cards.device()->CreateTexture2D(&td, &sd, tex.put()))) {
    D3D11_SHADER_RESOURCE_VIEW_DESC vd{};
    vd.Format = DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    vd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    vd.Texture2D.MipLevels = 1;
    if (SUCCEEDED(cards.device()->CreateShaderResourceView(tex.get(), &vd, srv.put()))) tex_ = tex, srv_ = srv;
  }
  SelectObject(dc, old);
  DeleteObject(bmp);
  for (HBRUSH b : {paper, gutter, edge}) DeleteObject(b);
  for (HFONT fnt : fonts) DeleteObject(fnt);
  DeleteObject(number_font);
  DeleteDC(dc);
  drawn_spread_ = spread_;
  return srv_.get();
}

// --- menus ---

void LibraryView::book_menu(HWND hwnd, int page) {
  if (page < 0 || page >= (int)lib_.pages.size()) return;
  const LibPage pg = lib_.pages[size_t(page)];
  HMENU m = CreatePopupMenu();
  AppendMenuW(m, MF_STRING | MF_GRAYED, 0, w(pg.title).substr(0, 80).c_str());
  AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
  if (reading_ != page) AppendMenuW(m, MF_STRING, kMenuRead, L"Read it\tclick");
  else AppendMenuW(m, MF_STRING, kMenuClose, L"Close it\tEsc");
  AppendMenuW(m, MF_STRING | (pg.file.empty() ? MF_GRAYED : 0), kMenuNotepad, L"Open it in Notepad");
  AppendMenuW(m, MF_STRING | (pg.file.empty() ? MF_GRAYED : 0), kMenuExplorer, L"Show it in Explorer");
  AppendMenuW(m, MF_STRING, kMenuCopy, L"Copy its id");
  // where it leads, and what leads here
  std::vector<int> to, from;
  for (auto& id : pg.links)
    if (int i = lib_.find(pg.wing + "/" + id); i >= 0) to.push_back(i);
  if (!pg.pile)
    for (size_t i = 0; i < lib_.pages.size() && from.size() < 40; ++i) {
      const LibPage& o = lib_.pages[i];
      if (o.wing == pg.wing && std::find(o.links.begin(), o.links.end(), pg.id) != o.links.end()) from.push_back(int(i));
    }
  if (!to.empty()) {
    HMENU sub = CreatePopupMenu();
    for (size_t k = 0; k < to.size() && k < 60; ++k)
      AppendMenuW(sub, MF_STRING, kMenuLink + UINT(k), w(lib_.pages[size_t(to[k])].title).substr(0, 80).c_str());
    AppendMenuW(m, MF_POPUP, UINT_PTR(sub), (L"Its links (" + std::to_wstring(to.size()) + L")").c_str());
  }
  if (!from.empty()) {
    HMENU sub = CreatePopupMenu();
    for (size_t k = 0; k < from.size(); ++k)
      AppendMenuW(sub, MF_STRING, kMenuFrom + UINT(k), w(lib_.pages[size_t(from[k])].title).substr(0, 80).c_str());
    AppendMenuW(m, MF_POPUP, UINT_PTR(sub), (L"Pages that link here (" + std::to_wstring(from.size()) + L")").c_str());
  }
  UINT cmd = track(hwnd, m);
  if (cmd == kMenuRead) open(page);
  else if (cmd == kMenuClose) close();
  else if (cmd == kMenuNotepad)
    ShellExecuteW(nullptr, L"open", L"notepad.exe", (L"\"" + w(pg.file) + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
  else if (cmd == kMenuExplorer)
    ShellExecuteW(nullptr, L"open", L"explorer.exe", (L"/select,\"" + w(pg.file) + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
  else if (cmd == kMenuCopy) copy_text(hwnd, w(pg.full_id()));
  else if (cmd >= kMenuLink && cmd < kMenuLink + to.size()) open(to[cmd - kMenuLink]);
  else if (cmd >= kMenuFrom && cmd < kMenuFrom + from.size()) open(from[cmd - kMenuFrom]);
}

void LibraryView::reader_menu(HWND hwnd) { book_menu(hwnd, reading_); }

std::optional<AgentReply> LibraryView::handle(const AgentRequest& req) {
  if (req.path.rfind("/library", 0) != 0) return std::nullopt;
  if (!ready_) return AgentReply{503, "application/json", "{\"error\": \"the library is still being read\"}"};
  if (req.path == "/library/open" && req.method == "POST") {  // a book opened in front of Milk (or closed)
    json::Value v;
    json::parse(req.body.empty() ? "{}" : req.body, v);
    std::string id = v.str("id");
    if (id.empty()) {
      close();
      return AgentReply{200, "application/json", "{\"closed\": true}"};
    }
    int i = lib_.find(id);
    if (i < 0) return AgentReply{404, "application/json", "{\"error\": \"no such page\"}"};
    open(i, req.agent);
    if (int by = int(v.num("spread", 0)); by > 0) paginated_ = false, spread_ = by;  // (clamped once it's laid out)
    return AgentReply{200, "application/json", "{\"open\": " + json::quote(lib_.pages[size_t(i)].full_id()) + "}"};
  }
  std::vector<std::pair<int, float>> shown;
  bool asked = false;
  auto r = library_handle(lib_, req, &shown, &asked);
  if (asked) {
    if (shown.empty()) clear_found();
    else show(shown, "#" + req.agent);  // ("#": an agent's, not read again as words)
    if (log) log("library: " + req.agent + " showed " + std::to_string(shown.size()) + " books");
  }
  return r;
}

}  // namespace fi
