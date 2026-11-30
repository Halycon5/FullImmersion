// A sophont read, worn, walked and skinned: RZ's avatar (FI_RZ_AVATAR, its avatars/rzcore folder) as FullImmersion
// wears it. Skipped (passes) without one. Exit code 0 when everything checked out.
#include "core/sophont.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

using namespace fi;

static int failed = 0;
#define CHECK(c)                                                    \
  do {                                                              \
    if (!(c)) std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c), ++failed; \
  } while (0)

// A frame as a PLY (its colours flat, each vertex's uv and its batch's pattern, -1 none), and each pattern beside it as
// <path>_tex<n>.ppm: for seeing what it looks like (FI_DUMP=<path prefix>).
static void write_ply(Sophont& s, const std::string& path, float feet_z) {
  const auto& vs = s.vertices();
  FILE* o = std::fopen((path + ".ply").c_str(), "wb");
  if (!o) return;
  std::fprintf(o, "ply\nformat ascii 1.0\nelement vertex %zu\nproperty float x\nproperty float y\nproperty float z\n"
                  "property float nx\nproperty float ny\nproperty float nz\nproperty uchar red\nproperty uchar green\nproperty uchar blue\n"
                  "property float u\nproperty float v\nproperty int tex\n"
                  "element face %zu\nproperty list uchar int vertex_indices\nend_header\n", vs.size(), s.indices().size() / 3);
  std::vector<const SophontBatch*> of(vs.size());
  std::vector<int> tex(vs.size(), -1);
  int texes = 0;
  for (auto& b : s.batches()) {
    int t = -1;
    if (!b.pattern.empty()) {
      t = texes++;
      FILE* p = std::fopen((path + "_tex" + std::to_string(t) + ".ppm").c_str(), "wb");
      if (p) {
        std::fprintf(p, "P6 %d %d 255\n", b.pattern_size, b.pattern_size);
        for (size_t i = 0; i < b.pattern.size(); i += 4) std::fwrite(&b.pattern[i], 1, 3, p);
        std::fclose(p);
      }
    }
    for (uint32_t i = b.first; i < b.first + b.count; ++i) of[s.indices()[i]] = &b, tex[s.indices()[i]] = t;
  }
  for (size_t i = 0; i < vs.size(); ++i) {
    // (what the pattern's multiplied by can be over 1: its base divided out; kept as it is, the viewer multiplies)
    auto c = [&](int k) { return int(255 * std::pow(std::min(1.f, (of[i] ? of[i]->rgba[k] : 1.f) * (tex[i] >= 0 ? 0.5f : 1.f)), 1 / 2.2f)); };
    std::fprintf(o, "%f %f %f %f %f %f %d %d %d %f %f %d\n", vs[i].px, vs[i].py, vs[i].pz - feet_z, vs[i].nx, vs[i].ny, vs[i].nz, c(0),
                 c(1), c(2), vs[i].u, vs[i].v, tex[i]);
  }
  for (size_t i = 0; i + 2 < s.indices().size(); i += 3)
    std::fprintf(o, "3 %u %u %u\n", s.indices()[i], s.indices()[i + 1], s.indices()[i + 2]);
  std::fclose(o);
}

static double secs(std::chrono::steady_clock::time_point t0) {
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}

int main(int argc, char** argv) {
  const char* dir = argc > 1 ? argv[1] : std::getenv("FI_RZ_AVATAR");
  if (!dir || !*dir) {
    std::printf("sophont: no FI_RZ_AVATAR; skipped\n");
    return 0;
  }
  SophontLook look;
  look.avatar_dir = dir;
  if (argc > 2) read_rz_look(argv[2], &look);
  Sophont s;
  std::string err;
  auto t0 = std::chrono::steady_clock::now();
  bool ok = s.load(look, err, 1234);
  std::printf("load: %s in %.2f s; %zu choices worn; %zu vertices, %zu triangles, %zu batches\n", ok ? "ok" : err.c_str(),
              secs(t0), look.choices.size(), s.vertex_count(), s.indices().size() / 3, s.batches().size());
  CHECK(ok);
  if (!ok) return 1;
  for (auto& b : s.batches())
    std::printf("  %-22s %6u tris  %.2f %.2f %.2f %.2f%s%s%s\n", b.material.c_str(), b.count / 3, b.rgba[0], b.rgba[1], b.rgba[2],
                b.rgba[3], b.glow ? " glow" : "", b.texture.empty() ? "" : " wearing ", b.texture.c_str());

  // Standing a second, then walking ahead (-z, yaw 0) at 1.4 m/s for four, then running at 4 for two.
  SophontMotion m;
  m.dt = 1 / 75.f;
  int steps = 0, frames = 0;
  double skin_time = 0;
  float top = -1e9f, bottom = 1e9f;
  for (int f = 0; f < 75 * 7; ++f) {
    float t = f / 75.f;
    float v = t < 1 ? 0 : t < 5 ? 1.4f : 4.0f;
    m.run = t < 5 ? 0 : 1;
    m.vel = {0, 0, -v};
    m.feet.z -= v * m.dt;
    s.update(m);
    steps += s.footsteps();
    auto t1 = std::chrono::steady_clock::now();
    const auto& vs = s.vertices();
    skin_time += secs(t1), ++frames;
    if (const char* dump = std::getenv("FI_DUMP"); dump && (f == 75 * 3 || f == 75 * 6))  // a frame walking, one running
      write_ply(s, std::string(dump) + (f == 75 * 3 ? "_walk" : "_run"), m.feet.z);
    if (f == 75 * 7 - 1)
      for (auto& x : vs) {
        CHECK(std::isfinite(x.px) && std::isfinite(x.py) && std::isfinite(x.pz));
        top = std::max(top, x.py), bottom = std::min(bottom, x.py);
      }
  }
  Vec3 e = s.eye();
  std::printf("walked and ran: %d footsteps; skinning %.2f ms a frame; standing %.2f..%.2f m; eyes at %.2f m, %.2f m behind the feet\n",
              steps, 1000 * skin_time / frames, bottom, top, e.y, e.z - m.feet.z);
  CHECK(steps >= 8);
  CHECK(top > 1.3f && top < 2.6f);
  CHECK(e.y > 1.3f && e.y < 1.9f);
  // Facing yaw 0 looks down -z: its eyes ahead of (or over) its feet, not behind them.
  CHECK(e.z - m.feet.z < 0.15f);

  // Seen out of: the head shrunk away, so nothing is left up at the eyes.
  m.first_person = true;
  m.vel = {};
  s.update(m);
  s.see_from({m.feet.x, m.feet.y + 1.63f, m.feet.z}, 0);
  // (round the eyes only: a fox tail swung up behind after a stop is fine)
  float near_eyes = 0;
  const Vec3 eye_now = s.eye();
  for (auto& x : s.vertices())
    if (x.py > e.y - 0.05f && std::fabs(x.px - eye_now.x) < 0.2f && std::fabs(x.pz - eye_now.z) < 0.2f) ++near_eyes;
  std::printf("first person: %.0f vertices left above the eyes\n", near_eyes);
  CHECK(near_eyes < 50);

  // Its choices, for a customise screen.
  auto cs = s.choices();
  std::printf("%zu choices, e.g. %s = %s\n", cs.size(), cs.empty() ? "-" : cs[0].name.c_str(),
              cs.empty() || cs[0].options.empty() ? "-" : cs[0].options[std::min<size_t>(cs[0].worn, cs[0].options.size() - 1)].c_str());
  CHECK(cs.size() > 10);

  // A look with patterns (its plates in camo, its core striped, its joints rusted): each worn baked, its triangles laid
  // along their axes.
  const std::pair<const char*, const char*> wanted[] = {{"Plate pattern", "Camo"}, {"Core pattern", "Stripes"}, {"Joint pattern", "Rust"}};
  for (auto [choice, option] : wanted)
    for (auto& c : cs)
      if (c.name == choice)
        for (size_t o = 0; o < c.options.size(); ++o)
          if (c.options[o] == option) {
            bool set = false;
            for (auto& l : look.choices)
              if (l.first == choice) l.second = int(o), set = true;
            if (!set) look.choices.emplace_back(choice, int(o));
          }
  Sophont p;
  ok = p.load(look, err);
  CHECK(ok);
  if (ok) {
    SophontMotion still;
    still.dt = 1 / 75.f;
    for (int f = 0; f < 30; ++f) p.update(still);
    const auto& vs = p.vertices();
    int patterned = 0;
    for (auto& b : p.batches()) {
      if (b.texture.empty()) continue;
      ++patterned;
      std::printf("  %-22s wears %-12s %dx%d, times %.2f %.2f %.2f\n", b.material.c_str(), b.texture.c_str(), b.pattern_size,
                  b.pattern_size, b.rgba[0], b.rgba[1], b.rgba[2]);
      CHECK(b.pattern_size >= 8 && b.pattern.size() == size_t(b.pattern_size) * b.pattern_size * 4);
      float lo = 1e9f, hi = -1e9f;  // (laid on: its uvs spread over a repeat or more, not all one point)
      for (uint32_t i = b.first; i < b.first + b.count; ++i) lo = std::min(lo, vs[p.indices()[i]].u), hi = std::max(hi, vs[p.indices()[i]].u);
      CHECK(hi - lo > 0.1f);
    }
    std::printf("patterned: %d batches; %zu vertices\n", patterned, p.vertex_count());
    CHECK(patterned >= 2);
    if (const char* dump = std::getenv("FI_DUMP")) write_ply(p, std::string(dump) + "_pattern", 0);
  }
  std::printf(failed ? "sophont: %d FAILED\n" : "sophont: all good\n", failed);
  return failed ? 1 : 0;
}
