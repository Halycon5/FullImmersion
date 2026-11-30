#include "core/scene.h"
#include <algorithm>
#include <cmath>

namespace fi {

namespace {
Vec3 cross3(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
}  // namespace

void Scene::quad_turned(const std::string& tex, Vec3 c, Vec3 au, Vec3 av, Shade shade, float strength) {
  quad(tex, c, au, av, 1, 1, shade, strength);
  // Corners top-left, top-right, bottom-right, bottom-left take the texture's top-right, bottom-right,
  // bottom-left, top-left.
  const float uv[4][2] = {{1, 0}, {1, 1}, {0, 1}, {0, 0}};
  for (int i = 0; i < 4; ++i) {
    auto& v = vertices[vertices.size() - 4 + i];
    v.u = uv[i][0], v.v = uv[i][1];
  }
}

void Scene::quad(const std::string& tex, Vec3 c, Vec3 au, Vec3 av, float ru, float rv, Shade shade, float strength) {
  // Same texture and shading as the last batch: add to it.
  if (batches.empty() || batches.back().texture != tex || batches.back().shade != shade ||
      batches.back().strength != strength) {
    SceneBatch b;
    b.texture = tex;
    b.shade = shade;
    b.strength = strength;
    b.first = uint32_t(indices.size());
    batches.push_back(b);
  }
  Vec3 n = normalize(cross3(av, au));  // u right, v down: the front faces you
  uint32_t base = uint32_t(vertices.size());
  Vec3 p[4] = {c, c + au, c + au + av, c + av};
  float uv[4][2] = {{0, 0}, {ru, 0}, {ru, rv}, {0, rv}};
  for (int i = 0; i < 4; ++i) vertices.push_back({p[i].x, p[i].y, p[i].z, n.x, n.y, n.z, uv[i][0], uv[i][1]});
  for (uint32_t i : {0u, 1u, 2u, 0u, 2u, 3u}) indices.push_back(base + i);
  batches.back().count += 6;
}

void Scene::box(const std::string& tex, Vec3 lo, Vec3 hi, float m, Shade shade, float strength) {
  float dx = hi.x - lo.x, dy = hi.y - lo.y, dz = hi.z - lo.z;
  // Each face seen from outside: u to the right, v down.
  quad(tex, {lo.x, hi.y, hi.z}, {dx, 0, 0}, {0, -dy, 0}, dx / m, dy / m, shade, strength);   // +z
  quad(tex, {hi.x, hi.y, lo.z}, {-dx, 0, 0}, {0, -dy, 0}, dx / m, dy / m, shade, strength);  // -z
  quad(tex, {hi.x, hi.y, hi.z}, {0, 0, -dz}, {0, -dy, 0}, dz / m, dy / m, shade, strength);  // +x
  quad(tex, {lo.x, hi.y, lo.z}, {0, 0, dz}, {0, -dy, 0}, dz / m, dy / m, shade, strength);   // -x
  quad(tex, {lo.x, hi.y, lo.z}, {dx, 0, 0}, {0, 0, dz}, dx / m, dz / m, shade, strength);    // top
  quad(tex, {lo.x, lo.y, hi.z}, {dx, 0, 0}, {0, 0, -dz}, dx / m, dz / m, shade, strength);   // bottom
}

void Scene::light(Vec3 pos, float r, float g, float b, float radius) {
  SceneLight l;
  l.pos = pos;
  l.rgb[0] = r, l.rgb[1] = g, l.rgb[2] = b;
  l.radius = radius;
  lights.push_back(l);
}

bool Scene::can_stand(float x, float z) const {
  return x >= walk_min_x && x <= walk_max_x && z >= walk_min_z && z <= walk_max_z;
}

void Scene::clamp_to_floor(Vec3& p) const {
  if (walk_max_x <= walk_min_x) return;
  p.x = std::clamp(p.x, walk_min_x, walk_max_x);
  p.z = std::clamp(p.z, walk_min_z, walk_max_z);
}

Scene make_city8_apartment(float f) {
  Scene s;
  s.floor_y = f;
  const float W = 4.2f;            // half the width (x)
  const float front = -4.6f;       // the window wall (z)
  const float back = 3.4f;         // behind you
  const float H = 3.2f;            // floor to ceiling
  const float c = f + H;           // the ceiling's height
  const float sill = f + 0.75f, lintel = f + 2.85f, win = 3.4f;  // the window: its bottom, top, half width
  s.walk_min_x = -W + 0.45f, s.walk_max_x = W - 0.45f;
  s.walk_min_z = front + 0.5f, s.walk_max_z = back - 0.45f;

  // --- the city outside: far towers lit window by window, a long way down ---
  const float ground = f - 60;
  struct Tower { float x, z, w, d, top; const char* tex; };
  const Tower towers[] = {
      {-26, -40, 9, 9, f + 18, "customglasswindowblu.png"}, {-12, -55, 8, 10, f + 40, "customglasswindowora.png"},
      {2, -36, 7, 7, f + 8, "customglasswindowgre.png"},    {14, -48, 10, 9, f + 30, "customglasswindowblu.png"},
      {30, -38, 8, 8, f + 14, "customglasswindowora.png"},  {-40, -70, 12, 12, f + 55, "customglasswindowgre.png"},
      {44, -75, 12, 10, f + 60, "customglasswindowblu.png"}, {-4, -90, 14, 12, f + 80, "customglasswindowora.png"},
      {24, -100, 12, 12, f + 45, "customglasswindowgre.png"}, {-22, -24, 6, 6, f - 6, "customglasswindowora.png"},
      {18, -26, 6, 6, f - 10, "customglasswindowblu.png"},
  };
  for (auto& t : towers) {
    std::string tex = t.tex;
    // Two floors of windows per repeat (the textures are 2:1, about 6 m by 3 m).
    float h = t.top - ground, w = t.w, d = t.d;
    s.quad(tex, {t.x - w / 2, t.top, t.z + d / 2}, {w, 0, 0}, {0, -h, 0}, w / 6, h / 3, Shade::Glow, 0.9f);
    s.quad(tex, {t.x + w / 2, t.top, t.z + d / 2}, {0, 0, -d}, {0, -h, 0}, d / 6, h / 3, Shade::Glow, 0.7f);
    s.quad(tex, {t.x - w / 2, t.top, t.z - d / 2}, {0, 0, d}, {0, -h, 0}, d / 6, h / 3, Shade::Glow, 0.7f);
  }
  // A great sign hanging on the nearest tower, and the City 8 mark on another.
  s.quad("dystopiagreen.png", {-25.5f, f + 14, -35.4f}, {6, 0, 0}, {0, -6, 0}, 1, 1, Shade::Add, 1.6f);
  s.quad("bluehotel.png", {13.2f, f + 26, -43.4f}, {2.5f, 0, 0}, {0, -10, 0}, 1, 1, Shade::Add, 1.4f);
  s.quad("verticalsign.png", {29.0f, f + 12, -33.9f}, {2, 0, 0}, {0, -8, 0}, 1, 1, Shade::Add, 1.4f);

  // --- the room: walls, floor, ceiling (all facing in) ---
  // Floor: lab tiles, a metre each.
  s.quad("labfloor02.png", {-W, f, front}, {2 * W, 0, 0}, {0, 0, back - front}, 2 * W / 1.5f, (back - front) / 1.5f);
  // Ceiling: metal panels.
  s.quad("metalwall054a.png", {-W, c, back}, {2 * W, 0, 0}, {0, 0, front - back}, 2 * W / 2, (back - front) / 2);
  // Back wall (behind you, facing ahead).
  s.quad("plasterwall005a.png", {W, c, back}, {-2 * W, 0, 0}, {0, -H, 0}, 2 * W / 2.4f, H / 2.4f);
  // Left and right walls.
  s.quad("concretewall08.png", {-W, c, back}, {0, 0, front - back}, {0, -H, 0}, (back - front) / 2.4f, H / 2.4f);
  s.quad("customdarkwall.png", {W, c, front}, {0, 0, back - front}, {0, -H, 0}, (back - front) / 2.4f, H / 2.4f);
  // The window wall, round the opening: below the sill, above the lintel, and either side.
  s.quad("plasterwall005c.png", {-W, sill, front}, {2 * W, 0, 0}, {0, -(sill - f), 0}, 2 * W / 2.4f, (sill - f) / 2.4f);
  s.quad("plasterwall005c.png", {-W, c, front}, {2 * W, 0, 0}, {0, -(c - lintel), 0}, 2 * W / 2.4f, (c - lintel) / 2.4f);
  s.quad("plasterwall005c.png", {-W, lintel, front}, {W - win, 0, 0}, {0, -(lintel - sill), 0}, (W - win) / 2.4f, (lintel - sill) / 2.4f);
  s.quad("plasterwall005c.png", {win, lintel, front}, {W - win, 0, 0}, {0, -(lintel - sill), 0}, (W - win) / 2.4f, (lintel - sill) / 2.4f);
  // The window's frame: a sill, a lintel and mullions, dark metal.
  s.box("citadel_metaldoor_co.png", {-win, sill - 0.05f, front - 0.05f}, {win, sill, front + 0.22f}, 1);
  s.box("citadel_metaldoor_co.png", {-win, lintel, front - 0.05f}, {win, lintel + 0.06f, front + 0.08f}, 1);
  for (float x : {-win, -win / 3, win / 3, win - 0.07f})
    s.box("citadel_metaldoor_co.png", {x, sill, front - 0.04f}, {x + 0.07f, lintel, front + 0.04f}, 1);

  // --- the left wall (facing +x: its pictures run toward -z): posters, graffiti, the green neon ---
  const float lx = -W + 0.01f;
  s.quad("decal_c8graff005.png", {lx, f + 2.2f, 1.0f}, {0, 0, -2.6f}, {0, -2.2f, 0}, 1, 1, Shade::Glow, 0.35f);
  s.quad("c8poster1.png", {lx, f + 2.4f, -2.0f}, {0, 0, -2.0f}, {0, -1.0f, 0});
  s.quad("housingblocka.png", {lx, f + 2.1f, 2.0f}, {0, 0, -0.6f}, {0, -1.2f, 0});
  s.quad("housingblockb.png", {lx, f + 2.1f, 2.7f}, {0, 0, -0.6f}, {0, -1.2f, 0});
  s.quad("dystopiagreen.png", {lx + 0.01f, f + 2.95f, -2.9f}, {0, 0, -1.0f}, {0, -1.0f, 0}, 1, 1, Shade::Add, 1.8f);
  s.light({-W + 0.6f, f + 2.4f, -3.4f}, 0.25f, 1.0f, 0.45f, 5.0f);

  // --- the right wall: a bank of monitors, the console under it ---
  const float rx = W - 0.01f;
  const char* screens[] = {"vidscreen01a.png", "displaycommand.png", "district1display.png", "vidscreen02a.png",
                           "console-welcome.png", "matrix.png", "trains.png", "console-rations.png"};
  for (int i = 0; i < 8; ++i) {
    float z = -3.4f + float(i % 4) * 1.05f, y = f + 2.55f - float(i / 4) * 0.8f;
    s.box("citadel_metaldoor_co.png", {rx - 0.08f, y - 0.72f, z - 0.03f}, {rx, y + 0.03f, z + 1.01f}, 1);
    s.quad(screens[i], {rx - 0.09f, y, z}, {0, 0, 0.98f}, {0, -0.7f, 0}, 1, 1, Shade::Glow, 0.85f);
  }
  s.box("oar_launch_console_b.png", {W - 0.75f, f, -3.4f}, {W - 0.05f, f + 0.85f, 0.8f}, 1.2f);
  s.light({W - 1.0f, f + 1.8f, -1.4f}, 0.35f, 0.6f, 1.0f, 5.5f);

  // --- the back wall: the door, the blue neon, notices ---
  const float bz = back - 0.01f;
  s.quad("labdoor01_open.png", {1.6f, f + 2.3f, bz}, {-1.15f, 0, 0}, {0, -2.3f, 0});  // facing ahead: u runs to -x
  // Stored turned (the letters run down it): shown wide, as the sign is.
  s.quad_turned("dystopiablue.png", {0.15f, f + 2.95f, bz - 0.01f}, {-1.8f, 0, 0}, {0, -0.9f, 0}, Shade::Add, 1.8f);
  s.light({-0.75f, f + 2.0f, back - 0.6f}, 0.3f, 0.5f, 1.0f, 4.5f);
  s.quad("riot.png", {-1.6f, f + 2.1f, bz}, {-1.0f, 0, 0}, {0, -1.0f, 0});
  s.quad("thefuture.png", {-2.9f, f + 2.2f, bz}, {-1.1f, 0, 0}, {0, -1.1f, 0});
  s.quad("doveposter.png", {3.6f, f + 2.3f, bz}, {-0.7f, 0, 0}, {0, -1.4f, 0});

  // --- the ceiling: cable runs and a strip light over the middle ---
  s.quad("ceiling_cables.png", {-0.4f, c - 0.02f, back}, {0.8f, 0, 0}, {0, 0, front - back}, 1, (back - front) / 2.0f);
  s.box("metalwall054a.png", {-0.6f, c - 0.08f, -2.2f}, {0.6f, c - 0.02f, 1.2f}, 1);
  s.quad("white", {-0.5f, c - 0.081f, 1.1f}, {1.0f, 0, 0}, {0, 0, -3.2f}, 1, 1, Shade::Glow, 0.9f);
  s.light({0, c - 0.3f, -0.5f}, 0.85f, 0.8f, 0.75f, 6.5f);

  // The city's glow through the window, warm and low.
  s.light({0, f + 1.6f, front + 0.3f}, 0.55f, 0.35f, 0.25f, 4.0f);
  return s;
}

}  // namespace fi
