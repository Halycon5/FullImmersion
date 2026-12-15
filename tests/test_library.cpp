// The Library's core: pages read with their front lines and links, shelves, dust, search, the layout, picking a
// book, the door's routes, and Markdown made plain.
#include <algorithm>
#include "core/library.h"
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>

using namespace fi;

static int g_failed = 0, g_checks = 0;
#define CHECK(cond)                                               \
  do {                                                            \
    ++g_checks;                                                   \
    if (!(cond)) {                                                \
      ++g_failed;                                                 \
      std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
    }                                                             \
  } while (0)

static void test_words() {
  CHECK(lib_slug("The Lines: branching!") == "the-lines-branching");
  CHECK(lib_slug("plans/The Lines") == "plans/the-lines");
  CHECK(lib_slug("  -x- / -y- ") == "x/y");
  CHECK(lib_slug("") == "untitled");
  CHECK(std::fabs(iso_days("1970-01-02") - 1) < 1e-9);
  CHECK(std::fabs(iso_days("2026-11-26T12:00:00.000Z") - (iso_days("2026-11-26") + 0.5)) < 1e-6);
  CHECK(iso_days("yesterday") < 0);
  CHECK(iso_days("2026-13-01") < 0);
}

static Library sample() {
  Library lib;
  lib.wings.push_back({"rz", "X:\\rz"});
  lib.wings.push_back({"fullimmersion", "X:\\fi"});
  lib.add("rz", false, "readme.md",
          "---\ntitle: RZ Engine wiki\nby: origin\nat: 2026-11-20T13:27:26.000Z\ntags: engine, start\n---\n# RZ Engine wiki\n\n"
          "Read [[design-bible]] first, then [[Plans/Readme|the plans]] and [[design-bible#rules]].\n");
  lib.add("rz", false, "design-bible.md", "---\r\ntitle: The design bible\r\nat: 2026-12-01\r\n---\r\nRe-use, fork, don't rewrite.\r\n");
  lib.add("rz", false, "plans\\readme.md", "# Locus's plans\n\nHow things get built. The lines: see [[plans/the-lines]].\n");
  lib.add("rz", false, "plans/the-lines.md",
          "---\ntitle: The lines\nat: 2026-09-01T00:00:00Z\nchecked: 2026-12-10\n---\nTrains, terminals and plazas.\n");
  lib.add("rz", true, "2026-11-11-sccache.md", "---\ntitle: A link error after a sync\nat: 2026-10-01\ntags: build\n---\nstale objects\n");
  lib.add("fullimmersion", false, "readme.md", "---\ntitle: FullImmersion\nat: 2026-12-15\n---\n# FullImmersion\nThe trunk.\n");
  lib.finish();
  return lib;
}

static void test_pages() {
  Library lib = sample();
  CHECK(lib.pages.size() == 6);
  int r = lib.find("rz/readme");
  CHECK(r >= 0);
  if (r < 0) return;
  const LibPage& p = lib.pages[size_t(r)];
  CHECK(p.title == "RZ Engine wiki");
  CHECK(p.by == "origin");
  CHECK(p.tags.size() == 2 && p.tags[1] == "start");
  CHECK(p.shelf.empty());
  CHECK(p.text.rfind("# RZ Engine wiki", 0) == 0);
  CHECK(p.links.size() == 2);  // design-bible (once), plans/readme
  CHECK(p.links.size() == 2 && p.links[0] == "design-bible" && p.links[1] == "plans/readme");
  int b = lib.find("design-bible");
  CHECK(b >= 0 && lib.pages[size_t(b)].title == "The design bible");  // CRLF front lines read
  CHECK(b >= 0 && lib.pages[size_t(b)].text == "Re-use, fork, don't rewrite.\n");
  int pr = lib.find("plans/readme");
  CHECK(pr >= 0 && lib.pages[size_t(pr)].title == "Locus's plans");  // no front lines: its first heading
  CHECK(pr >= 0 && lib.pages[size_t(pr)].shelf == "plans");          // (a backslash in its path is a folder)
  CHECK(lib.find("rz/pile/2026-11-11-sccache") >= 0);
  CHECK(lib.find("The Lines") >= 0);  // by title
  CHECK(lib.find("fullimmersion/readme") >= 0);
  CHECK(lib.find("nothing-here") == -1);
  // shelves: rz's top level, rz plans, rz pile, then fullimmersion (wings in the order given)
  CHECK(lib.shelves.size() == 4);
  if (lib.shelves.size() == 4) {
    CHECK(lib.shelves[0].wing == "rz" && lib.shelves[0].name.empty() && lib.shelves[0].pages.size() == 2);
    CHECK(lib.shelves[1].name == "plans" && lib.shelves[1].pages.size() == 2);
    CHECK(lib.shelves[2].pile && lib.shelves[2].name == "pile");
    CHECK(lib.shelves[3].wing == "fullimmersion");
  }
}

static void test_dust() {
  Library lib = sample();
  double now = iso_days("2026-12-15");
  const LibPage& lines = lib.pages[size_t(lib.find("plans/the-lines"))];
  CHECK(dust_of(lines, now) == 0);  // written in September, but checked on the 10th
  const LibPage& note = lib.pages[size_t(lib.find("rz/pile/2026-11-11-sccache"))];
  float d = dust_of(note, now);  // 75 days: half way from 30 to 90
  CHECK(d > 0.7f && d < 0.8f);
  CHECK(dust_of(note, iso_days("2027-06-01")) == 1);
  LibPage undated;
  CHECK(dust_of(undated, now) == 0);
}

static void test_search() {
  Library lib = sample();
  auto hits = lib.search("lines");
  CHECK(!hits.empty() && lib.pages[size_t(hits[0].first)].id == "plans/the-lines");
  CHECK(!hits.empty() && hits[0].second == 1.0f);
  CHECK(hits.size() == 2);  // the plan, and the plans' readme that mentions it
  CHECK(lib.search("lines trains").size() == 1);  // every word must be there
  CHECK(lib.search("build").size() == 1);        // a tag
  CHECK(lib.search("   ").empty());
}

static void test_layout() {
  Library lib = sample();
  double now = iso_days("2026-12-15");
  LibraryLayout lay = library_layout(lib, now);
  CHECK(lay.cases.size() == 2);  // rz's two small folders share a case; fullimmersion's top level
  CHECK(lay.books.size() == 6);  // five on shelves, one paper
  CHECK(lay.radius >= 8);
  for (auto& c : lay.cases) {
    CHECK(std::fabs(length(Vec3{c.base.x, 0, c.base.z}) - lay.radius) < 1e-3f);
    CHECK(c.base.y == lay.floor_y);
    CHECK(dot(c.out, c.base) < 0);  // facing in
  }
  CHECK(lay.cases[0].label == "rz · top, plans");
  CHECK(lay.cases[0].shelves.size() == 2 && lay.cases[0].rows == 1);
  CHECK(lay.cases[1].label == "fullimmersion" && lay.cases[1].shelves.size() == 1);
  {
    size_t on = 0;
    for (auto& c : lay.cases) on += c.pages.size();
    CHECK(on == 5);  // every shelved page counted on exactly one case
  }
  // Each book inside the ring and above the floor; the paper on the table.
  for (auto& b : lay.books) {
    const LibPage& p = lib.pages[size_t(b.page)];
    CHECK(b.centre.y > lay.floor_y);
    CHECK(b.centre.y - b.half[1] >= lay.floor_y + (p.pile ? 0.9f : 0.26f) - 1e-3f);  // on a shelf or the table
    if (p.pile) CHECK(std::fabs(b.centre.y - lay.table.y) < 0.05f);
    else CHECK(length(Vec3{b.centre.x, 0, b.centre.z}) > lay.radius &&
                    length(Vec3{b.centre.x, 0, b.centre.z}) < lay.radius + 0.5f + 1.6f);  // in its case, behind the front edge
  }
  // Same pages, same places.
  LibraryLayout again = library_layout(lib, now);
  CHECK(again.books.size() == lay.books.size());
  CHECK(length(again.books[2].centre - lay.books[2].centre) < 1e-6f);
  // Picking: a ray from the centre straight at a book finds it; one at the floor finds nothing.
  const BookPlace& b = lay.books[0];
  Vec3 front = b.centre + b.out * b.half[2];  // its spine, as you'd point at it
  Vec3 from = front + b.out * 3.0f;
  Ray ray{from, normalize(front - from)};
  float t = 0;
  int got = library_pick(lay, ray, &t);
  if (got != b.page) std::printf("picked %d not %d (t %f)\n", got, b.page, t);
  CHECK(got == b.page);
  CHECK(t > 0 && t < length(b.centre - from));
  // from the middle of the room a neighbour's corner may come first, but some book is found
  CHECK(library_pick(lay, Ray{{0, b.centre.y, 0}, normalize(b.centre - Vec3{0, b.centre.y, 0})}) >= 0);
  CHECK(library_pick(lay, Ray{{0, 5, 0}, {0, 1, 0}}) == -1);
  // The scene has geometry and a glow when asked.
  std::vector<float> glow(lib.pages.size(), 0);
  glow[size_t(b.page)] = 1;
  Scene plain = library_scene(lib, lay, -1, -1, {});
  Scene lit = library_scene(lib, lay, -1, -1, glow);
  CHECK(!plain.indices.empty());
  CHECK(lit.indices.size() > plain.indices.size());
  bool add = false;
  for (auto& bt : lit.batches) add |= bt.shade == Shade::Add;
  CHECK(add);
}

static void test_many() {
  // A shelf too long for one case spills into a second, labelled (1) and (2).
  Library lib;
  lib.wings.push_back({"rz", ""});
  for (int i = 0; i < 400; ++i)
    lib.add("rz", false, "log/day-" + std::to_string(1000 + i) + ".md", std::string(4000, 'x'));
  lib.finish();
  LibraryLayout lay = library_layout(lib, iso_days("2026-12-15"));
  CHECK(lay.cases.size() >= 2);
  CHECK(lay.cases.size() >= 2 && lay.cases[0].label == "log (1)" && lay.cases[1].label == "log (2)");
  CHECK(lay.books.size() == 400);
  // every book stands inside its case's height
  for (auto& b : lay.books) CHECK(b.centre.y + b.half[1] < lay.floor_y + lay.cases[0].height);
  CHECK(lay.cases[0].rows == 5);
  // no two books overlap along a shelf
  for (size_t i = 1; i < lay.books.size(); ++i) {
    const BookPlace &a = lay.books[i - 1], &b = lay.books[i];
    if (std::fabs(a.centre.y - b.centre.y) > 0.01f || length(a.out - b.out) > 1e-4f) continue;
    CHECK(dot(b.centre - a.centre, a.along) >= a.half[0] + b.half[0] - 1e-4f);
  }
  // Every book's ends inside its case's sides.
  for (auto& c : lay.cases)
    for (auto& b : lay.books) {
      if (std::find(c.pages.begin(), c.pages.end(), b.page) == c.pages.end()) continue;
      Vec3 rel = b.centre - c.base;
      CHECK(std::fabs(dot(rel, c.along)) + b.half[0] <= c.width / 2 - 0.06f + 1e-4f);
    }
}

static void test_small_folders() {
  // Twelve folders of two pages each and one of twenty: the big one has its case, the small ones share.
  Library lib;
  lib.wings.push_back({"rz", ""});
  for (int i = 0; i < 20; ++i) lib.add("rz", false, "big/p" + std::to_string(i) + ".md", std::string(3000, 'x'));
  for (int k = 0; k < 12; ++k)
    for (int i = 0; i < 2; ++i)
      lib.add("rz", false, "f" + std::to_string(10 + k) + "/p" + std::to_string(i) + ".md", std::string(2000, 'y'));
  lib.finish();
  LibraryLayout lay = library_layout(lib, iso_days("2026-12-15"));
  CHECK(lay.cases.size() >= 2 && lay.cases.size() <= 3);
  CHECK(lay.cases[0].label == "big" && lay.cases[0].pages.size() == 20);
  CHECK(lay.cases[1].shelves.size() >= 6);
  CHECK(lay.cases[1].label.find("f10, f11 +") == 0);
  size_t on = 0, folders = 0;
  for (auto& c : lay.cases) on += c.pages.size(), folders += c.shelves.size();
  CHECK(on == 44 && folders == 13);
  for (auto& c : lay.cases) CHECK(c.rows >= 1 && c.rows <= 5);
}

static void test_door() {
  Library lib = sample();
  AgentRequest req;
  req.method = "GET";
  req.path = "/library";
  auto r = library_handle(lib, req);
  CHECK(r && r->status == 200 && r->body.find("\"fullimmersion\"") != std::string::npos);
  req.path = "/library/book";
  req.query["id"] = "plans/the-lines";
  r = library_handle(lib, req);
  CHECK(r && r->status == 200 && r->body.find("Trains, terminals") != std::string::npos);
  CHECK(r && r->body.find("\"linked_from\": [\"rz/plans/readme\"]") != std::string::npos);
  req.query["id"] = "nope";
  r = library_handle(lib, req);
  CHECK(r && r->status == 404);
  req.path = "/library/search";
  req.query["q"] = "design";
  r = library_handle(lib, req);
  CHECK(r && r->status == 200 && r->body.find("rz/design-bible") != std::string::npos);
  req.method = "POST";
  req.path = "/library/show";
  req.body = "{\"ids\": [\"rz/readme\", \"missing\"]}";
  std::vector<std::pair<int, float>> shown;
  bool asked = false;
  r = library_handle(lib, req, &shown, &asked);
  CHECK(r && r->status == 200 && asked && shown.size() == 1);
  req.path = "/mind";
  CHECK(!library_handle(lib, req));
}

static void test_plain() {
  std::string p = library_plain("# Title\n\nSee [[a/b|the b page]] and [[c]], **bold** `code` [site](http://x).\n"
                                "| a | b |\n|---|---|\n| 1 | 2 |\n| [[x|y]] | z |\n- one\n  - two\n```\nraw\n```\n");
  CHECK(p.find("\x01Title\n") == 0);
  {
    std::string it = library_plain("- *Black Friday* and _quiet_ x\n2 * 3 is a_name *not closed\n* a bullet\n");
    CHECK(it.find("Black Friday and quiet x") != std::string::npos);
    CHECK(it.find("2 * 3 is a_name *not closed") != std::string::npos);
    CHECK(it.find("a bullet") != std::string::npos);
    std::string in = library_plain("_(Goes on in [[plans/x|the plan]], **Canon**.)_ and the _deps folder `test_<t>`\n");
    CHECK(in.find("(Goes on in the plan, Canon.) and the _deps folder test_<t>") != std::string::npos);
  }
  CHECK(p.find("See the b page and c, bold code site.") != std::string::npos);
  CHECK(p.find("|---|") == std::string::npos);
  CHECK(p.find("\x02" "a\x1f" "b\n") != std::string::npos);
  CHECK(p.find("\x03" "1\x1f" "2\n") != std::string::npos);
  CHECK(p.find("\x03" "y\x1f" "z\n") != std::string::npos);
  CHECK(p.find("\xE2\x80\xA2 one") != std::string::npos);
  CHECK(p.find("  \xE2\x80\xA2 two") != std::string::npos);
  CHECK(p.find("    raw") != std::string::npos);
  CHECK(p.find("```") == std::string::npos);
}

static void test_disk() {
  // A Library folder with two wings, read from disk (.history skipped).
  namespace fs = std::filesystem;
  fs::path root = fs::temp_directory_path() / "fi_library_test";
  fs::remove_all(root);
  auto write = [](const fs::path& p, const std::string& s) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << s;
  };
  write(root / "rz" / "wiki" / "readme.md", "---\ntitle: RZ\n---\nhi\n");
  write(root / "rz" / "wiki" / "plans" / "p1.md", "# Plan one\n");
  write(root / "rz" / "wiki" / ".history" / "readme" / "old.md", "old\n");
  write(root / "rz" / "pile" / "n1.md", "---\ntitle: A note\n---\n");
  write(root / "life" / "wiki" / "readme.md", "# Life\n");
  write(root / "notawing" / "x.txt", "x");
  Library lib;
  CHECK(lib.read(root.string()) == 4);
  lib.finish();
  CHECK(lib.wings.size() == 2);
  CHECK(lib.find("rz/plans/p1") >= 0);
  CHECK(lib.find("life/readme") >= 0);
  CHECK(lib.find("rz/pile/n1") >= 0);
  // A wing's own folder (the Switchboard's knowledge) reads as one wing.
  Library one;
  CHECK(one.read((root / "rz").string(), "rz") == 3);
  CHECK(one.wings.size() == 1 && one.wings[0].first == "rz");
  fs::remove_all(root);
}

int main() {
  test_words();
  test_pages();
  test_dust();
  test_search();
  test_layout();
  test_many();
  test_small_folders();
  test_door();
  test_plain();
  test_disk();
  std::printf("%d of %d checks passed\n", g_checks - g_failed, g_checks);
  return g_failed ? 1 : 0;
}
