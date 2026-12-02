// The spawn menu: everything you can bring into the room, as tiles in categories (your windows, the TV, the boards,
// the shops, programs, the room's own settings), with a search across them all. Click a tile: the thing comes to
// your hand to be put down where you like.
//
// This is the part with no platform in it: the tiles, the layout of the menu's picture in pixels, and what a point
// on it is. Drawing it and what each tile does are src/app/spawn_view.h and main.cpp.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "core/room.h"

namespace fi {

struct SpawnTile {
  std::string category;  // "Windows", "Things", "Programs", "Room", ...
  std::string label;     // big, on the tile
  std::string detail;    // small, under it (an exe, a path, what it does)
  std::string glyph;     // one or two letters drawn when there's no icon
  std::string icon;      // where its icon comes from: an exe or file path, "hwnd:<n>" for a window's own; or empty
  uint32_t rgb = 0x8a6cff;  // the tile's colour
  bool on = false;          // a setting that's chosen now (drawn ticked)
};

struct SpawnMenu {
  // The menu's picture, in pixels.
  static constexpr int kW = 1280, kH = 800;
  static constexpr int kSide = 240, kTop = 92, kPad = 18, kTileW = 186, kTileH = 158, kGap = 14, kCatH = 46,
                       kHint = 124;  // the hint at the side's foot

  struct Rect {
    int x = 0, y = 0, w = 0, h = 0;
    bool has(float px, float py) const { return px >= x && py >= y && px < x + w && py < y + h; }
  };
  struct Hit {
    enum Kind { None, Category, Tile, Close, Up, Down } kind = None;
    int index = -1;  // Category: its index; Tile: the tile's index in the list given
  };

  std::vector<std::string> categories;  // in the order the tiles first name them
  int category = 0;
  std::string search;  // typed: tiles from every category whose words match
  int scroll = 0;      // rows scrolled down

  // The tiles changed (or the menu opened): the categories found again, the one you were on kept.
  void set(const std::vector<SpawnTile>& tiles);
  // The tiles shown, in order: the category's, or the search's.
  std::vector<int> shown(const std::vector<SpawnTile>& tiles) const;
  int columns() const;
  int rows() const;  // whole rows that fit
  int max_scroll(size_t shown_count) const;
  void wheel(int steps, size_t shown_count);  // positive scrolls up
  void type(char c);                          // a letter of the search; '\b' takes one off
  void pick_category(int i);

  Rect category_rect(int i) const;
  Rect tile_rect(int slot) const;  // slot 0 is the top left one on screen
  Rect close_rect() const;
  Rect search_rect() const;
  Rect up_rect() const;
  Rect down_rect() const;
  // (u, v) across and down the picture, 0..1.
  Hit hit(float u, float v, const std::vector<SpawnTile>& tiles) const;
};

bool matches(const SpawnTile& t, const std::string& search);  // every word of the search in its label, detail or category

// Where the menu hangs: in front of your eyes, filling most of your view, facing you.
Panel spawn_panel(const Camera& cam, float view_aspect);

}  // namespace fi
