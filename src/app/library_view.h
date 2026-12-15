// The Library in the mind space (src/core/library.h): bookcases round the globe's empty centre, a book per page of
// every wing of E:\Library, the pile's notes as papers on the reading table. Read on a thread and read again
// whenever the folder changes (the Switchboard and agents write it), so the frame never waits on the disk.
//
//   point at a book      its card: title, who wrote it, when, how long untouched
//   click a book         it opens: two facing pages; click the right page (or wheel, Right, PgDn) to turn on,
//                        the left page (Left, PgUp) back, Esc to close
//   right-click a book   read, open it in Notepad, show it in Explorer, go to a page it links to or that links to it
//   Ctrl+F or F3         find: the books that match glow and lean out of their shelves (Esc lets them settle)
//   L                    stand in the Library
//
// Agents: GET /library, /library/book?id=, /library/search?q=, POST /library/show {q | ids}, and
// POST /library/open {id, spread?} to open a book in front of Milk ({} closes it).
#pragma once
#include "app/cards.h"
#include "core/library.h"
#include "core/room.h"
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace fi {

class LibraryView {
 public:
  std::function<void(const std::string&)> log;
  ~LibraryView();

  // Finds the Library (FI_LIBRARY, else <data_dir>\library_root.txt, else E:\Library, else the Switchboard's own
  // knowledge folder) and starts reading it.
  void start(const std::wstring& data_dir);
  std::wstring root() const { return root_; }
  // On the main thread: takes a newly read Library if one is waiting. True if what's shown changed.
  bool poll();
  bool ready() const { return ready_; }
  const Library& lib() const { return lib_; }
  const LibraryLayout& layout() const { return lay_; }

  // What's drawn: the cases and books, made again only when something about them changed.
  const Scene& scene();
  int version() const { return version_; }  // goes up whenever scene() would change
  int pick(const Ray& ray, float* t) const;
  void hover(int page);
  int hovered() const { return hovered_; }

  // Books found by a search (theirs or an agent's): they glow until cleared.
  void find(const std::string& words);
  void show(const std::vector<std::pair<int, float>>& hits, const std::string& what);
  void clear_found();
  bool has_found() const { return !found_.empty(); }

  // The names over the cases, the card of the book pointed at, what was found; and the open book, in front of you.
  void labels(Cards& cards, const Camera& cam, float aspect, std::vector<Panel>& out,
              std::vector<ID3D11ShaderResourceView*>& pics, std::vector<bool>& on_top);

  // Reading.
  void open(int page, const std::string& who = "");  // who: an agent that asked
  void close();
  bool reading() const { return reading_ >= 0; }
  void turn(int by);           // spreads forward (or back)
  void click_page(bool right)  { turn(right ? 1 : -1); }
  void reader_menu(HWND hwnd);
  void book_menu(HWND hwnd, int page);
  bool among_shelves(Vec3 p) const;     // inside the ring of cases (to walk slower there)

  std::optional<AgentReply> handle(const AgentRequest& req);

 private:
  void loader();
  void rebuild_glow();
  void paginate(Cards& cards);
  ID3D11ShaderResourceView* spread(Cards& cards);

  std::wstring root_;
  std::thread thread_;
  std::atomic<bool> stop_{false};
  std::mutex mu_;
  std::unique_ptr<Library> incoming_;  // read by the loader, waiting for poll()
  std::string incoming_said_;          // ... and what to log about it

  Library lib_;
  LibraryLayout lay_;
  bool ready_ = false;
  Scene scene_;
  int version_ = 0, built_ = -1;
  int hovered_ = -1, chosen_ = -1;
  std::vector<std::pair<int, float>> found_;
  std::string found_what_;
  std::vector<float> glow_;

  // the open book
  int reading_ = -1;
  std::string reading_id_;  // kept across a reload
  struct Block {
    std::wstring text;
    int kind = 0;  // 0 text, 1 heading, 2 code, 3 the title, 4 a line under it, 5 a table's head row, 6 a table
                   // row, 7 a record's first line (a table too long for a grid), 9 the next page
    int h = 0;
    int table = -1;  // a row's table
    std::vector<std::wstring> cells;
  };
  struct Table {
    std::vector<int> cols;  // each column's width (pixels)
    int head = -1;          // its head row's block, repeated at the top of a page it runs onto
  };
  std::vector<Block> blocks_;
  std::vector<Table> tables_;
  std::vector<std::vector<std::pair<int, int>>> pages_;  // each page: (block, y)
  int spread_ = 0, drawn_spread_ = -1;
  bool paginated_ = false;
  winrt::com_ptr<ID3D11Texture2D> tex_;
  winrt::com_ptr<ID3D11ShaderResourceView> srv_;
};

}  // namespace fi
