// The spawn menu's tiles, layout and hits (see spawn.h).
#include "core/spawn.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <sstream>

namespace fi {
namespace {

std::string lower(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}

}  // namespace

bool matches(const SpawnTile& t, const std::string& search) {
  std::string hay = lower(t.label + " " + t.detail + " " + t.category);
  std::istringstream words(lower(search));
  std::string w;
  while (words >> w)
    if (hay.find(w) == std::string::npos) return false;
  return true;
}

void SpawnMenu::set(const std::vector<SpawnTile>& tiles) {
  std::string was = category >= 0 && category < (int)categories.size() ? categories[category] : "";
  categories.clear();
  for (auto& t : tiles)
    if (std::find(categories.begin(), categories.end(), t.category) == categories.end()) categories.push_back(t.category);
  auto it = std::find(categories.begin(), categories.end(), was);
  category = it == categories.end() ? 0 : int(it - categories.begin());
  scroll = std::clamp(scroll, 0, max_scroll(shown(tiles).size()));
}

std::vector<int> SpawnMenu::shown(const std::vector<SpawnTile>& tiles) const {
  std::vector<int> out;
  bool searching = search.find_first_not_of(' ') != std::string::npos;
  for (int i = 0; i < (int)tiles.size(); ++i) {
    if (searching ? matches(tiles[i], search)
                  : category < (int)categories.size() && tiles[i].category == categories[category])
      out.push_back(i);
  }
  return out;
}

int SpawnMenu::columns() const { return (kW - kSide - 2 * kPad + kGap) / (kTileW + kGap); }
int SpawnMenu::rows() const { return (kH - kTop - kPad + kGap) / (kTileH + kGap); }

int SpawnMenu::max_scroll(size_t n) const {
  int all_rows = int((n + columns() - 1) / columns());
  return std::max(0, all_rows - rows());
}

void SpawnMenu::wheel(int steps, size_t n) { scroll = std::clamp(scroll - steps, 0, max_scroll(n)); }

void SpawnMenu::type(char c) {
  if (c == '\b') {
    if (!search.empty()) search.pop_back();
  } else if (c >= 32 && c < 127 && search.size() < 40) {
    search += c;
  }
  scroll = 0;
}

void SpawnMenu::pick_category(int i) {
  if (i < 0 || i >= (int)categories.size()) return;
  category = i;
  search.clear();
  scroll = 0;
}

SpawnMenu::Rect SpawnMenu::category_rect(int i) const {
  // As many as there are, down to the hint at the bottom: closer together when there are a lot.
  int n = std::max<int>(1, int(categories.size())), room = kH - kHint - kTop;
  int step = std::min(kCatH + 6, room / n);
  return {kPad, kTop + i * step, kSide - 2 * kPad, std::max(20, step - 4)};
}

SpawnMenu::Rect SpawnMenu::tile_rect(int slot) const {
  int c = slot % columns(), r = slot / columns();
  return {kSide + kPad + c * (kTileW + kGap), kTop + r * (kTileH + kGap), kTileW, kTileH};
}

SpawnMenu::Rect SpawnMenu::close_rect() const { return {kW - kPad - 56, kPad, 56, 56}; }
SpawnMenu::Rect SpawnMenu::search_rect() const { return {kSide + kPad, kPad + 4, 520, 52}; }
SpawnMenu::Rect SpawnMenu::up_rect() const { return {kW - kPad - 56 - 2 * 64, kPad, 56, 56}; }
SpawnMenu::Rect SpawnMenu::down_rect() const { return {kW - kPad - 56 - 64, kPad, 56, 56}; }

SpawnMenu::Hit SpawnMenu::hit(float u, float v, const std::vector<SpawnTile>& tiles) const {
  float px = u * kW, py = v * kH;
  Hit h;
  if (close_rect().has(px, py)) return h.kind = Hit::Close, h;
  if (up_rect().has(px, py)) return h.kind = Hit::Up, h;
  if (down_rect().has(px, py)) return h.kind = Hit::Down, h;
  for (int i = 0; i < (int)categories.size(); ++i)
    if (category_rect(i).has(px, py)) return h.kind = Hit::Category, h.index = i, h;
  auto list = shown(tiles);
  int first = scroll * columns();
  for (int slot = 0; slot < rows() * columns() && first + slot < (int)list.size(); ++slot)
    if (tile_rect(slot).has(px, py)) return h.kind = Hit::Tile, h.index = list[first + slot], h;
  return h;
}

Panel spawn_panel(const Camera& cam, float view_aspect) {
  Vec3 fwd, right, up;
  cam.basis(fwd, right, up);
  const float d = 0.8f;  // near enough that nothing stands between
  float tan_y = std::tan(cam.fov_y / 2), tan_x = tan_y * view_aspect;
  float aspect = float(SpawnMenu::kH) / float(SpawnMenu::kW);
  float width = std::min(2 * d * tan_x * 0.86f, 2 * d * tan_y * 0.86f / aspect);
  Panel p;
  p.aspect = aspect;
  p.width = width;
  p.exe = "spawn menu";
  p.set_pose(cam.pos + fwd * d, fwd * -1.0f, fwd);
  return p;
}

}  // namespace fi
