#include "core/library.h"
#include "core/json.h"
#include "core/scene_build.h"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

namespace fi {

namespace fs = std::filesystem;

namespace {

std::string u8(const fs::path& p) {
  auto s = p.u8string();
  return std::string(s.begin(), s.end());
}
fs::path from_u8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

std::string lower(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}
std::string trim(const std::string& s) {
  size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
  return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}
uint32_t hash32(const std::string& s, uint32_t salt) {
  uint32_t h = 2166136261u ^ (salt * 16777619u);
  for (unsigned char c : s) h = (h ^ c) * 16777619u;
  return h;
}
float hash01(const std::string& s, uint32_t salt) { return float(hash32(s, salt) % 10007u) / 10006.0f; }

bool read_file(const fs::path& p, std::string& out) {
  std::ifstream f(p, std::ios::binary);
  if (!f) return false;
  std::stringstream ss;
  ss << f.rdbuf();
  out = ss.str();
  return true;
}

std::vector<std::string> words_of(const std::string& s) {
  std::vector<std::string> out;
  std::string w;
  for (char c : s) {
    unsigned char u = (unsigned char)c;
    if (std::isalnum(u) || u >= 0x80) w += char(std::tolower(u));
    else if (!w.empty()) out.push_back(w), w.clear();
  }
  if (!w.empty()) out.push_back(w);
  return out;
}

size_t count_of(const std::string& hay, const std::string& needle, size_t most) {
  size_t n = 0;
  for (size_t at = hay.find(needle); at != std::string::npos && n < most; at = hay.find(needle, at + needle.size())) ++n;
  return n;
}

// days since 1970-01-01 for a civil date (Howard Hinnant's)
double days_from_civil(int y, unsigned m, unsigned d) {
  y -= m <= 2;
  const int era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = unsigned(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return double(era) * 146097 + double(doe) - 719468;
}

}  // namespace

std::string lib_slug(const std::string& s) {
  std::string a;
  bool dash = false;
  for (char c : lower(s)) {
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '/') {
      if (dash) a += '-';
      dash = false;
      a += c;
    } else {
      dash = true;
    }
  }
  if (dash) a += '-';
  // no "-" at the ends, nor next to a "/"; no empty folders
  std::string b;
  for (size_t i = 0; i < a.size(); ++i) {
    char c = a[i];
    if (c == '-' && (b.empty() || b.back() == '/' || i + 1 == a.size() || a[i + 1] == '/')) continue;
    if (c == '/' && !b.empty() && b.back() == '/') continue;
    b += c;
  }
  while (!b.empty() && (b.back() == '-' || b.back() == '/')) b.pop_back();
  while (!b.empty() && (b.front() == '-' || b.front() == '/')) b.erase(b.begin());
  return b.empty() ? "untitled" : b;
}

double iso_days(const std::string& iso) {
  int y = 0, mo = 0, d = 0, h = 0, mi = 0;
  double sec = 0;
  std::string s = trim(iso);
  if (s.size() < 10 || std::sscanf(s.c_str(), "%4d-%2d-%2d", &y, &mo, &d) != 3) return -1;
  if (mo < 1 || mo > 12 || d < 1 || d > 31) return -1;
  if (s.size() >= 16 && (s[10] == 'T' || s[10] == ' ')) std::sscanf(s.c_str() + 11, "%2d:%2d:%lf", &h, &mi, &sec);
  return days_from_civil(y, unsigned(mo), unsigned(d)) + (h * 3600 + mi * 60 + sec) / 86400.0;
}

double days_now() {
  using namespace std::chrono;
  return double(duration_cast<seconds>(system_clock::now().time_since_epoch()).count()) / 86400.0;
}

double LibPage::touched() const { return std::max(iso_days(at), iso_days(checked)); }

float dust_of(const LibPage& p, double now) {
  double t = p.touched();
  if (t < 0) return 0;
  double age = now - t;
  if (age <= kDustDays) return 0;
  return float(std::min(1.0, (age - kDustDays) / (kDustLean - kDustDays)));
}

// --- reading ---

void Library::add(const std::string& wing, bool pile, const std::string& rel_in, const std::string& text_in,
                  const std::string& file) {
  std::string text;
  text.reserve(text_in.size());
  for (char c : text_in)
    if (c != '\r') text += c;
  if (text.size() >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB) text.erase(0, 3);
  std::string rel = rel_in;
  for (auto& c : rel)
    if (c == '\\') c = '/';
  if (rel.size() > 3 && rel.substr(rel.size() - 3) == ".md") rel.resize(rel.size() - 3);
  LibPage p;
  p.wing = wing;
  p.pile = pile;
  p.id = rel;
  p.file = file;
  size_t slash = rel.find('/');
  p.shelf = pile ? "pile" : slash == std::string::npos ? "" : rel.substr(0, slash);
  // the front lines: "key: value" between a first "---" line and the next
  std::string body = text;
  if (text.rfind("---\n", 0) == 0) {
    size_t end = text.find("\n---", 3);
    if (end != std::string::npos) {
      std::istringstream lines(text.substr(4, end - 4 + 1));
      std::string l;
      while (std::getline(lines, l)) {
        size_t i = l.find(':');
        if (i == std::string::npos || i == 0) continue;
        std::string k = trim(l.substr(0, i)), v = trim(l.substr(i + 1));
        if (k == "title") p.title = v;
        else if (k == "by") p.by = v;
        else if (k == "at") p.at = v;
        else if (k == "checked") p.checked = v;
        else if (k == "source") p.source = v;
        else if (k == "tags") {
          std::stringstream ts(v);
          std::string t;
          while (std::getline(ts, t, ','))
            if (!trim(t).empty()) p.tags.push_back(trim(t));
        }
      }
      size_t after = text.find('\n', end + 1);
      body = after == std::string::npos ? std::string() : text.substr(after + 1);
    }
  }
  p.text = body;
  if (p.title.empty()) {  // its first heading, else its id
    std::istringstream lines(body);
    std::string l;
    while (std::getline(lines, l))
      if (l.rfind("# ", 0) == 0) {
        p.title = trim(l.substr(2));
        break;
      }
    if (p.title.empty()) p.title = rel;
  }
  // [[target]], [[target|words]], [[target#part]]
  std::set<std::string> seen;
  for (size_t at = body.find("[["); at != std::string::npos; at = body.find("[[", at + 2)) {
    size_t close = body.find("]]", at + 2);
    if (close == std::string::npos) break;
    std::string in = body.substr(at + 2, close - at - 2);
    if (in.find('\n') != std::string::npos || in.find('[') != std::string::npos) continue;
    size_t cut = in.find_first_of("|#");
    std::string target = trim(cut == std::string::npos ? in : in.substr(0, cut));
    if (target.empty()) continue;
    std::string id = lib_slug(target);
    if (seen.insert(id).second) p.links.push_back(id);
  }
  pages.push_back(std::move(p));
}

int Library::read_wing(const std::string& name, const std::string& folder) {
  int n = 0;
  for (bool pile : {false, true}) {
    fs::path base = from_u8(folder) / (pile ? "pile" : "wiki");
    std::error_code ec;
    if (!fs::is_directory(base, ec)) continue;
    fs::recursive_directory_iterator it(base, fs::directory_options::skip_permission_denied, ec), end;
    for (; !ec && it != end; it.increment(ec)) {
      const fs::path& p = it->path();
      std::string leaf = u8(p.filename());
      if (!leaf.empty() && leaf[0] == '.') {
        if (it->is_directory(ec)) it.disable_recursion_pending();
        continue;
      }
      if (!it->is_regular_file(ec) || p.extension() != ".md") continue;
      std::string text;
      if (!read_file(p, text)) continue;
      add(name, pile, u8(fs::relative(p, base, ec)), text, u8(p));
      ++n;
    }
  }
  if (n > 0 || fs::is_directory(from_u8(folder))) wings.push_back({name, folder});
  return n;
}

int Library::read(const std::string& root, const std::string& fallback_wing) {
  std::error_code ec;
  fs::path r = from_u8(root);
  if (!fs::is_directory(r, ec)) return 0;
  if (fs::is_directory(r / "wiki", ec)) return read_wing(fallback_wing, root);
  std::vector<fs::path> wings_found;
  for (auto& e : fs::directory_iterator(r, ec)) {
    std::string leaf = u8(e.path().filename());
    if (leaf.empty() || leaf[0] == '.' || !e.is_directory(ec)) continue;
    if (fs::is_directory(e.path() / "wiki", ec) || fs::is_directory(e.path() / "pile", ec)) wings_found.push_back(e.path());
  }
  std::sort(wings_found.begin(), wings_found.end());
  int n = 0;
  for (auto& w : wings_found) n += read_wing(u8(w.filename()), u8(w));
  return n;
}

void Library::finish() {
  std::map<std::string, size_t> wing_order;
  for (size_t i = 0; i < wings.size(); ++i) wing_order.emplace(wings[i].first, i);
  auto order = [&](const LibPage& p) { return wing_order.count(p.wing) ? wing_order[p.wing] : wings.size(); };
  std::stable_sort(pages.begin(), pages.end(), [&](const LibPage& a, const LibPage& b) {
    if (order(a) != order(b)) return order(a) < order(b);
    if (a.wing != b.wing) return a.wing < b.wing;
    if (a.pile != b.pile) return !a.pile;
    if (a.shelf != b.shelf) return a.shelf < b.shelf;  // "" (the top level) first
    return a.id < b.id;
  });
  shelves.clear();
  for (size_t i = 0; i < pages.size(); ++i) {
    const LibPage& p = pages[i];
    if (shelves.empty() || shelves.back().wing != p.wing || shelves.back().name != p.shelf || shelves.back().pile != p.pile)
      shelves.push_back({p.wing, p.shelf, p.pile, {}});
    shelves.back().pages.push_back(int(i));
  }
}

int Library::find(const std::string& id_in) const {
  std::string id = trim(id_in);
  for (auto& c : id)
    if (c == '\\') c = '/';
  if (id.size() > 3 && id.substr(id.size() - 3) == ".md") id.resize(id.size() - 3);
  if (id.empty()) return -1;
  for (size_t i = 0; i < pages.size(); ++i)
    if (pages[i].full_id() == id) return int(i);
  for (size_t i = 0; i < pages.size(); ++i)
    if (!pages[i].pile && pages[i].id == id) return int(i);
  std::string s = lib_slug(id);
  for (size_t i = 0; i < pages.size(); ++i)
    if (!pages[i].pile && (pages[i].id == s || lib_slug(pages[i].wing + "/" + pages[i].id) == s)) return int(i);
  for (size_t i = 0; i < pages.size(); ++i)
    if (lib_slug(pages[i].title) == s) return int(i);
  return -1;
}

std::vector<std::pair<int, float>> Library::search(const std::string& q, size_t most) const {
  std::vector<std::string> ws = words_of(q);
  std::vector<std::pair<int, float>> hits;
  if (ws.empty()) return hits;
  float best = 0;
  for (size_t i = 0; i < pages.size(); ++i) {
    const LibPage& p = pages[i];
    std::string title = lower(p.title), id = lower(p.id), text = lower(p.text), tags;
    for (auto& t : p.tags) tags += lower(t) + " ";
    float score = 0;
    bool all = true;
    for (auto& w : ws) {
      float s = 0;
      if (title.find(w) != std::string::npos) s += 3;
      if (id.find(w) != std::string::npos) s += 1.5f;
      if (tags.find(w) != std::string::npos) s += 2;
      s += 0.25f * float(count_of(text, w, 8));
      if (s == 0) all = false;
      score += s;
    }
    if (!all || score <= 0) continue;
    hits.push_back({int(i), score});
    best = std::max(best, score);
  }
  std::stable_sort(hits.begin(), hits.end(), [](auto& a, auto& b) { return a.second > b.second; });
  if (hits.size() > most) hits.resize(most);
  for (auto& h : hits) h.second = std::max(0.15f, h.second / best);
  return hits;
}

// --- in the space ---

int LibraryLayout::book_of(int page) const {
  for (size_t i = 0; i < books.size(); ++i)
    if (books[i].page == page) return int(i);
  return -1;
}

namespace {

// ✎ sizes, in metres (larger than life: the space is big and seen from a way off)
constexpr float kCaseWidth = 3.0f, kCaseDepth = 0.46f, kPlinth = 0.26f, kRowHeight = 0.78f, kCaseTop = 0.12f;
constexpr int kRows = 5;
constexpr float kBoard = 0.035f, kSide = 0.06f;
constexpr float kCaseGap = 0.35f, kWingGap = 1.6f;
constexpr float kBookDepth = 0.34f;
constexpr float kTableR = 1.7f, kTableTop = 0.95f;
constexpr float kFolderGap = 0.16f;   // between two folders sharing a case
constexpr size_t kSmallFolder = 12;   // a folder of this many pages or fewer shares a case

void hsv(float h, float s, float v, float rgb[3]) {
  float r = std::fabs(h * 6 - 3) - 1, g = 2 - std::fabs(h * 6 - 2), b = 2 - std::fabs(h * 6 - 4);
  float c[3] = {std::clamp(r, 0.0f, 1.0f), std::clamp(g, 0.0f, 1.0f), std::clamp(b, 0.0f, 1.0f)};
  for (int k = 0; k < 3; ++k) rgb[k] = v * (1 - s + s * c[k]);
}

void spine_rgb(const LibPage& p, float dust, float rgb[3]) {
  if (p.pile) {
    rgb[0] = 0.78f, rgb[1] = 0.74f, rgb[2] = 0.62f;
  } else {
    // a leather colour for the shelf, a little lighter or darker by the book
    hsv(hash01(p.wing + "/" + p.shelf, 11), 0.62f, 0.34f, rgb);
    float shade = 0.85f + 0.15f * float(hash32(p.id, 5) % 3);
    for (int k = 0; k < 3; ++k) rgb[k] *= shade;
  }
  // dust in quarters, so books share a few colours (and batches)
  float q = std::round(dust * 4) / 4;
  const float grey[3] = {0.24f, 0.23f, 0.215f};
  for (int k = 0; k < 3; ++k) rgb[k] = rgb[k] + (grey[k] - rgb[k]) * (q * 0.8f);
}

float book_thick(const LibPage& p) {
  return std::clamp(0.035f + std::sqrt(float(p.text.size())) * 0.00045f, 0.04f, 0.24f);
}

std::string case_label(const Library& lib, const LibShelf& s, int part) {
  std::string name = s.name.empty() ? s.wing : s.name;
  if (lib.wings.size() > 1 && !s.name.empty()) name = s.wing + " · " + name;
  return part > 1 ? name + " (" + std::to_string(part) + ")" : name;
}

}  // namespace

LibraryLayout library_layout(const Library& lib, double now) {
  LibraryLayout lay;
  lay.floor_y = kLibraryFloor;
  // First the books into cases, each case's own way (x along it, row down from the top), then the cases round.
  struct Pending {
    BookPlace b;
    float x = 0;
    int row = 0;
  };
  struct CaseFill {
    CasePlace c;
    std::string wing;
    std::vector<Pending> books;
    float used = 0;  // the longest row's length
    int rows = 1;
  };
  std::vector<CaseFill> fills;
  const float usable = kCaseWidth - 2 * kSide - 0.16f;  // (a hand's width spare at each end)
  std::vector<int> papers;
  auto book_of_page = [&](int pi, float x, int row) {
    const LibPage& p = lib.pages[size_t(pi)];
    Pending b;
    b.b.page = pi;
    b.b.half[0] = book_thick(p) / 2;
    b.b.half[1] = (0.46f + 0.16f * hash01(p.id, 3)) / 2;
    b.b.half[2] = kBookDepth / 2;
    b.b.dust = dust_of(p, now);
    b.b.lean = b.b.dust >= 1 && hash32(p.id, 9) % 3 == 0 ? 0.12f : 0;
    spine_rgb(p, b.b.dust, b.b.rgb);
    b.x = x + b.b.half[0];
    b.row = row;
    return b;
  };
  auto step_of = [&](const Pending& b) { return 2 * b.b.half[0] + 0.004f + (b.b.lean > 0 ? 0.06f : 0); };
  auto put = [&](CaseFill& f, const Pending& b, float x_after) {
    f.books.push_back(b);
    f.c.pages.push_back(b.b.page);
    f.used = std::max(f.used, x_after);
    f.rows = std::max(f.rows, b.row + 1);
  };
  auto folder_len = [&](const LibShelf& s) {  // a folder's length on a shelf, as its books will stand
    float len = 0;
    for (int pi : s.pages) len += step_of(book_of_page(pi, 0, 0));
    return len;
  };
  // A wing's folders in order, each its own case (or cases); then its small folders, a few to a shared case.
  std::vector<int> small_folders;
  auto flush_small = [&]() {
    CaseFill* f = nullptr;
    float x = 0;
    int row = 0;
    std::vector<std::string> names;
    auto finish_case = [&]() {
      if (!f) return;
      std::string name;
      for (size_t k = 0; k < names.size() && k < 2; ++k) name += (k ? ", " : "") + names[k];
      if (names.size() > 2) name += " +" + std::to_string(names.size() - 2);
      if (names.size() == 1) f->c.label = case_label(lib, lib.shelves[size_t(f->c.shelf)], 1);
      else f->c.label = lib.wings.size() > 1 ? f->wing + " · " + name : name;
      names.clear();
    };
    for (int si : small_folders) {
      const LibShelf& s = lib.shelves[size_t(si)];
      float len = folder_len(s);
      bool fits_row = f && x + kFolderGap + len <= usable;
      if (f && !fits_row && row + 1 < kRows) ++row, x = 0, fits_row = true;
      if (!f || !fits_row) {
        finish_case();
        fills.emplace_back();
        f = &fills.back();
        f->c.shelf = si;
        f->wing = s.wing;
        x = 0, row = 0;
      } else if (x > 0) {
        x += kFolderGap;
      }
      f->c.shelves.push_back(si);
      names.push_back(s.name.empty() ? "top" : s.name);
      for (int pi : s.pages) {
        Pending b = book_of_page(pi, x, row);
        x += step_of(b);
        put(*f, b, x);
      }
    }
    finish_case();
    small_folders.clear();
  };
  for (size_t si = 0; si < lib.shelves.size(); ++si) {
    const LibShelf& s = lib.shelves[si];
    if (s.pile) {
      papers.insert(papers.end(), s.pages.begin(), s.pages.end());
      continue;
    }
    if (si > 0 && lib.shelves[si - 1].wing != s.wing) flush_small();
    if (s.pages.size() <= kSmallFolder && folder_len(s) <= usable) {  // (on one row of a shared case)
      small_folders.push_back(int(si));
      continue;
    }
    int part = 0;
    float x = 0;
    int row = kRows;  // full: start a case
    for (int pi : s.pages) {
      float thick = book_thick(lib.pages[size_t(pi)]);
      if (row >= kRows || x + thick > usable) {
        if (row < kRows && x + thick > usable) ++row, x = 0;
        if (row >= kRows) {
          CaseFill f;
          f.c.shelf = int(si);
          f.c.shelves = {int(si)};
          f.c.label = case_label(lib, s, ++part);
          f.wing = s.wing;
          fills.push_back(std::move(f));
          row = 0, x = 0;
        }
      }
      Pending b = book_of_page(pi, x, row);
      x += step_of(b);
      put(fills.back(), b, x);
    }
    if (part > 1) {  // "(1)" on the first of several
      for (auto& f : fills)
        if (f.c.shelf == int(si) && f.c.label == case_label(lib, s, 1)) f.c.label = case_label(lib, s, 1) + " (1)";
    }
  }
  flush_small();
  // Each case as tall as its rows of books, and a case of one row only as wide as it needs.
  for (auto& f : fills) {
    f.c.rows = f.rows;
    f.c.width = f.rows > 1 ? kCaseWidth : std::clamp(f.used + 2 * kSide + 0.06f + 0.1f, 1.9f, kCaseWidth);
  }
  // Round the ring: a case's width each and a gap, a wider gap between wings; the ring as big as that needs.
  float total = 0;
  for (size_t i = 0; i < fills.size(); ++i)
    total += fills[i].c.width + (i + 1 < fills.size() && fills[i + 1].wing != fills[i].wing ? kWingGap : kCaseGap);
  if (fills.size() > 0 && fills.front().wing != fills.back().wing) total += kWingGap - kCaseGap;
  lay.radius = std::max(8.0f, total / (2 * kPi));
  // Fewer cases than the ring holds: the gaps share the rest, so the cases stand all the way round, a gap between
  // wings taking four shares to one between cases, so the wings still show apart.
  auto wing_after = [&](size_t i) { return fills[i].wing != fills[(i + 1) % fills.size()].wing; };
  float shares = 0;
  for (size_t i = 0; i < fills.size(); ++i) shares += wing_after(i) ? 4.0f : 1.0f;
  const float share = shares > 0 ? (2 * kPi * lay.radius - total) / shares : 0;
  total = std::max(total, 2 * kPi * lay.radius);
  float s = 0;
  const Vec3 up{0, 1, 0};
  for (size_t i = 0; i < fills.size(); ++i) {
    CaseFill& f = fills[i];
    float mid = s + f.c.width / 2;
    float th = (mid - total / 2) / lay.radius;  // the first case to the left of straight ahead, round to the right
    Vec3 d{std::sin(th), 0, -std::cos(th)};
    f.c.out = d * -1.0f;
    f.c.along = {std::cos(th), 0, std::sin(th)};
    f.c.base = d * lay.radius + Vec3{0, lay.floor_y, 0};
    f.c.depth = kCaseDepth;
    f.c.height = kPlinth + float(f.rows) * kRowHeight + kCaseTop;
    lay.cases.push_back(f.c);
    for (auto& b : f.books) {
      BookPlace bp = b.b;
      float row_floor = kPlinth + float(f.rows - 1 - b.row) * kRowHeight + kBoard;  // above the base (on the floor)
      Vec3 left = f.c.base - f.c.along * ((f.rows > 1 ? usable : f.used) / 2);  // (one row: in the middle)
      bp.along = f.c.along, bp.up = up, bp.out = f.c.out;
      if (bp.lean > 0) {  // tipped over along the shelf, round its foot
        float c = std::cos(bp.lean), sn = std::sin(bp.lean);
        bp.up = up * c + f.c.along * sn;
        bp.along = f.c.along * c - up * sn;
      }
      bp.centre = left + f.c.along * b.x + Vec3{0, row_floor, 0} + bp.up * bp.half[1] +
                  f.c.out * -(bp.half[2] + 0.03f);
      if (bp.lean > 0) bp.centre.y -= bp.half[0] * std::sin(bp.lean);
      lay.books.push_back(bp);
    }
    s += f.c.width + (i + 1 < fills.size() && fills[i + 1].wing != f.wing ? kWingGap : kCaseGap) +
         share * (wing_after(i) ? 4.0f : 1.0f);
  }
  // The pile: papers in stacks round the reading table.
  lay.table = {0, lay.floor_y + kTableTop, 0};
  lay.table_r = kTableR;
  int stacks = std::clamp(int(papers.size() + 19) / 20, 1, 8);
  for (size_t k = 0; k < papers.size(); ++k) {
    const LibPage& p = lib.pages[size_t(papers[k])];
    int st = int(k) % stacks, level = int(k) / stacks;
    float a = 2 * kPi * (float(st) + 0.5f) / float(stacks);
    float yaw = a + (hash01(p.id, 4) - 0.5f) * 0.5f;
    BookPlace bp;
    bp.page = papers[k];
    bp.along = {std::cos(yaw), 0, std::sin(yaw)};
    bp.out = {-std::sin(yaw), 0, std::cos(yaw)};  // here: across the paper, flat
    bp.up = {0, 1, 0};
    bp.half[0] = 0.21f, bp.half[1] = 0.004f, bp.half[2] = 0.29f;
    bp.centre = lay.table + Vec3{std::sin(a), 0, -std::cos(a)} * (kTableR * 0.58f) +
                Vec3{0, 0.006f + 0.012f * float(level), 0};
    bp.dust = dust_of(p, now);
    spine_rgb(p, bp.dust, bp.rgb);
    lay.books.push_back(bp);
  }
  return lay;
}

Scene library_scene(const Library& lib, const LibraryLayout& lay, int hovered, int chosen,
                    const std::vector<float>& glow) {
  (void)lib;
  SceneBuilder bd;
  const Vec3 up{0, 1, 0};
  // the floor: dark boards, a deep red rug inside the ring
  const float floor_rgb[3] = {0.05f, 0.042f, 0.05f}, rug[3] = {0.16f, 0.035f, 0.05f};
  bd.disc(bd.group("white", Shade::Lit, floor_rgb, 1), {0, lay.floor_y, 0}, lay.radius + 3.2f, 72);
  bd.disc(bd.group("white", Shade::Lit, rug, 1), {0, lay.floor_y + 0.01f, 0}, std::max(3.0f, lay.radius - 1.6f), 72);
  // the cases
  const float wood[3] = {0.3f, 0.17f, 0.085f}, dark[3] = {0.07f, 0.04f, 0.025f};
  auto& wg = bd.group("white", Shade::Lit, wood, 1);
  auto& dg = bd.group("white", Shade::Lit, dark, 1);
  for (auto& c : lay.cases) {
    Vec3 a = c.along * (c.width / 2), o = c.out * (c.depth / 2);
    Vec3 mid = c.base - c.out * (c.depth / 2);  // the case's middle, on the floor
    auto slab = [&](SceneBuilder::Group& g, Vec3 centre, float ha, float hy, float ho) {
      bd.box(g, centre, c.along * ha, up * hy, c.out * ho);
    };
    slab(dg, mid - o + c.out * 0.02f + up * (c.height / 2), c.width / 2, c.height / 2, 0.02f);       // its back
    slab(wg, mid - a + c.along * (kSide / 2) + up * (c.height / 2), kSide / 2, c.height / 2, c.depth / 2);  // sides
    slab(wg, mid + a - c.along * (kSide / 2) + up * (c.height / 2), kSide / 2, c.height / 2, c.depth / 2);
    slab(wg, mid + up * (kPlinth / 2), c.width / 2, kPlinth / 2, c.depth / 2);  // the plinth
    slab(wg, mid + up * (c.height - kCaseTop / 2), c.width / 2 + 0.04f, kCaseTop / 2, c.depth / 2 + 0.03f);  // the top
    for (int r = 1; r < c.rows; ++r)
      slab(wg, mid + up * (kPlinth + float(r) * kRowHeight + kBoard / 2), c.width / 2 - kSide, kBoard / 2, c.depth / 2);
  }
  // the reading table: a round top on a thick foot
  bd.disc(bd.group("white", Shade::Lit, wood, 1), lay.table, lay.table_r, 48);
  bd.box(dg, lay.table - up * 0.04f, Vec3{lay.table_r * 0.7f, 0, 0}, up * 0.035f, Vec3{0, 0, lay.table_r * 0.7f});
  bd.box(dg, Vec3{0, (lay.floor_y + lay.table.y) / 2, 0}, Vec3{0.28f, 0, 0}, up * ((lay.table.y - lay.floor_y) / 2),
         Vec3{0, 0, 0.28f});
  // the books and papers
  for (auto& b : lay.books) {
    bool hot = b.page == hovered, picked = b.page == chosen;
    float g = b.page >= 0 && size_t(b.page) < glow.size() ? glow[size_t(b.page)] : 0;
    float rgb[3] = {b.rgb[0], b.rgb[1], b.rgb[2]};
    if (hot || picked)
      for (float& v : rgb) v = std::min(1.0f, v * 1.7f + 0.05f);
    Vec3 c = b.centre;
    if (g > 0 && b.half[1] > 0.05f) c = c + b.out * (0.08f * g + 0.06f);  // a found book comes forward on its shelf
    if (g > 0) {  // ... and shines, gold over its own colour
      float lit[3];
      for (int k = 0; k < 3; ++k) lit[k] = std::round((0.45f * rgb[k] + 0.55f * (k == 0 ? 1.0f : k == 1 ? 0.8f : 0.4f)) * 8) / 8;
      bd.box(bd.group("white", Shade::Glow, lit, std::round((0.6f + 0.6f * g) * 4) / 4), c, b.along * b.half[0],
             b.up * b.half[1], b.out * b.half[2]);
    } else {
      bd.box(bd.group("white", Shade::Lit, rgb, 1), c, b.along * b.half[0], b.up * b.half[1], b.out * b.half[2]);
    }
    if (g > 0 || hot || picked) {  // a light round it
      const float gold[3] = {1.0f, 0.78f, 0.35f}, white[3] = {1, 1, 1};
      float pad = 0.018f;
      float strength = picked ? 0.55f : hot ? 0.35f : std::round((0.25f + 0.5f * g) * 8) / 8;
      bd.box(bd.group("white", Shade::Add, g > 0 && !hot && !picked ? gold : white, strength), c,
             b.along * (b.half[0] + pad), b.up * (b.half[1] + pad), b.out * (b.half[2] + pad));
    }
  }
  return bd.finish();
}

int library_pick(const LibraryLayout& lay, const Ray& ray, float* t_out) {
  int best = -1;
  float best_t = 1e30f;
  for (auto& b : lay.books) {
    // the ray in the book's own frame: a slab test per axis
    const Vec3 ax[3] = {b.along, b.up, b.out};
    Vec3 d = b.centre - ray.origin;
    float tmin = 0, tmax = 1e30f;
    bool miss = false;
    for (int k = 0; k < 3 && !miss; ++k) {
      float e = dot(ax[k], d), f = dot(ax[k], ray.dir), h = b.half[k] + (b.half[k] < 0.02f ? 0.02f : 0.004f);
      if (std::fabs(f) > 1e-7f) {
        float t1 = (e + h) / f, t2 = (e - h) / f;
        if (t1 > t2) std::swap(t1, t2);
        tmin = std::max(tmin, t1), tmax = std::min(tmax, t2);
        if (tmin > tmax) miss = true;
      } else if (-e - h > 0 || -e + h < 0) {
        miss = true;
      }
    }
    if (!miss && tmin < best_t) best_t = tmin, best = b.page;
  }
  if (t_out) *t_out = best_t;
  return best;
}

// --- the door ---

namespace {

std::string str_list(const std::vector<std::string>& v) {
  std::string s = "[";
  for (size_t i = 0; i < v.size(); ++i) s += (i ? ", " : "") + json::quote(v[i]);
  return s + "]";
}

AgentReply reply(int status, const std::string& body) { return {status, "application/json", body}; }
AgentReply error(int status, const std::string& why) { return reply(status, "{\"error\": " + json::quote(why) + "}"); }

std::string line_with(const std::string& text, const std::string& word) {
  std::string lo = lower(text);
  size_t at = word.empty() ? std::string::npos : lo.find(word);
  size_t a = at == std::string::npos ? 0 : lo.rfind('\n', at);
  a = a == std::string::npos ? 0 : (at == std::string::npos ? 0 : a + 1);
  size_t b = text.find('\n', at == std::string::npos ? 0 : at);
  std::string l = trim(text.substr(a, b == std::string::npos ? std::string::npos : b - a));
  if (l.size() > 200) l = l.substr(0, 197) + "...";
  return l;
}

}  // namespace

std::optional<AgentReply> library_handle(const Library& lib, const AgentRequest& req,
                                         std::vector<std::pair<int, float>>* show, bool* show_asked) {
  if (req.path.rfind("/library", 0) != 0) return std::nullopt;
  double now = days_now();
  auto q = [&](const char* k) {
    auto it = req.query.find(k);
    return it == req.query.end() ? std::string() : it->second;
  };
  if (req.path == "/library" && req.method == "GET") {
    std::string s = "{\"wings\": [";
    for (size_t i = 0; i < lib.wings.size(); ++i) {
      int n = 0, piles = 0;
      for (auto& p : lib.pages)
        if (p.wing == lib.wings[i].first) (p.pile ? piles : n)++;
      s += std::string(i ? ", " : "") + "{\"name\": " + json::quote(lib.wings[i].first) + ", \"folder\": " +
           json::quote(lib.wings[i].second) + ", \"pages\": " + std::to_string(n) + ", \"pile\": " + std::to_string(piles) + "}";
    }
    s += "], \"shelves\": [";
    for (size_t i = 0; i < lib.shelves.size(); ++i) {
      const LibShelf& sh = lib.shelves[i];
      int dusty = 0;
      for (int pi : sh.pages) dusty += dust_of(lib.pages[size_t(pi)], now) > 0;
      s += std::string(i ? ", " : "") + "{\"wing\": " + json::quote(sh.wing) + ", \"name\": " + json::quote(sh.name) +
           ", \"pile\": " + (sh.pile ? "true" : "false") + ", \"pages\": " + std::to_string(sh.pages.size()) +
           ", \"dusty\": " + std::to_string(dusty) + "}";
    }
    s += "], \"dust_days\": " + json::number(kDustDays) + "}";
    return reply(200, s);
  }
  if (req.path == "/library/book" && req.method == "GET") {
    int i = lib.find(q("id"));
    if (i < 0) return error(404, "no page \"" + q("id") + "\" (GET /library/search?q= finds them)");
    const LibPage& p = lib.pages[size_t(i)];
    std::vector<std::string> from;
    if (!p.pile)
      for (auto& o : lib.pages)
        if (o.wing == p.wing && std::find(o.links.begin(), o.links.end(), p.id) != o.links.end()) from.push_back(o.full_id());
    std::string s = "{\"id\": " + json::quote(p.full_id()) + ", \"title\": " + json::quote(p.title) +
                    ", \"by\": " + json::quote(p.by) + ", \"at\": " + json::quote(p.at) + ", \"checked\": " +
                    json::quote(p.checked) + ", \"source\": " + json::quote(p.source) + ", \"tags\": " +
                    str_list(p.tags) + ", \"links\": " + str_list(p.links) + ", \"linked_from\": " + str_list(from) +
                    ", \"dust\": " + json::number(std::round(dust_of(p, now) * 100) / 100) + ", \"file\": " +
                    json::quote(p.file) + ", \"text\": " + json::quote(p.text) + "}";
    return reply(200, s);
  }
  if (req.path == "/library/search" && req.method == "GET") {
    std::string words = q("q");
    auto hits = lib.search(words, 20);
    auto ws = words_of(words);
    std::string s = "{\"q\": " + json::quote(words) + ", \"hits\": [";
    for (size_t i = 0; i < hits.size(); ++i) {
      const LibPage& p = lib.pages[size_t(hits[i].first)];
      s += std::string(i ? ", " : "") + "{\"id\": " + json::quote(p.full_id()) + ", \"title\": " + json::quote(p.title) +
           ", \"score\": " + json::number(std::round(hits[i].second * 100) / 100) + ", \"line\": " +
           json::quote(line_with(p.text, ws.empty() ? "" : ws[0])) + "}";
    }
    return reply(200, s + "]}");
  }
  if (req.path == "/library/show" && req.method == "POST") {
    json::Value v;
    if (!json::parse(req.body.empty() ? "{}" : req.body, v) || v.kind != json::Value::Kind::Object)
      return error(400, "the body isn't a JSON object: {\"q\": \"words\"} or {\"ids\": [...]}");
    std::vector<std::pair<int, float>> found;
    if (auto* ids = v.get("ids"); ids && ids->kind == json::Value::Kind::Array) {
      for (auto& e : ids->a)
        if (int i = lib.find(e.s); i >= 0) found.push_back({i, 1.0f});
    } else {
      found = lib.search(v.str("q"), 30);
    }
    if (show) *show = found;
    if (show_asked) *show_asked = true;
    return reply(200, "{\"shown\": " + std::to_string(found.size()) + "}");
  }
  return error(404, "the library's routes: GET /library, /library/book?id=, /library/search?q=, POST /library/show");
}

// --- a page made plain, for reading ---

std::string library_plain(const std::string& md) {
  std::vector<std::string> lines;
  {
    std::istringstream in(md);
    std::string l;
    while (std::getline(in, l)) {
      if (!l.empty() && l.back() == '\r') l.pop_back();
      lines.push_back(l);
    }
  }
  auto rule = [](const std::string& t) {  // a table's line of dashes
    return !t.empty() && t[0] == '|' && t.find('-') != std::string::npos && t.find_first_not_of("|-: ") == std::string::npos;
  };
  std::string out;
  bool fence = false;
  for (size_t li = 0; li < lines.size(); ++li) {
    const std::string& l = lines[li];
    std::string t = trim(l);
    if (t.rfind("```", 0) == 0) {
      fence = !fence;
      continue;
    }
    if (fence) {
      out += "    " + l + "\n";
      continue;
    }
    if (rule(t)) continue;
    std::string mark;  // "\x02" a table's head row, "\x03" one of its rows
    if (t.size() > 1 && t[0] == '|') {
      mark = li + 1 < lines.size() && rule(trim(lines[li + 1])) ? "\x02" : "\x03";
      std::string cells, cell;
      std::string inner = t.substr(1, t.back() == '|' ? t.size() - 2 : std::string::npos);
      int depth = 0;  // (a "|" inside [[link|words]] isn't a cell's edge)
      for (size_t k = 0; k <= inner.size(); ++k) {
        if (k == inner.size() || (inner[k] == '|' && depth == 0)) {
          cells += (cells.empty() ? "" : "\x1f") + trim(cell);
          cell.clear();
          continue;
        }
        if (inner.compare(k, 2, "[[") == 0) ++depth;
        if (inner.compare(k, 2, "]]") == 0 && depth > 0) --depth;
        cell += inner[k];
      }
      t = cells;
    }
    bool heading = false;
    if (mark.empty() && !t.empty() && t[0] == '#') {
      size_t n = t.find_first_not_of('#');
      if (n != std::string::npos && n <= 6 && t[n] == ' ') t = trim(t.substr(n)), heading = true;
    }
    if (!heading && mark.empty()) {
      if (t.rfind("- ", 0) == 0 || t.rfind("* ", 0) == 0) t = "\xE2\x80\xA2 " + t.substr(2);
      else if (t.rfind("> ", 0) == 0) t = "  " + t.substr(2);
      // keep the leading spaces of nested bullets
      size_t lead = l.find_first_not_of(' ');
      if (lead != std::string::npos && lead >= 2 && !t.empty()) t = std::string(std::min<size_t>(lead, 8), ' ') + t;
    }
    // inline marks: [[a|b]] -> b, [[a]] -> a, [t](u) -> t, **x** / __x__ / `x` -> x
    std::string r;
    std::vector<size_t> closers;  // where an *italic*'s closing mark stands, to be dropped when reached
    for (size_t i = 0; i < t.size();) {
      if (std::find(closers.begin(), closers.end(), i) != closers.end()) {
        ++i;
        continue;
      }
      if (t.compare(i, 2, "[[") == 0) {
        size_t c = t.find("]]", i + 2);
        if (c != std::string::npos) {
          std::string in2 = t.substr(i + 2, c - i - 2);
          size_t bar = in2.find('|');
          r += bar == std::string::npos ? in2 : in2.substr(bar + 1);
          i = c + 2;
          continue;
        }
      }
      if (t[i] == '[') {
        size_t c = t.find("](", i + 1);
        size_t e = c == std::string::npos ? std::string::npos : t.find(')', c + 2);
        if (c != std::string::npos && e != std::string::npos && t.find('\n', i) == std::string::npos) {
          r += t.substr(i + 1, c - i - 1);
          i = e + 1;
          continue;
        }
      }
      if (t.compare(i, 2, "**") == 0 || t.compare(i, 2, "__") == 0) {
        i += 2;
        continue;
      }
      if (t[i] == '`') {
        ++i;
        continue;
      }
      if ((t[i] == '*' || t[i] == '_') && (i == 0 || t[i - 1] == ' ' || t[i - 1] == '(') && i + 1 < t.size() &&
          t[i + 1] != ' ' && t[i + 1] != t[i]) {  // *italic*: its marks go (not a star in "2 * 3", nor a_name's)
        size_t j = i + 1;
        for (; j < t.size(); ++j) {
          if (t[j] == '`' || t.compare(j, 2, "[[") == 0) {  // (a mark inside code or a link doesn't close it)
            size_t e = t[j] == '`' ? t.find('`', j + 1) : t.find("]]", j + 2);
            if (e == std::string::npos) break;
            j = e + (t[j] == '`' ? 0 : 1);
            continue;
          }
          if (t[j] == t[i] && t[j - 1] != ' ' && (j + 1 >= t.size() || !std::isalnum((unsigned char)t[j + 1]))) break;
        }
        if (j < t.size() && t[j] == t[i]) {  // the marks go; what's between is read as usual
          closers.push_back(j);
          ++i;
          continue;
        }
      }
      r += t[i++];
    }
    out += (heading ? "\x01" : mark) + r + "\n";
  }
  return out;
}

}  // namespace fi
