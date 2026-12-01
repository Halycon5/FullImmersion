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

// With FI_DUMP=<path prefix>: its triangles now, as a coloured PLY at <prefix><name> (z from `z0`, its feet's).
static void dump(Sophont& s, const char* name, float z0) {
  const char* prefix = std::getenv("FI_DUMP");
  if (!prefix) return;
  const auto& vs = s.vertices();
  FILE* o = std::fopen((std::string(prefix) + name).c_str(), "wb");
  if (!o) return;
  std::fprintf(o, "ply\nformat ascii 1.0\nelement vertex %zu\nproperty float x\nproperty float y\nproperty float z\n"
                  "property float nx\nproperty float ny\nproperty float nz\nproperty uchar red\nproperty uchar green\nproperty uchar blue\n"
                  "element face %zu\nproperty list uchar int vertex_indices\nend_header\n", vs.size(), s.indices().size() / 3);
  std::vector<const SophontBatch*> of(vs.size());
  for (auto& b : s.batches())
    for (uint32_t i = b.first; i < b.first + b.count; ++i) of[s.indices()[i]] = &b;
  for (size_t i = 0; i < vs.size(); ++i) {
    auto c = [&](int k) { return int(255 * std::pow(std::min(1.f, of[i] ? of[i]->rgba[k] : 1.f), 1 / 2.2f)); };
    std::fprintf(o, "%f %f %f %f %f %f %d %d %d\n", vs[i].px, vs[i].py, vs[i].pz - z0, vs[i].nx, vs[i].ny, vs[i].nz, c(0), c(1), c(2));
  }
  for (size_t i = 0; i + 2 < s.indices().size(); i += 3)
    std::fprintf(o, "3 %u %u %u\n", s.indices()[i], s.indices()[i + 1], s.indices()[i + 2]);
  std::fclose(o);
}

// One eye's glow (the one at lower x): how wide and tall it is now, and its middle. False if nothing glows.
static bool eye_glow(Sophont& s, float* w, float* h, Vec3* mid) {
  const auto& vs = s.vertices();
  float cx = 0;
  int n = 0;
  for (auto& b : s.batches())
    if (b.glow)
      for (uint32_t i = b.first; i < b.first + b.count; ++i) cx += vs[s.indices()[i]].px, ++n;
  if (!n) return false;
  cx /= n;
  Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
  for (auto& b : s.batches())
    if (b.glow)
      for (uint32_t i = b.first; i < b.first + b.count; ++i) {
        const SceneVertex& v = vs[s.indices()[i]];
        if (v.px > cx) continue;
        lo = {std::min(lo.x, v.px), std::min(lo.y, v.py), std::min(lo.z, v.pz)};
        hi = {std::max(hi.x, v.px), std::max(hi.y, v.py), std::max(hi.z, v.pz)};
      }
  *w = hi.x - lo.x, *h = hi.y - lo.y, *mid = (lo + hi) * 0.5f;
  return true;
}

int main(int argc, char** argv) {
  const char* dir = argc > 1 ? argv[1] : std::getenv("FI_RZ_AVATAR");
  if (!dir || !*dir) {
    std::printf("sophont: no FI_RZ_AVATAR; skipped\n");
    return 0;
  }
  SophontLook look;
  look.avatar_dir = dir;
  // (what the RZ core has that another avatar needn't: ring eyes in its shapes, its many choices, its patterns)
  const bool rzcore = std::string(dir).find("rzcore") != std::string::npos;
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
  float eye_tall = 0, eye_shut = 1e9f, eye_off = 0;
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
    if (f == 75 * 3) dump(s, "_walk.ply", m.feet.z);  // (a frame walking, one running: FI_DUMP's)
    if (f == 75 * 6) dump(s, "_run.ply", m.feet.z);
    float w, h;
    Vec3 mid;
    if (eye_glow(s, &w, &h, &mid)) {
      eye_tall = std::max(eye_tall, h), eye_shut = std::min(eye_shut, h);
      eye_off = std::max(eye_off, length(mid - s.eye()));
    }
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

  // Its ring eyes: a centimetre or two tall, in their sockets by its eyes, blinking now and then.
  std::printf("ring eyes: %.1f cm tall open, %.1f cm at their most shut; %.1f cm from its eyes' middle at most\n",
              100 * eye_tall, 100 * eye_shut, 100 * eye_off);
  CHECK(eye_tall > 0.01f && eye_tall < 0.05f);
  if (rzcore) CHECK(eye_shut < 0.4f * eye_tall);
  CHECK(eye_off < 0.08f);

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
  if (rzcore) CHECK(cs.size() > 10);

  // Another Eye shape worn: a slit, much taller than it's wide (Round is as wide as it's tall).
  {
    SophontLook slit = look;
    bool set = false;
    for (auto& c : slit.choices)
      if (c.first == "Eye shape") c.second = 3, set = true;  // (avatar.txt's options: Round, Bean, Dot, Slit, ...)
    if (!set) slit.choices.emplace_back("Eye shape", 3);
    Sophont t;
    CHECK(t.load(slit, err, 1234));
    SophontMotion still;
    still.dt = 1 / 75.f;
    float round_w = 0, round_h = 0, slit_w = 0, slit_h = 0;
    Vec3 mid;
    for (int f = 0; f < 30; ++f) {  // (the tallest of a few frames: not caught mid-blink)
      float w, h;
      t.update(still);
      if (eye_glow(t, &w, &h, &mid) && h > slit_h) slit_w = w, slit_h = h, dump(t, "_slit.ply", 0);
      s.update(still);
      if (eye_glow(s, &w, &h, &mid) && h > round_h) round_w = w, round_h = h;
    }
    std::printf("eye shapes: Round %.1f x %.1f cm, Slit %.1f x %.1f cm\n", 100 * round_w, 100 * round_h, 100 * slit_w, 100 * slit_h);
    if (rzcore) CHECK(round_h < 1.5f * round_w && round_w < 1.5f * round_h);
    if (rzcore) CHECK(slit_h > 2.5f * slit_w);
  }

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
    if (rzcore) CHECK(patterned >= 2);
    if (const char* dump = std::getenv("FI_DUMP")) write_ply(p, std::string(dump) + "_pattern", 0);
  }
  // Its own colours: any colour on a colour choice (here the plates in hot pink), kept in a look file and read back.
  if (rzcore) {
    SophontLook own = look;
    own.set_tint("Plate colour", 0xFF3399);
    own.eye_colour = 0x33FF66;
    const std::string file = "sophont_check_look.txt";
    CHECK(write_rz_look(file, own));
    SophontLook back;
    CHECK(read_rz_look(file, &back));
    std::remove(file.c_str());
    CHECK(back.tint("Plate colour") == 0xFF3399 && back.eye_colour == 0x33FF66 && back.choices == own.choices);
    back.avatar_dir = own.avatar_dir;
    Sophont t;
    CHECK(t.load(back, err, 1));
    bool pink = false;
    for (auto& b : t.batches())
      if (b.material == "plate" && b.rgba[0] > 10 * b.rgba[1] && b.rgba[2] > 0.2f * b.rgba[0] && b.rgba[2] < 0.45f * b.rgba[0])
        pink = true;  // (by its hue: a pattern over it scales the whole colour)
    std::printf("own colours: plates %s\n", pink ? "pink" : "NOT pink");
    CHECK(pink);
    int colours = 0;
    for (auto& c : t.choices()) colours += c.colour;
    CHECK(colours >= 4);
  }

  std::printf(failed ? "sophont: %d FAILED\n" : "sophont: all good\n", failed);
  return failed ? 1 : 0;
}
