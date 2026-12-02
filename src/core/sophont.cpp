// A sophont: RZ Engine's body, worn and moved as RZ does it (core/sophont.h).
#include "core/sophont.h"

#include "core/sophont_eyes.h"
#include "rz/asset/avatar_choices.h"
#include "rz/asset/avatar_cuts.h"
#include "rz/asset/avatar_load.h"
#include "rz/asset/model.h"
#include "rz/asset/proc_texture.h"
#include "rz/core/jobs.h"
#include "rz/core/math.h"
#include "rz/game/body_pose.h"
#include "rz/game/feet.h"
#include "rz/game/spring_bones.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>
#include <unordered_map>

namespace fi {

// ---- the look, as RZ keeps it
bool read_rz_look(const std::string& path, SophontLook* out) {
  std::ifstream f(path);
  if (!f) return false;
  std::string line;
  while (std::getline(f, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    std::istringstream in(line);
    std::string key;
    in >> key;
    if (key == "model") {
      std::string m;
      if (in >> m) out->model = m;
    } else if (key == "height") {
      float h = 0;
      if (in >> h && h > 0.2f && h < 4) out->height = h;
    } else if (key == "choice") {
      int option = 0;
      std::string name;
      if (!(in >> option)) continue;
      std::getline(in >> std::ws, name);
      if (name.empty()) continue;
      bool set = false;
      for (auto& c : out->choices)
        if (c.first == name) c.second = option, set = true;
      if (!set) out->choices.emplace_back(name, option);
    } else if (key == "eyes") {
      unsigned c = 0;
      if (in >> std::hex >> c && c <= 0xFFFFFF) out->eye_colour = c;
    } else if (key == "tint") {
      unsigned c = 0;
      std::string name;
      if (!(in >> std::hex >> c) || c > 0xFFFFFF) continue;
      std::getline(in >> std::ws, name);
      if (!name.empty()) out->set_tint(name, c);
    }
  }
  return true;
}

uint32_t SophontLook::tint(const std::string& choice) const {
  for (auto& t : tints)
    if (t.first == choice) return t.second;
  return kNoTint;
}
void SophontLook::set_tint(const std::string& choice, uint32_t rgb) {
  std::erase_if(tints, [&](auto& t) { return t.first == choice; });
  if (rgb != kNoTint) tints.emplace_back(choice, rgb & 0xFFFFFF);
}

bool write_rz_look(const std::string& path, const SophontLook& look) {
  std::vector<std::string> kept;
  {
    std::ifstream f(path);
    std::string line;
    while (std::getline(f, line)) {
      std::string key = line.substr(0, line.find(' '));
      if (!line.empty() && line.back() == '\r') line.pop_back();
      if (key != "choice" && key != "height" && key != "model" && key != "eyes" && key != "tint") kept.push_back(line);
    }
  }
  std::ofstream f(path, std::ios::trunc);
  if (!f) return false;
  char h[64];
  f << "model " << look.model << "\n";
  std::snprintf(h, sizeof h, "height %.3f", look.height);
  f << h << "\n";
  std::snprintf(h, sizeof h, "eyes %06X", look.eye_colour & 0xFFFFFF);
  f << h << "\n";
  for (auto& l : kept) f << l << "\n";
  for (auto& c : look.choices) f << "choice " << c.second << " " << c.first << "\n";
  for (auto& t : look.tints) {
    std::snprintf(h, sizeof h, "tint %06X ", t.second & 0xFFFFFF);
    f << h << t.first << "\n";
  }
  return bool(f);
}

// ---- the body
struct Sophont::Impl {
  rz::AvatarPack pack;
  rz::Model model;
  std::vector<int> picks;
  std::vector<bool> shown;
  float height = 1.75f, mpu = 1;
  rz::LegRig legs;
  rz::BodyAnimator anim;
  rz::SpringBones springs;
  Vec3 springs_at;
  SophontEyes eyes;  // (the RZ core's ring eyes; not ready for an avatar whose eyes aren't rings)
  std::vector<rz::Mat4> nodes, joints;
  rz::Mat4 place = rz::Mat4::identity();
  rz::Vec3 eye_model{};
  bool posed = false;
  // what's drawn: the model's vertices it uses (`used`: theirs, in order), the triangles by batch
  std::vector<uint32_t> used, indices;
  std::vector<std::array<float, 2>> uv;  // each used vertex's (a patterned triangle's: its pattern's, not the model's)
  std::vector<SophontBatch> batches;
  std::vector<SceneVertex> out;
  bool skinned = false;
};

Sophont::Sophont() = default;
Sophont::~Sophont() = default;
Sophont::Sophont(Sophont&&) noexcept = default;
Sophont& Sophont::operator=(Sophont&&) noexcept = default;
bool Sophont::loaded() const { return d_ && !d_->indices.empty(); }

namespace {

// RZ's named colours (its textures\palette.txt: "rust 0.42 0.2 0.1"), for a look's "@rust"
std::map<std::string, rz::Vec3> read_palette(const std::string& avatar_dir) {
  std::map<std::string, rz::Vec3> named;
  for (const char* up : {"../../textures/palette.txt", "../textures/palette.txt", "palette.txt"}) {
    std::ifstream f(avatar_dir + up);
    if (!f) continue;
    std::string line;
    while (std::getline(f, line)) {
      if (line.empty() || line[0] == '#') continue;
      std::istringstream in(line);
      std::string name;
      rz::Vec3 c;
      if (in >> name >> c.x >> c.y >> c.z) named[name] = c;
    }
    break;
  }
  return named;
}

// RZ's textures folder (the recipes a look's patterns are baked from), beside its avatars folder; "" if there's none.
std::string textures_dir(const std::string& avatar_dir) {
  for (const char* up : {"../../textures/", "../textures/"})
    if (std::ifstream(avatar_dir + up + "palette.txt")) return avatar_dir + up;
  return "";
}

// Where a point at rest falls on its pattern (metres across the triangle by its nearest axis: RZ's proc_uv, in
// shaders/proc_texture.glsl), `n` the triangle's normal at rest. Returns the axis too, 0 x, 1 y, 2 z.
int pattern_uv(const rz::Vec3& p, const rz::Vec3& n, float out[2]) {
  const float ax = std::fabs(n.x), ay = std::fabs(n.y), az = std::fabs(n.z);
  if (ay >= ax && ay >= az) return out[0] = p.x, out[1] = p.z, 1;
  if (ax >= az) return out[0] = p.z, out[1] = -p.y, 0;
  return out[0] = p.x, out[1] = -p.y, 2;
}

bool is_eyes(const std::string& name) {
  std::string n = name;
  for (char& c : n) c = char(std::tolower((unsigned char)c));
  return n.find("eye") != std::string::npos && n.find("socket") == std::string::npos &&
         n.find("plate") == std::string::npos;
}

}  // namespace

bool Sophont::load(SophontLook& look, std::string& err, uint32_t seed) {
  auto d = std::make_unique<Impl>();
  if (!look.avatar_dir.empty() && look.avatar_dir.back() != '/' && look.avatar_dir.back() != '\\') look.avatar_dir += '/';
  if (!rz::load_avatar_pack(look.avatar_dir, &d->pack, &err)) return false;
  const rz::AvatarRules& rules = rz::avatar_rules(d->pack);

  // Its choices as the whole model makes them (from its parts' names alone), so a new look can be rolled, and the
  // model read with only what the look wears.
  {
    std::vector<std::string> names;
    if (rz::model_part_names(d->pack.dir + d->pack.model_file, &names)) {
      rz::Model named;
      for (const std::string& n : rz::avatar_names_once_cut(names)) named.parts.push_back(rz::ModelPart{n});
      rz::AvatarPack full = d->pack;
      rz::avatar_choices_extend(named, &full);
      if (look.choices.empty()) rz::avatar_new_look(full, rz::avatar_rules(full), seed, &look.choices);
    }
  }
  const auto worn = [&look](const rz::AvatarPack& full) {
    std::vector<int> picks = rz::avatar_picks(full, look.choices);
    std::vector<std::vector<int>> allowed;
    for (int p : picks) allowed.push_back({p});
    return allowed;
  };
  if (!rz::load_avatar_model(d->pack, worn, nullptr, &d->model, &err)) return false;
  rz::avatar_choices_extend(d->model, &d->pack);
  const rz::Model& m = d->model;
  if (m.eye_height <= 0 || m.bone(rz::HumanBone::Hips) < 0) {
    err = "the model has no humanoid skeleton";
    return false;
  }
  d->picks = rz::avatar_picks(d->pack, look.choices);
  d->shown = rz::avatar_parts_shown(m, d->pack, d->picks);
  std::vector<bool> glass = rz::avatar_glass_parts(m, d->pack, d->picks);
  glass.resize(m.parts.size(), false);
  const int eye_part = rz::avatar_eye_part(m, d->shown);
  d->height = std::clamp(look.height, 0.5f, 4.0f);
  d->mpu = 0.93f * d->height / std::max(1e-4f, m.eye_height);  // (as RZ sizes a body: the eyes at 93% of it)
  d->legs = rz::leg_rig(m, d->mpu);
  d->springs.only(m, d->shown);
  d->springs.reset();
  // Its ring eyes, resting in the look's Eye shape (its option's label a shape's name in eyes.txt).
  if (d->eyes.load(d->pack.dir, m)) {
    int rest = -1;
    for (size_t c = 0; c < d->pack.choices.size() && c < d->picks.size(); ++c) {
      const rz::AvatarChoice& ch = d->pack.choices[c];
      if (ch.name == "Eye shape" && d->picks[c] >= 0 && d->picks[c] < (int)ch.labels.size()) rest = d->eyes.shape(ch.labels[d->picks[c]]);
    }
    d->eyes.start(rest, seed);
  }

  // Each material's colour, as the look tints it.
  const auto palette = read_palette(look.avatar_dir);
  const auto named = [&palette](const std::string& n) -> const rz::Vec3* {
    auto it = palette.find(n);
    return it == palette.end() ? nullptr : &it->second;
  };
  std::vector<std::array<float, 4>> colour(m.materials.size());
  for (size_t i = 0; i < m.materials.size(); ++i)
    for (int k = 0; k < 4; ++k) colour[i][k] = m.materials[i].color[k];
  for (const rz::AvatarTint& t : rz::avatar_colours(m, d->pack, rules, d->picks, named))
    if (t.material >= 0 && t.material < (int)colour.size()) colour[t.material] = {t.rgb.x, t.rgb.y, t.rgb.z, colour[t.material][3]};
  // The look's own colours, over the presets: each on its choice's materials, as much of it as each takes.
  for (const rz::AvatarColour& c : rules.colours) {
    const uint32_t rgb = look.tint(c.choice);
    if (rgb == SophontLook::kNoTint) continue;
    float lin[3];
    for (int k = 0; k < 3; ++k) lin[k] = std::pow(((rgb >> (16 - 8 * k)) & 255) / 255.0f, 2.2f);
    for (const auto& [name, share] : c.materials)
      for (size_t i = 0; i < m.materials.size(); ++i)
        if (rz::avatar_material_is(m.materials[i].name, name))
          colour[i] = {lin[0] * share, lin[1] * share, lin[2] * share, colour[i][3]};
  }
  // What the look's patterns lay on its materials, each texture baked once: over the material's colour (the texture's
  // base divided out, as RZ's TexWear tints it), or painted on in its own.
  std::map<int, rz::AvatarWear> wears;
  for (const rz::AvatarWear& w : rz::avatar_wears(m, d->pack, rules, d->picks)) wears[w.material] = w;
  struct Baked {
    rz::TextureRecipe recipe;
    std::vector<uint8_t> rgba;
  };
  std::map<std::string, Baked> baked;
  const std::string tex_dir = textures_dir(look.avatar_dir);
  rz::TexturePalette tex_palette;
  if (!wears.empty() && !tex_dir.empty()) rz::read_texture_palette(tex_dir + "palette.txt", &tex_palette, nullptr);
  const auto bake = [&](const std::string& name) -> const Baked* {
    auto it = baked.find(name);
    if (it == baked.end()) {
      Baked b;
      if (!tex_dir.empty() && rz::read_texture_recipe(tex_dir + name + ".txt", &b.recipe, nullptr, &tex_palette))
        b.rgba = rz::bake_texture(b.recipe);  // (none: it's worn plain)
      it = baked.emplace(name, std::move(b)).first;
    }
    return it->second.rgba.empty() ? nullptr : &it->second;
  };
  const float eye[3] = {((look.eye_colour >> 16) & 255) / 255.f, ((look.eye_colour >> 8) & 255) / 255.f,
                        (look.eye_colour & 255) / 255.f};

  // The triangles worn, by material (solid first, then the glowing eyes, then glass), and the vertices they use.
  struct Key {
    int kind, material;  // kind: 0 solid, 1 eyes, 2 glass
    bool operator<(const Key& o) const { return kind != o.kind ? kind < o.kind : material < o.material; }
  };
  std::map<Key, std::vector<uint32_t>> by;
  for (size_t p = 0; p < m.parts.size(); ++p) {
    const bool g = glass[p];
    if (!d->shown[p] && !g) continue;
    const rz::ModelPart& part = m.parts[p];
    const int mat = part.material;
    const std::string& mname = mat >= 0 && mat < (int)m.materials.size() ? m.materials[mat].name : part.name;
    const int kind = g ? 2 : ((int)p == eye_part || is_eyes(mname)) ? 1 : 0;
    auto& v = by[Key{kind, mat}];
    v.insert(v.end(), m.indices.begin() + part.first_index, m.indices.begin() + part.first_index + part.index_count);
  }
  // (a vertex is shared by the triangles it's in, but a patterned one's uv depends on its triangle's axis: one for
  // each axis it's laid along, so a vertex is kept by which it is and which axis, 3 none)
  std::unordered_map<uint64_t, uint32_t> remap;
  for (auto& [key, tris] : by) {
    SophontBatch b;
    const auto worn = wears.find(key.material);
    const Baked* pattern = key.kind == 0 && worn != wears.end() ? bake(worn->second.texture) : nullptr;
    rz::TexWear tw;
    if (pattern) tw = rz::texture_wear(pattern->recipe, 0, worn->second.scale, !worn->second.paint);
    b.first = (uint32_t)d->indices.size();
    for (size_t t = 0; t + 2 < tris.size(); t += 3) {
      float uv[3][2];
      int axis = 3;
      if (pattern) {
        rz::Vec3 p[3];
        for (int c = 0; c < 3; ++c) {
          const float* at = m.vertices[tris[t + c]].pos;
          p[c] = rz::Vec3{at[0], at[1], at[2]} * d->mpu;
        }
        const rz::Vec3 n = rz::cross(p[1] - p[0], p[2] - p[0]);
        for (int c = 0; c < 3; ++c) {
          axis = pattern_uv(p[c], n, uv[c]);
          uv[c][0] *= tw.per_metre, uv[c][1] *= tw.per_metre;
        }
      }
      for (int c = 0; c < 3; ++c) {
        const uint32_t i = tris[t + c];
        auto [it, fresh] = remap.try_emplace(uint64_t(i) << 2 | uint64_t(axis), (uint32_t)d->used.size());
        if (fresh) {
          d->used.push_back(i);
          d->uv.push_back(pattern ? std::array<float, 2>{uv[c][0], uv[c][1]}
                                  : std::array<float, 2>{m.vertices[i].uv[0], m.vertices[i].uv[1]});
        }
        d->indices.push_back(it->second);
      }
    }
    b.count = (uint32_t)d->indices.size() - b.first;
    if (key.material >= 0 && key.material < (int)colour.size()) {
      for (int k = 0; k < 4; ++k) b.rgba[k] = colour[key.material][k];
      b.material = m.materials[key.material].name;
    }
    if (pattern) {
      b.texture = worn->second.texture;
      b.pattern = pattern->rgba;
      b.pattern_size = pattern->recipe.size;
      const float tint[3] = {tw.tint.x, tw.tint.y, tw.tint.z};  // (1 over its base: its base comes out as the colour)
      for (int k = 0; k < 3; ++k) b.rgba[k] = tw.own_colour ? b.rgba[k] * tint[k] : 1.0f;
    }
    if (!pattern && key.kind == 0 && key.material >= 0 && key.material < (int)m.materials.size()) {
      const rz::ModelMaterial& mm = m.materials[key.material];  // (its own picture: a VRM's skin, say)
      b.image = mm.texture_data, b.image_file = mm.texture_file;
    }
    if (key.kind == 1) b.glow = true, b.rgba[0] = eye[0], b.rgba[1] = eye[1], b.rgba[2] = eye[2], b.rgba[3] = 1;
    if (key.kind == 2) b.rgba[3] = std::min(b.rgba[3], 0.35f);
    d->batches.push_back(b);
  }
  if (d->indices.empty()) {
    err = "the look wears nothing the model has";
    return false;
  }
  d->out.resize(d->used.size());
  d_ = std::move(d);
  return true;
}

void Sophont::update(const SophontMotion& mo) {
  if (!loaded()) return;
  Impl& d = *d_;
  const rz::Model& m = d.model;
  // FullImmersion's yaw turns the other way round from RZ's (both look down -z at 0).
  const float yaw = -mo.yaw;
  const rz::Vec3 pos{mo.feet.x, mo.feet.y, mo.feet.z}, vel{mo.vel.x, mo.vel.y, mo.vel.z};
  rz::BodyState s;
  const rz::Vec3 flat{vel.x, 0, vel.z};
  s.speed = rz::length(flat);
  s.forward = s.speed > 0.05f ? rz::dot(flat * (1 / s.speed), rz::yaw_fwd(yaw)) : 1;
  s.run = mo.run;
  s.on_ground = mo.on_ground;
  s.ducked = mo.ducked;
  s.rise = vel.y;
  s.look_pitch = mo.look_pitch;
  s.look_yaw = -mo.look_yaw;
  s.height = d.height;
  s.model = &m;
  s.alert = mo.alert;
  s.idle_free = true;
  if (d.legs.ok) s.legs = &d.legs;
  if (mo.ground) {
    auto g = mo.ground;
    s.ground = [g](float x, float z, float y) { return g(x, z, y); };
  } else {
    const float floor = pos.y;
    s.ground = [floor](float, float, float) { return floor; };
  }
  s.pos = pos;
  s.yaw = yaw;
  s.vel = vel;
  const float dt = std::clamp(mo.dt, 0.0f, 0.1f);
  d.anim.update(s, dt);
  rz::BodyPose bp = d.anim.pose();
  bp.hide_head = mo.first_person;
  rz::pose_model(m, bp, d.mpu, &d.nodes, &d.eye_model);
  d.place = rz::mat_translate(pos) * rz::mat_from_quat(rz::axis_angle(rz::Vec3{0, 1, 0}, yaw)) * rz::mat_scale(d.mpu);
  if (length(mo.feet - d.springs_at) > 3.0f) d.springs.reset();  // (a jump across the room: not a swing)
  d.springs_at = mo.feet;
  d.springs.update(m, d.place, d.mpu, dt, &d.nodes);
  if (d.eyes.ready()) {
    // Where it looks, within its head as the head is turned now (RZ turns the head most of the way; the eyes look the
    // rest, all the way across at 35 degrees off and up at 30). The model faces -z, +x its right.
    rz::Vec3 dir = rz::look_dir(-mo.look_yaw, mo.look_pitch);
    const int hd = m.bone(rz::HumanBone::Head);
    if (hd >= 0) dir = rz::mat_dir(rz::mat_inverse_affine(d.nodes[hd] * rz::mat_inverse_affine(m.nodes[hd].rest_world)), dir);
    dir = rz::normalize(dir);
    const float look[2] = {std::clamp(std::atan2(dir.x, -dir.z) / 0.6f, -1.0f, 1.0f),
                           std::clamp(std::atan2(dir.y, std::sqrt(dir.x * dir.x + dir.z * dir.z)) / 0.5f, -1.0f, 1.0f)};
    d.eyes.tick(dt, look);
    if (!mo.first_person) d.eyes.apply(m, &d.nodes);  // (seen out of: left shrunk away with the head)
  }
  if (mo.first_person) {  // (the springs swing the ears and hair out of the shrunk head again: shrunk after them)
    const int top = m.bone(rz::HumanBone::Neck) >= 0 ? m.bone(rz::HumanBone::Neck) : m.bone(rz::HumanBone::Head);
    if (top >= 0) rz::shrink_from(m, top, &d.nodes);
  }
  rz::joint_matrices(m, d.nodes, &d.joints);
  d.posed = true;
  d.skinned = false;
}

void Sophont::see_from(Vec3 eye_at, float pitch) {
  if (!loaded() || !d_->posed) return;
  Impl& d = *d_;
  rz::Vec3 fix = rz::Vec3{eye_at.x, eye_at.y, eye_at.z} - rz::mat_point(d.place, d.eye_model);
  fix.y = std::min(fix.y, 0.0f);
  const rz::Vec3 o = rz::mat_origin(d.place), f = rz::mat_point(d.place, rz::Vec3{0, 0, 1}) - o;  // (behind it)
  const rz::Vec3 behind = rz::normalize(rz::Vec3{f.x, 0, f.z} + rz::Vec3{1e-6f, 0, 0});
  fix += behind * (d.height * (0.03f + 0.04f * std::clamp(-pitch / 1.2f, 0.0f, 1.0f)));
  d.place = rz::mat_translate(fix) * d.place;
  d.skinned = false;
}

const std::vector<SceneVertex>& Sophont::vertices() {
  static const std::vector<SceneVertex> none;
  if (!loaded()) return none;
  Impl& d = *d_;
  if (d.skinned || !d.posed) return d.out;
  // Each joint's whole move, the body's place in the room with it.
  std::vector<rz::Mat4> world(d.joints.size());
  for (size_t j = 0; j < d.joints.size(); ++j) world[j] = d.place * d.joints[j];
  const rz::Model& m = d.model;
  const int n = (int)d.used.size(), chunk = 4096;
  rz::parallel_for((n + chunk - 1) / chunk, [&](int c) {
    const int end = std::min(n, (c + 1) * chunk);
    for (int i = c * chunk; i < end; ++i) {
      const rz::ModelVertex& v = m.vertices[d.used[i]];
      float M[3][4] = {};
      for (int k = 0; k < 4; ++k) {
        const float w = v.weights[k];
        if (w <= 0 || v.joints[k] >= world.size()) continue;
        const rz::Mat4& J = world[v.joints[k]];
        for (int col = 0; col < 4; ++col)
          for (int row = 0; row < 3; ++row) M[row][col] += w * J.m[col][row];
      }
      SceneVertex& o = d.out[i];
      o.px = M[0][0] * v.pos[0] + M[0][1] * v.pos[1] + M[0][2] * v.pos[2] + M[0][3];
      o.py = M[1][0] * v.pos[0] + M[1][1] * v.pos[1] + M[1][2] * v.pos[2] + M[1][3];
      o.pz = M[2][0] * v.pos[0] + M[2][1] * v.pos[1] + M[2][2] * v.pos[2] + M[2][3];
      float nx = M[0][0] * v.normal[0] + M[0][1] * v.normal[1] + M[0][2] * v.normal[2];
      float ny = M[1][0] * v.normal[0] + M[1][1] * v.normal[1] + M[1][2] * v.normal[2];
      float nz = M[2][0] * v.normal[0] + M[2][1] * v.normal[1] + M[2][2] * v.normal[2];
      const float l = std::sqrt(nx * nx + ny * ny + nz * nz);
      if (l > 1e-12f) nx /= l, ny /= l, nz /= l;
      o.nx = nx, o.ny = ny, o.nz = nz;
      o.u = d.uv[i][0], o.v = d.uv[i][1];
    }
  });
  d.skinned = true;
  return d.out;
}

const std::vector<uint32_t>& Sophont::indices() const {
  static const std::vector<uint32_t> none;
  return d_ ? d_->indices : none;
}
const std::vector<SophontBatch>& Sophont::batches() const {
  static const std::vector<SophontBatch> none;
  return d_ ? d_->batches : none;
}
size_t Sophont::vertex_count() const { return d_ ? d_->used.size() : 0; }

int Sophont::footsteps(int* soft) const {
  int n = 0, s = 0;
  if (d_)
    for (int f = 0; f < 2; ++f)
      if (d_->anim.feet().planted(f)) ++n, s += d_->anim.feet().shuffled(f) ? 1 : 0;
  if (soft) *soft = s;
  return n;
}

Vec3 Sophont::eye() const {
  if (!d_ || !d_->posed) return {};
  const rz::Vec3 e = rz::mat_point(d_->place, d_->eye_model);
  return {e.x, e.y, e.z};
}

Vec3 Sophont::bone_at(const std::string& human) const {
  if (!d_ || !d_->posed) return {};
  const int b = rz::human_bone_from_name(human);
  const int node = b >= 0 ? d_->model.bones[b] : -1;
  const rz::Vec3 p = node >= 0 && node < (int)d_->nodes.size() ? rz::mat_point(d_->place, rz::mat_origin(d_->nodes[node]))
                                                                : rz::mat_origin(d_->place);
  return {p.x, p.y, p.z};
}

std::vector<Sophont::Choice> Sophont::choices() const {
  std::vector<Choice> out;
  if (!d_) return out;
  const rz::AvatarRules& rules = rz::avatar_rules(d_->pack);
  for (size_t c = 0; c < d_->pack.choices.size(); ++c) {
    Choice ch{d_->pack.choices[c].name, d_->pack.choices[c].labels, c < d_->picks.size() ? d_->picks[c] : 0};
    for (const rz::AvatarColour& col : rules.colours) ch.colour |= col.choice == ch.name;
    for (const rz::AvatarGroup& g : rules.groups)
      for (const std::string& n : g.choices)
        if (n == ch.name && ch.group.empty()) ch.group = g.name;
    out.push_back(std::move(ch));
  }
  return out;
}

}  // namespace fi
