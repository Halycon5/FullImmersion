// A sophont: RZ Engine's body (src/rz, vendored), wearing a look and moving as RZ moves it. Its model is read with only
// the pieces the look wears; each frame RZ's BodyAnimator poses it from how it moves (feet planted where they land, the
// gait, the lean, the head after the look, idle glances and fidgets), its springy bones (hair, ears, tails) swing, and it
// is skinned on the CPU into plain scene vertices the renderer draws like the room. One for you; the task NPCs make
// their own. No platform, no GPU.
#pragma once
#include "core/scene.h"
#include "core/vec.h"
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace fi {

// What it wears: an RZ avatar folder (one with an avatar.txt: RZ Engine's avatars\rzcore) and which option of each of
// its choices ("Ears" -> 3), as RZ keeps them in rz-settings.txt.
struct SophontLook {
  std::string avatar_dir;  // ending in a slash
  std::vector<std::pair<std::string, int>> choices;  // none: a look rolled as RZ rolls a new player's
  std::string model = "rzcore";  // which of RZ's avatars (its settings' `model` line): a folder in its avatars folder
  float height = 1.75f;    // metres
  uint32_t eye_colour = 0xF2F4FF;  // 0xRRGGBB, the eyes' glow
  // A colour choice's own colour ("Plate colour" -> 0xRRGGBB, as picked on screen), over whichever of its options
  // is worn: any colour at all, not only the avatar's presets.
  std::vector<std::pair<std::string, uint32_t>> tints;
  uint32_t tint(const std::string& choice) const;  // its own colour, or kNoTint
  void set_tint(const std::string& choice, uint32_t rgb);  // kNoTint takes it away
  static constexpr uint32_t kNoTint = 0xFFFFFFFFu;
};
// A look from a file in RZ's settings' words (its `model`, `height`, `choice` and `eyes` lines, and FullImmersion's
// `tint RRGGBB <choice>`); false if it can't be read. Leaves avatar_dir alone.
bool read_rz_look(const std::string& settings_path, SophontLook* out);
// ... and the other way: those lines, kept with anything else the file has. False if it can't write.
bool write_rz_look(const std::string& settings_path, const SophontLook& look);

// How it's moving this frame. FullImmersion's axes and yaw: metres, y up, yaw as the camera's (0 looks down -z,
// + turns right).
struct SophontMotion {
  Vec3 feet;              // on the floor, between them
  float yaw = 0;          // the way the body faces
  Vec3 vel;               // m/s (world)
  float look_yaw = 0;     // where the eyes look, from the body's facing (radians, + to the right)
  float look_pitch = 0;   // + up
  float run = 0;          // 0 a walk .. 1 a run (how it looks)
  bool on_ground = true;
  bool ducked = false;
  bool alert = false;     // at the ready, not at ease
  bool first_person = false;  // seen out of: its head (and all on it) shrunk away
  float dt = 0;
  // the floor's height under (x, z) near y (what the feet stand on); none: flat at feet.y
  std::function<float(float x, float z, float y)> ground;
};

// Its triangles, by what they're made of: one flat colour each (linear), glass seen through, eyes glowing.
struct SophontBatch {
  uint32_t first = 0, count = 0;  // into indices()
  float rgba[4] = {1, 1, 1, 1};
  bool glow = false;
  std::string material;
  // The look's pattern on it, if it wears one (RZ's `pattern` choices: textures/<name>.txt, baked): size x size RGBA8,
  // sRGB-encoded, rows from the top, wrapping, meant drawn with square unblended texels. Its vertices' uv already lay it
  // on as RZ does (along each triangle's nearest axis at rest, its repeats per metre), and rgba is what it's multiplied
  // by: the material's colour over the texture's base (its pattern's lights and darks over that colour), or white when
  // it's painted on in its own.
  std::string texture;  // its recipe's name ("body-camo"); empty: none, and the uvs are the model's own
  std::vector<uint8_t> pattern;
  int pattern_size = 0;
  // Else the model's own picture for it (an avatar made with textures: a PNG or JPEG's bytes from inside the model,
  // or a file), on the model's own uvs, times rgba. Neither: plain rgba.
  std::vector<uint8_t> image;
  std::string image_file;
};

class Sophont {
 public:
  Sophont();
  ~Sophont();
  Sophont(Sophont&&) noexcept;
  Sophont& operator=(Sophont&&) noexcept;

  // Reads the avatar and its model for the look (a few seconds for the RZ core: its plates are cut as it's read).
  // A look with no choices gets a new one rolled from `seed`, written back into `look`.
  bool load(SophontLook& look, std::string& err, uint32_t seed = 0x5eed);
  bool loaded() const;

  // Poses, swings and skins it.
  void update(const SophontMotion& m);
  // Seen out of: moved so its eyes are at `eye` (never up), a little back as you look down, so your own body is
  // under you and not in your face. After update(), before vertices().
  void see_from(Vec3 eye, float pitch);

  const std::vector<SceneVertex>& vertices();  // skinned (after update), as indices() index them
  const std::vector<uint32_t>& indices() const;
  const std::vector<SophontBatch>& batches() const;
  size_t vertex_count() const;

  // Feet that came down in the last update (0, 1, rarely 2): a footstep each; `soft` those that were shuffles.
  int footsteps(int* soft = nullptr) const;
  // Where its eyes are now (world), and a humanoid bone's ("hips", "head", "rightHand": VRM's names); feet if none.
  Vec3 eye() const;
  Vec3 bone_at(const std::string& human) const;

  // Its choices (for a customise screen): each one's name and its options' labels, and which is worn.
  struct Choice {
    std::string name;
    std::vector<std::string> options;
    int worn = 0;
    bool colour = false;  // a colour choice (its options presets; a look's tint can be any colour instead)
    std::string group;    // the page it's on, as the avatar groups them ("Head", "Torso"...; "" none)
  };
  std::vector<Choice> choices() const;

  struct Impl;

 private:
  std::unique_ptr<Impl> d_;
};

}  // namespace fi
