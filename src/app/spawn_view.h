// FullImmersion: the spawn menu's picture, drawn with GDI into a texture: categories down the side, a search
// box, and a grid of tiles with each thing's own icon (a window's, a program's) or its letters.
#pragma once
#include <d3d11.h>
#include <winrt/base.h>

#include <map>
#include <string>
#include <vector>

#include "core/spawn.h"

namespace fi {

class SpawnView {
 public:
  explicit SpawnView(ID3D11Device* device) : device_(device) {}
  ~SpawnView();
  // The menu as it stands, with `hover` (a hit on it) lit. Drawn again only when something in it changed.
  ID3D11ShaderResourceView* picture(const SpawnMenu& menu, const std::vector<SpawnTile>& tiles,
                                    const SpawnMenu::Hit& hover);
  void forget_icons();  // the menu closed: windows' icons may be stale next time
  const std::vector<uint32_t>& pixels() const { return pixels_; }  // the picture last drawn, BGRA (for a PNG)

 private:
  HICON icon_of(const std::string& source);
  ID3D11Device* device_;
  winrt::com_ptr<ID3D11Texture2D> tex_;
  winrt::com_ptr<ID3D11ShaderResourceView> srv_;
  std::vector<uint32_t> pixels_;
  std::string drawn_;  // what the picture shows now, as a key
  std::map<std::string, HICON> icons_;  // null: looked for, none
  std::vector<HICON> owned_;            // icons we made (and destroy); a window's own are its
};

}  // namespace fi
