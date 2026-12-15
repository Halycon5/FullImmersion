// The Library: every project's wiki in one folder, shown as books on shelves in the middle of the mind space.
//
// Milk, 2026-12-15: "a very physical wiki Like real books for files and documents, in the mind space" and "one solid
// source of everything". She chose E:\Library, a wing per project (rz, fullimmersion, life ...). A wing is laid out
// as the Switchboard keeps its knowledge (its core/knowledge.js), so the Switchboard writes the rz wing unchanged:
//
//   <wing>\wiki\<folder>\<page>.md   a page: front lines (title, by, at, tags, source, checked) between "---" lines,
//                                    then Markdown, [[links]] to other pages by id; earlier wordings in wiki\.history
//   <wing>\pile\<note>.md            a loose note: found, not yet agreed (same front lines)
//   <wing>\files\...                 pictures and the rest
//
// In the space: a ring of bookcases round the globe's centre, a case per folder of a wing (more when it's full), a
// book per page, its spine the folder's colour, as thick as the page is long. Pages nobody has touched in a while
// gather dust (greyer, and past kDustLean days they lean); "checked:" in a page's front lines counts as touched. The
// pile's notes lie as papers on the reading table in the middle.
//
// Where the Library is: FI_LIBRARY, else the first line of %APPDATA%\FullImmersion\library_root.txt, else E:\Library;
// if that isn't there, the Switchboard's own knowledge folder (the rz wing alone). Read-only here: FullImmersion
// never writes a page yet.
//
// No platform, no GPU: tested on its own.
#pragma once
#include "core/agents.h"
#include "core/scene.h"
#include "core/vec.h"
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace fi {

constexpr double kDustDays = 30;  // ✎ untouched this long: dusty
constexpr double kDustLean = 90;  // ✎ ... and this long: fully grey, leaning

struct LibPage {
  std::string wing;   // "rz"
  bool pile = false;  // a loose note, not a wiki page
  std::string id;     // within its wing: "plans/the-lines" (a pile note: its file name without .md)
  std::string shelf;  // the folder it's in ("plans"), or "" for the wing's top level
  std::string title, by, at, checked, source;
  std::vector<std::string> tags;
  std::vector<std::string> links;  // [[links]] in it, as page ids (slugged)
  std::string text;                // the body, after the front lines
  std::string file;                // where it is on disk (UTF-8)
  std::string full_id() const { return wing + "/" + (pile ? "pile/" : "") + id; }
  // The newest of "at" and "checked", as days since 1970 (-1 if neither is a date).
  double touched() const;
};

struct LibShelf {
  std::string wing, name;  // name "" is the wing's top level; "pile" its pile
  bool pile = false;
  std::vector<int> pages;
};

// The Switchboard's slug: lower case, a-z 0-9 and / kept, runs of anything else one "-", none at the ends.
std::string lib_slug(const std::string& s);
// ISO 8601 ("2026-11-26T00:50:41.403Z", or just "2026-11-26") as days since 1970, -1 if it isn't one.
double iso_days(const std::string& iso);
double days_now();
// 0 (touched within kDustDays) .. 1 (kDustLean or more); unknown dates count as fresh.
float dust_of(const LibPage& p, double now_days);

struct Library {
  std::vector<std::pair<std::string, std::string>> wings;  // name, folder
  std::vector<LibPage> pages;
  std::vector<LibShelf> shelves;  // made by finish()

  // A page from its file's text. rel: its path under wiki\ (or pile\), "/" between folders.
  void add(const std::string& wing, bool pile, const std::string& rel, const std::string& text,
           const std::string& file = "");
  // Every page and note under a wing's folder (std::filesystem; folders starting "." are skipped). Returns how many.
  int read_wing(const std::string& name, const std::string& folder);
  // Reads the Library at `root`: each folder in it with a wiki\ or pile\ inside is a wing; or `root` itself is one
  // wing (named `fallback_wing`) if it has a wiki\ of its own.
  int read(const std::string& root, const std::string& fallback_wing = "rz");
  void finish();  // shelves, sorted; call after adding

  // "rz/plans/the-lines", "plans/the-lines" (the first wing that has it), "rz/pile/<note>", or a title. -1 if none.
  int find(const std::string& id) const;
  // The pages a few words find, best first, with a score (0..1]: title words count most, then tags, then the text.
  std::vector<std::pair<int, float>> search(const std::string& words, size_t most = 30) const;
};

// --- in the space ---

struct BookPlace {
  int page = -1;
  Vec3 centre;
  Vec3 along, up, out;   // unit: along the shelf (left to right as you face it), up the spine, out of the case
  float half[3] = {};    // half its thickness, height and depth (along, up, out)
  float rgb[3] = {};     // its spine, dust and all (linear)
  float dust = 0;
  float lean = 0;        // radians it leans along the shelf
};
struct CasePlace {
  int shelf = -1;        // its (first) folder
  std::vector<int> shelves;  // every folder with books in it: one, or a few small ones sharing
  std::vector<int> pages;    // the pages on it
  std::string label;     // "plans", "plans (2)", or "lore, maps, tools" when they share
  Vec3 base;             // the middle of its front edge, on the floor
  Vec3 along, out;       // unit: its width (left to right as you face it), and towards the centre
  float width = 0, height = 0, depth = 0;
  int rows = 1;          // shelves of books, as many as it holds (at most five)
};
struct LibraryLayout {
  std::vector<BookPlace> books;  // wiki pages on the shelves, then the pile's papers on the table
  std::vector<CasePlace> cases;
  float radius = 0;              // the ring of cases' front edge, from the centre
  float floor_y = 0;
  Vec3 table;                    // the reading table's top, in the middle
  float table_r = 0;
  int book_of(int page) const;   // its place, or -1
};

constexpr float kLibraryFloor = -3.0f;  // metres below the globe's centre

// The pages placed. Every page gets the same place each time from the same pages (no randomness but its id's hash).
LibraryLayout library_layout(const Library& lib, double now_days);
// The cases, the books, the table and its papers, the floor. `glow` (per page, 0..1, may be empty): what a search
// found, lit up and leaning out of its shelf.
Scene library_scene(const Library& lib, const LibraryLayout& lay, int hovered_page, int chosen_page,
                    const std::vector<float>& glow);
// The page whose book (or paper) a ray meets first, or -1.
int library_pick(const LibraryLayout& lay, const Ray& ray, float* t = nullptr);

// The door's routes, for agents (read-only):
//   GET  /library                      the wings and their shelves, how many pages each, how dusty
//   GET  /library/book?id=<id>         one page: its front lines, links, links to it, and text
//   GET  /library/search?q=<words>     the best pages for some words, with a line of each
//   POST /library/show {q? | ids?}     lights those books up in the space for Milk (an empty q clears it)
// `show` is filled for /library/show (the pages, with their scores); null leaves it unset.
std::optional<AgentReply> library_handle(const Library& lib, const AgentRequest& req,
                                         std::vector<std::pair<int, float>>* show = nullptr,
                                         bool* show_asked = nullptr);

// Markdown made plain for a book's pages: headings as their words (marked, see below), [[link|text]] as text,
// **bold**, `code` and the like unwrapped. A line that was a heading starts with "\x01"; a table's row is its cells
// joined by "\x1f", starting "\x02" for the head row, "\x03" for the rest.
std::string library_plain(const std::string& markdown);

}  // namespace fi
