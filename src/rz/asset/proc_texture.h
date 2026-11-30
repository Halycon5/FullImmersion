// RZ Engine: procedural textures (Milk, 2026-10-20: "shading, with dithering effects and procedural texture
// capabilities"; her List, the World agent's: "Procedural texture creation suite (i'm bad at texturing. i'd like to be
// able to texture items without having to manually make UVs and custom textures every time. With a suite like this,
// it'd be perfectly easy to create textures that fit the aesthetic we have going.)"). A texture is a small recipe in a
// text file (textures\<name>.txt) instead of a picture: a base colour, then layers of patterns (noise, blotches, cells,
// cracks, bricks, tiles, planks, grain, speckles, streaks, blades of grass, rivets, hazard bands, weave...), each
// darkening, lightening or tinting the colour where it's strong. Baked when the game starts, small (64 pixels across ✎)
// and drawn with square, unblended texels: the retro look's chunky textures. Every pattern wraps, so a texture tiles
// without a seam. Anything can wear one without UVs: it's laid on along each face's nearest axis, in the thing's own
// space (render/texture_bank.h, shaders/proc_texture.glsl; docs/wiki/textures.md).
//
//   # textures\concrete.txt
//   size 64              pixels across (8 .. 256, a power of two)
//   metres 4             how much of a surface one repeat covers (here, 16 texels a metre)
//   base 0.46 0.47 0.49  linear RGB (or a palette colour: base @concrete)
//   seed 3               (optional) another roll of the dice
//   noise 4 3    darken 0.18          a pattern and its numbers, then what it does and how much
//   patches 3 0.35  tint 0.5 0.33 0.30 0.27
//   cracks 5 1   darken 0.35
//   spots 12 0.05  tint 0.6 @rust     (a palette colour: textures\palette.txt's)
//
// Patterns (each 0..1 at a texel; their numbers, defaults and ranges: texture_patterns()): noise <scale> [octaves],
// patches <scale> <coverage>, cells <count>, cracks <count> [width], bricks <rows> [mortar], brickshade <rows>,
// tiles <count> [grout], tileshade <count>, planks <count> [gap], plankshade <count>, grain <count> [wobble],
// speckle <density>, streaks <count> [length], blades <density> [height], scratches <count>, vertical (0 at the top, 1
// at the bottom), checker <count> (every other tile, as a chessboard's), stripes <count> (every other stripe, upright),
// dots <count> [size] (rivets), diagonal <count> [width] (hazard bands), weave <count>, spots <count> [size] (rust,
// stains), edges <width> (a frame round each repeat), waves <count> [sharpness] (corrugation), diamonds <count>
// (checker plate), rings <count> [wobble] (end grain).
// What a pattern does: darken <a>, lighten <a>, tint <a> <r> <g> <b> (or tint <a> @<colour>).
//
// Layered, and more than colour (Locus's P1, S6, World's W7: "a recipe stacks materials, each a base and its patterns,
// blended by a mask the recipe makes (noise, patches, a height band, an edge-wear band) ... The bank bakes more than
// colour: a normal (from the patterns' heights), a roughness, an emissive band"; lit by Shading's Sh2):
//   base @steel metal 1 rough 0.45    what it's made of: rough (0 a mirror, 1 matte), metal, glow, porous (0 to 1 each)
//   tiles 2 1    darken 0.45 sink 0.4 a pattern shapes it too: raise or sink, rough or smooth, metal, glow, porous (-1..1)
//   material @rust rough 1 porous 0.9 another material over what's before it, its own colour and stuff (raise: its coat
//   mask patches 3 0.35               stands up off what it's over), its patterns after it, shown where its masks say: a
//   mask not height cut 0.45          pattern; height (the height so far: 0.5 the face) or wear <width> (an edge-wear
//   noise 8 2    darken 0.2           band where it steps); cut <level> makes one sharp, not turns it over; they multiply
// A recipe with none of these bakes as it did, its surface flat (bake_texture_maps).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "../core/math.h"

namespace rz {

// What a surface is made of (W7: its stuff, the surface maps' second layer): how rough (0 a mirror, 1 matte), how metal,
// how much it glows (in its own colour), how porous (0 sealed, 1 soaking up grime and wet), each 0 to 1; and a material
// over others, how far its coat stands up off them (in the height's units, -1 to 1)
struct TexStuff {
    float rough = 1, metal = 0, glow = 0, porous = 0.5f;  // ✎ porous
    float raise = 0;
};
enum class TexLine : uint8_t { Pattern, Material, Mask };

// A recipe's line: a pattern and what it does (else a material starting, or a mask on the one started last)
struct TexLayer {
    std::string pattern;  // (a mask's: a pattern's name, or height, or wear)
    std::vector<float> args;
    std::string effect;  // darken, lighten, tint
    float amount = 0;
    Vec3 color{0, 0, 0};     // (a tint's; a material's own colour)
    std::string color_name;  // (a tint written as a palette colour: its name, so it's written back so)
    // what it does to the surface where it's strong, each -1 to 1 (0: nothing): raises it (below 0, sinks it), roughens
    // (smooths), makes it metal, glow, porous (below 0, less so)
    float raise = 0, rough = 0, metal = 0, glow = 0, porous = 0;
    TexLine kind = TexLine::Pattern;
    TexStuff stuff;        // (a material's)
    float cut = -1;        // (a mask's: made sharp at this level, 0 to 1; below 0, as it is)
    bool invert = false;   // (a mask's: turned over)
};

struct TextureRecipe {
    std::string name;
    std::string says;  // (its first comment, its lines joined: what it is)
    int size = 64;
    float metres = 4.0f;
    Vec3 base{0.5f, 0.5f, 0.5f};
    std::string base_name;  // (a palette colour's name, if it was written as one)
    TexStuff stuff;         // (what its base is made of: its `base` line's words after the colour)
    uint32_t seed = 0;
    std::vector<TexLayer> layers;
};

// ---- the patterns, described: each one's numbers (their names, what they are if left out, how far they go) and what it
// makes, for the recipes' reader and the texture workshop's sliders alike
struct TexArg {
    const char* name;
    float fallback, lo, hi;
    bool whole;  // (a count: whole numbers)
};
struct TexPattern {
    const char* name;
    const char* says;
    int argc;
    TexArg args[3];
};
const std::vector<TexPattern>& texture_patterns();
const TexPattern* texture_pattern(const std::string& name);  // (null: none by that name)
// A mask's sources besides the patterns (W7): height (the height so far) and wear <width> (an edge-wear band), described
// as the patterns are; texture_mask_source: a pattern's, or one of these (null: neither)
const std::vector<TexPattern>& texture_mask_sources();
const TexPattern* texture_mask_source(const std::string& name);

// ---- the palette: the game's colours by name (textures\palette.txt, `<name> <r> <g> <b>` a line, linear), written
// `@<name>` in a recipe where a colour's three numbers would go, so a texture's colours are the game's
struct TexColor {
    std::string name;
    Vec3 color;
};
using TexturePalette = std::vector<TexColor>;
bool parse_texture_palette(const std::string& text, TexturePalette* out, std::string* err);
bool read_texture_palette(const std::string& path, TexturePalette* out, std::string* err);
const TexColor* palette_color(const TexturePalette& p, const std::string& name);  // (null: none)

// The recipes in a folder (its .txt files but palette.txt), sorted by name: the order the bank bakes them in.
std::vector<std::string> texture_files(const std::string& folder);

// Read a recipe's text (`name` names it; `palette` for its @colours, if it has any); false with a reason in `err` on a
// mistake (the line it's on).
bool parse_texture_recipe(const std::string& text, const std::string& name, TextureRecipe* out, std::string* err,
                          const TexturePalette* palette = nullptr);
bool read_texture_recipe(const std::string& path, TextureRecipe* out, std::string* err, const TexturePalette* palette = nullptr);
// A recipe as its text again (what it says first, its palette colours by name): what parse_texture_recipe reads back the
// same. The workshop saves with it.
std::string write_texture_recipe(const TextureRecipe& r);
// ---- What a thing wears: one of the bank's textures (render/texture_bank.h), laid on without UVs along each face's
// nearest axis in the thing's own space (shaders/proc_texture.glsl): BoxDraw::wear (render/prop_renderer.h),
// SkinnedModel::Material::wear (render/skin_renderer.h). TextureBank::wear makes one by the texture's name.
struct TexWear {
    int layer = -1;           // the bank's layer (-1: none)
    float per_metre = 0.25f;  // repeats per metre
    float amount = 1;         // how much of it shows, 0..1
    bool own_colour = false;  // its pattern over the thing's own colour (else the texture's own colour)
    Vec3 tint{1, 1, 1};       // what the texture's multiplied by (own colour: 1 over its base colour, so its base comes
                              // out as the thing's colour, its pattern's lights and darks over it)
};
// ... recipe `r`'s, at the bank's `layer`: laid on `scale` times bigger than its own metres; `own_colour`: its pattern
// over the thing's own colour; `amount`: how much of it shows
TexWear texture_wear(const TextureRecipe& r, int layer, float scale = 1, bool own_colour = false, float amount = 1);

// The texture: size x size RGBA8 texels, gamma-encoded (sRGB-ish, 2.2) like the frame, row by row from the top.
std::vector<uint8_t> bake_texture(const TextureRecipe& r);
// ---- W7: everything a recipe bakes (asset/proc_texture_maps.cpp): its colour (bake_texture's) and its surface, two more
// pictures (the bank's shape and stuff arrays, render/texture_bank.h), RGBA8, linear, laid out as the colour:
//   shape: R, G the surface's normal along u and v (the texture's x, and its y going down: proc_uv's), the face's own
//          normal being its third (rebuilt: sqrt(1 - x² - y²)), each stored 128 + 127·x (128 flat); B its height (128 the
//          face; from 0 to 255, kTexRelief texels' width deep, whatever the texture's size); A how open (255 open, 0 a
//          deep crevice)
//   stuff: R roughness, G metal, B glow, A porosity (TexStuff's, 0 to 255)
// A recipe with no material, mask or surface lines and its base's stuff as TexStuff's (texture_has_surface false) bakes
// them flat: kFlatShape, and its stuff everywhere.
struct TexMaps {
    std::vector<uint8_t> colour, shape, stuff;
};
TexMaps bake_texture_maps(const TextureRecipe& r);
bool texture_has_surface(const TextureRecipe& r);
constexpr float kTexRelief = 2.0f;  // (texels' width from the height's 0 to its 1 ✎: a raise of 0.5 stands a texel out)
constexpr uint8_t kFlatShape[4] = {128, 128, 128, 255};
constexpr uint8_t kFlatStuff[4] = {255, 0, 0, 128};  // (TexStuff's own)
// One pattern on its own (0..1 per texel, size x size): for the tests, and for seeing what a pattern makes.
std::vector<float> bake_pattern(const TexLayer& layer, int size, uint32_t seed);
// Tileable value noise on [0, period) (wrapping), 0..1: lattice `period` cells across.
float tile_noise(float x, float y, int period, uint32_t seed);

}  // namespace rz
