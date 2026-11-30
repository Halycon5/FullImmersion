// The surroundings: static, textured geometry round the panels, made from code (no model files), and the lights
// in it. The first is a City 8 apartment, after Milk's RP_City8 textures (assets/city8, kept out of git).
#pragma once
#include "core/vec.h"
#include <cstdint>
#include <string>
#include <vector>

namespace fi {

struct SceneVertex {
  float px, py, pz;
  float nx, ny, nz;
  float u, v;
};

enum class Shade {
  Lit,       // lit by the scene's lights
  Glow,      // shines by itself (screens, the city at night), alpha-blended
  Add,       // shines by itself and adds (neon on black): black is nothing
};

struct SceneBatch {  // one texture's triangles
  std::string texture;  // a file name in the scene's asset folder
  Shade shade = Shade::Lit;
  float tint[3] = {1, 1, 1};
  float strength = 1;  // for Glow and Add: how bright
  uint32_t first = 0, count = 0;  // indices
  std::string material;  // what it's made of (a map's own material name), for footsteps; may be empty
};

struct SceneLight {
  Vec3 pos;
  float rgb[3] = {1, 1, 1};
  float radius = 4;  // where it has faded to nothing
};

struct Scene {
  std::vector<SceneVertex> vertices;
  std::vector<uint32_t> indices;
  std::vector<SceneBatch> batches;
  std::vector<SceneLight> lights;
  float ambient[3] = {0.06f, 0.06f, 0.08f};  // from above (the sky's light)
  float ground[3] = {0.03f, 0.025f, 0.02f};  // from below (light bounced off the ground)
  Vec3 sun_dir{0, 1, 0};                     // toward the moon or sun
  float sun[3] = {0, 0, 0};
  float fog[3] = {0.16f, 0.075f, 0.035f};    // the haze far things fade into
  float fog_density = 0;                     // per metre; 0: none
  // Where you can walk: the floor's rectangle (x, z), kept a little in from the walls.
  float walk_min_x = 0, walk_max_x = 0, walk_min_z = 0, walk_max_z = 0;
  float floor_y = -1.2f;
  bool sky = true;  // the sky shows (through a window)

  // A flat rectangle: from `corner`, along `along_u` and `along_v` (the texture's right and down). The front is
  // the side the normal (u x v reversed: right-handed, facing you when u goes right and v goes down) points to.
  // `repeat_u/v`: how many times the texture repeats across it.
  void quad(const std::string& tex, Vec3 corner, Vec3 along_u, Vec3 along_v, float repeat_u = 1, float repeat_v = 1,
            Shade shade = Shade::Lit, float strength = 1);
  // The same, for a texture stored a quarter turn clockwise (a wide sign kept tall): its top runs down your left.
  void quad_turned(const std::string& tex, Vec3 corner, Vec3 along_u, Vec3 along_v, Shade shade = Shade::Lit,
                   float strength = 1);
  // A box from `lo` to `hi`, its outsides textured (each face repeats once per `metres_per_repeat`).
  void box(const std::string& tex, Vec3 lo, Vec3 hi, float metres_per_repeat = 1, Shade shade = Shade::Lit,
           float strength = 1);
  void light(Vec3 pos, float r, float g, float b, float radius);
  bool can_stand(float x, float z) const;  // inside the walkable rectangle
  void clamp_to_floor(Vec3& pos) const;    // x and z into the walkable rectangle
  size_t triangles() const { return indices.size() / 3; }
};

// The City 8 apartment round you: you stand at its middle, floor `floor_y` below your eyes. A wide window ahead
// looks out on the city at night, a high floor up; neon, posters and a wall of monitors round the other walls.
Scene make_city8_apartment(float floor_y);

}  // namespace fi
