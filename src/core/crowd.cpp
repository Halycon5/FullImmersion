#include "core/crowd.h"
#include <algorithm>
#include <cmath>

namespace fi {

namespace {

float wrap(float a) {
  while (a > kPi) a -= 2 * kPi;
  while (a < -kPi) a += 2 * kPi;
  return a;
}
float yaw_to(Vec3 from, Vec3 to) { return std::atan2(to.x - from.x, -(to.z - from.z)); }
float flat(Vec3 a, Vec3 b) { return std::hypot(a.x - b.x, a.z - b.z); }

}  // namespace

float rand01(uint32_t& s) {
  s ^= s << 13;
  s ^= s >> 17;
  s ^= s << 5;
  return float(s & 0xFFFFFF) / float(0x1000000);
}

const char* spot_label(const std::string& k) {
  if (k == "code") return "the terminals";
  if (k == "build") return "the workshop";
  if (k == "research") return "the archive";
  if (k == "writing") return "the reading room";
  if (k == "design") return "the gallery";
  if (k == "music") return "the stage";
  if (k == "finance") return "the bank";
  if (k == "game") return "the arcade";
  if (k == "claude") return "everywhere";
  return "the plaza";
}

const Spot* Crowd::spot_for(const std::string& kind) const {
  for (auto& s : spots)
    if (s.kind == kind) return &s;
  for (auto& s : spots)
    if (s.kind == "chat") return &s;
  return spots.empty() ? nullptr : &spots[0];
}

int Crowd::find(const std::string& id) const {
  for (int i = 0; i < (int)npcs.size(); ++i)
    if (npcs[i].task.id == id) return i;
  return -1;
}

// Round its spot, each on its own place: a ring of five near it, then a wider one.
void Crowd::place_round(Npc& n, const Spot& s) {
  int k = n.slot;
  float ring = k < 5 ? 1.1f : 2.0f;
  float a = float(k % 5) * (2 * kPi / 5) + (k < 5 ? 0 : kPi / 5) + float(n.seed % 7) * 0.05f;
  n.goal = s.at + Vec3{std::sin(a) * ring, 0, -std::cos(a) * ring};
  n.face = yaw_to(n.goal, s.at);  // facing in, to what they're working at
}

void Crowd::aim(Npc& n, Vec3 milk) {
  if (n.claude) return;  // Claude picks its own way (step)
  if (n.mode == Npc::Mode::Leaving) return;
  if (waiting_state(n.task.state)) {
    // Over to Milk, in a half ring in front of where she is, each in its own place.
    int k = 0;
    for (auto& o : npcs)
      if (&o != &n && !o.claude && o.mode == Npc::Mode::Coming && o.slot < n.slot) ++k;
    float a = (float(k) - 1) * 0.7f + float(n.seed % 5) * 0.03f;
    Vec3 want = milk + Vec3{std::sin(a) * 1.5f, 0, -std::cos(a) * 1.5f};
    if (n.mode != Npc::Mode::Coming || flat(n.goal, milk) > 3.0f) {
      n.goal = want;
      n.mode = Npc::Mode::Coming;
    }
    n.face = yaw_to(n.goal, milk);
    n.pace = 1.6f;
    return;
  }
  const Spot* s = spot_for(n.task.kind);
  if (!s) {
    n.goal = n.feet;
    return;
  }
  Vec3 before = n.goal;
  place_round(n, *s);
  if (n.mode == Npc::Mode::Coming || flat(before, n.goal) > 0.5f) n.mode = Npc::Mode::Going;
  n.pace = 1.3f;
}

void Crowd::reaim(Vec3 milk) {
  for (auto& n : npcs)
    if (!n.claude && n.mode != Npc::Mode::Leaving) {
      n.mode = Npc::Mode::Going;
      aim(n, milk);
    }
}

void Crowd::sync(const std::vector<TaskInfo>& tasks_in, Vec3 milk) {
  // The newest first, so the ones left out (past kMax) are the stalest.
  std::vector<TaskInfo> tasks = tasks_in;
  std::stable_sort(tasks.begin(), tasks.end(), [](const TaskInfo& a, const TaskInfo& b) { return a.seen_ms > b.seen_ms; });
  if ((int)tasks.size() > kMax) tasks.resize(kMax);

  // Claude itself.
  if (with_claude && find("claude") < 0) {
    Npc c;
    c.claude = true;
    c.task.id = "claude";
    c.task.name = "Claude";
    c.task.kind = "claude";
    c.task.source = "claude";
    c.seed = next_seed_++ * 2654435761u;
    c.feet = c.goal = milk + Vec3{1.4f, 0, -1.0f};
    c.fade = first_ ? 1.0f : 0.0f;
    c.mode = Npc::Mode::Visiting;
    npcs.insert(npcs.begin(), c);
  }
  int working = 0, waiting = 0;
  for (auto& t : tasks) {
    if (done_state(t.state)) continue;
    if (waiting_state(t.state)) ++waiting;
    else if (to_lower(t.state) != "idle") ++working;
  }
  if (int ci = find("claude"); ci >= 0) {
    TaskInfo& ct = npcs[ci].task;
    ct.state = working ? "checking in" : "here";
    ct.title = std::to_string(working) + (working == 1 ? " task underway" : " tasks underway") +
               (waiting ? ", " + std::to_string(waiting) + " waiting on you" : "");
    ct.says = ct.title;
  }

  // Gone or done: off they go.
  for (auto& n : npcs) {
    if (n.claude || n.mode == Npc::Mode::Leaving) continue;
    auto it = std::find_if(tasks.begin(), tasks.end(), [&](const TaskInfo& t) { return t.id == n.task.id; });
    if (it == tasks.end() || done_state(it->state)) {
      if (it != tasks.end()) n.task = *it;
      n.mode = Npc::Mode::Leaving;
      n.timer = 4.0f;
      float a = rand01(n.seed) * 2 * kPi;
      n.goal = n.feet + Vec3{std::sin(a) * 8, 0, -std::cos(a) * 8};
    }
  }
  // New and changed.
  for (auto& t : tasks) {
    if (done_state(t.state)) continue;
    int i = find(t.id);
    if (i >= 0 && npcs[i].mode == Npc::Mode::Leaving) {  // back again before it got away
      npcs[i].mode = Npc::Mode::Going;
      npcs[i].fade = std::max(npcs[i].fade, 0.2f);
    }
    if (i < 0) {
      Npc n;
      n.task = t;
      if (n.task.kind.empty()) n.task.kind = kind_of(t.title + " " + t.name + " " + t.says);
      n.seed = next_seed_++ * 2654435761u;
      // Its place round the spot: the lowest free one there.
      std::vector<int> taken;
      for (auto& o : npcs)
        if (!o.claude && o.task.kind == n.task.kind) taken.push_back(o.slot);
      while (std::find(taken.begin(), taken.end(), n.slot) != taken.end()) ++n.slot;
      float a = rand01(n.seed) * 2 * kPi;
      n.feet = milk + Vec3{std::sin(a) * 1.2f, 0, -std::cos(a) * 1.2f};
      n.yaw = a + kPi;
      npcs.push_back(n);
      i = int(npcs.size()) - 1;
      aim(npcs[i], milk);
      if (first_) {  // already at work when the room opens
        npcs[i].feet = npcs[i].goal;
        npcs[i].yaw = npcs[i].face;
        npcs[i].fade = 1;
        npcs[i].mode = Npc::Mode::Working;
      }
      continue;
    }
    Npc& n = npcs[i];
    std::string kind = !t.kind.empty()               ? t.kind
                       : n.task.title != t.title ? kind_of(t.title + " " + t.name + " " + t.says)
                                                 : n.task.kind;
    bool new_kind = kind != n.task.kind;
    bool moved = new_kind || waiting_state(t.state) != waiting_state(n.task.state);
    n.task = t;
    n.task.kind = kind;
    if (new_kind) {  // a new place: the lowest free one round its new spot
      std::vector<int> taken;
      for (auto& o : npcs)
        if (&o != &n && !o.claude && o.task.kind == kind) taken.push_back(o.slot);
      n.slot = 0;
      while (std::find(taken.begin(), taken.end(), n.slot) != taken.end()) ++n.slot;
    }
    if (moved) aim(n, milk);
  }
  first_ = false;
}

void Crowd::step(float dt, Vec3 milk, const WalkFn& walk) {
  dt = std::clamp(dt, 0.0f, 0.1f);
  for (int i = 0; i < (int)npcs.size(); ++i) {
    Npc& n = npcs[i];
    // Claude: from one at work to the next, a while with each; by Milk when nobody's working.
    if (n.claude) {
      n.timer -= dt;
      bool at_one = n.visiting >= 0 && n.visiting < (int)npcs.size() && !npcs[n.visiting].claude &&
                    npcs[n.visiting].mode != Npc::Mode::Leaving;
      if (!at_one || n.timer <= 0) {
        std::vector<int> busy;
        for (int k = 0; k < (int)npcs.size(); ++k)
          if (!npcs[k].claude && npcs[k].mode != Npc::Mode::Leaving && npcs[k].fade > 0.5f) busy.push_back(k);
        if (busy.empty()) {
          n.visiting = -1;
        } else {
          int pick = busy[size_t(rand01(n.seed) * float(busy.size())) % busy.size()];
          if (pick == n.visiting && busy.size() > 1) pick = busy[(std::find(busy.begin(), busy.end(), pick) - busy.begin() + 1) % busy.size()];
          n.visiting = pick;
        }
        n.timer = 9 + rand01(n.seed) * 6;
      }
      if (n.visiting >= 0) {
        const Npc& o = npcs[n.visiting];
        // Beside it, on the side it came from, a little off: looking at what it's doing.
        float a = yaw_to(o.feet, n.feet);
        Vec3 want = o.feet + Vec3{std::sin(a + 0.5f) * 1.0f, 0, -std::cos(a + 0.5f) * 1.0f};
        if (flat(want, n.goal) > 0.6f) n.goal = want;
        n.face = yaw_to(n.goal, o.feet);
        n.pace = 1.5f;
      } else {
        Vec3 want = milk + Vec3{1.3f, 0, -0.9f};
        if (flat(n.goal, milk) > 2.5f || flat(n.goal, want) > 3.0f) n.goal = want;
        n.face = yaw_to(n.goal, milk);
        n.pace = 1.5f;
      }
      // Far behind (Milk walked off, or across the city): hurry.
      if (flat(n.feet, n.goal) > 20) n.pace = 3.5f;
    }

    // Leaving: walk off a little way, fading.
    if (n.mode == Npc::Mode::Leaving) {
      n.timer -= dt;
      if (n.timer < 1.0f) n.fade = std::max(0.0f, n.fade - dt);
      if (n.timer <= 0) n.gone = true;
    } else {
      n.fade = std::min(1.0f, n.fade + dt * 1.5f);
    }

    // Walk to the goal.
    Vec3 d = n.goal - n.feet;
    d.y = 0;
    float left = length(d);
    Vec3 before = n.feet;
    float want_speed = 0;
    if (left > 0.15f) {
      float go = std::min(left, n.pace * dt);
      want_speed = n.pace;
      Vec3 dir = d * (1.0f / left);
      Vec3 to = walk ? walk(n.feet, dir.x * go, dir.z * go) : n.feet + dir * go;
      n.feet = to;
      float target = std::atan2(dir.x, -dir.z);
      n.yaw = wrap(n.yaw + wrap(target - n.yaw) * std::min(1.0f, dt * 8));
      float moved = flat(n.feet, before);
      if (moved < go * 0.3f) n.stuck += dt;
      else n.stuck = std::max(0.0f, n.stuck - dt);
      if (n.stuck > 1.5f) {  // in a wall's way: it slips round out of sight and is there
        n.feet = n.goal;
        if (walk) n.feet = walk(n.goal, 0, 0);
        n.fade = 0;
        n.stuck = 0;
      }
    } else {
      n.stuck = 0;
      n.yaw = wrap(n.yaw + wrap(n.face - n.yaw) * std::min(1.0f, dt * 4));
      if (n.mode == Npc::Mode::Going) {
        n.mode = to_lower(n.task.state) == "idle" ? Npc::Mode::Idle : Npc::Mode::Working;
        n.timer = 5 + rand01(n.seed) * 10;
      }
    }
    float actual = dt > 0 ? flat(n.feet, before) / dt : 0;
    n.speed += (std::min(actual, want_speed + 0.5f) - n.speed) * std::min(1.0f, dt * 8);

    // Where it stands: at work, hands busy, now and then a step to one side and back.
    bool still = left <= 0.15f;
    bool at_work = n.mode == Npc::Mode::Working || (n.claude && n.visiting >= 0);
    if (n.mode == Npc::Mode::Working || n.mode == Npc::Mode::Idle) {
      bool idle = to_lower(n.task.state) == "idle";
      if (idle != (n.mode == Npc::Mode::Idle)) n.mode = idle ? Npc::Mode::Idle : Npc::Mode::Working;
      n.timer -= dt;
      if (n.timer <= 0 && still) {
        const Spot* s = spot_for(n.task.kind);
        if (s) {
          place_round(n, *s);
          float a = rand01(n.seed) * 2 * kPi, r = 0.25f + rand01(n.seed) * 0.45f;
          n.goal = n.goal + Vec3{std::sin(a) * r, 0, -std::cos(a) * r};
          n.face = yaw_to(n.goal, s->at) + (rand01(n.seed) - 0.5f) * 0.8f;
          n.pace = 0.7f;
        }
        n.timer = n.mode == Npc::Mode::Idle ? 10 + rand01(n.seed) * 15 : 6 + rand01(n.seed) * 10;
      }
    }
    float busy_to = still && at_work ? (n.claude ? 0.35f : 1.0f) : 0.0f;
    n.busy += (busy_to - n.busy) * std::min(1.0f, dt * 3);
  }
  npcs.erase(std::remove_if(npcs.begin(), npcs.end(), [](const Npc& n) { return n.gone; }), npcs.end());
  for (auto& n : npcs)  // indices moved
    if (n.claude && n.visiting >= (int)npcs.size()) n.visiting = -1;
}

int Crowd::pick(const Ray& r, float& best_t) const {
  int best = -1;
  best_t = 1e9f;
  for (int i = 0; i < (int)npcs.size(); ++i) {
    const Npc& n = npcs[i];
    if (n.fade < 0.3f) continue;
    // An upright cylinder round it, from its feet to a little over its head (the tag).
    float ox = r.origin.x - n.feet.x, oz = r.origin.z - n.feet.z;
    float a = r.dir.x * r.dir.x + r.dir.z * r.dir.z;
    float b = 2 * (ox * r.dir.x + oz * r.dir.z);
    float c = ox * ox + oz * oz - kRadius * kRadius;
    float t;
    if (a < 1e-8f) {  // straight up or down
      if (c > 0) continue;
      t = 0;
    } else {
      float disc = b * b - 4 * a * c;
      if (disc < 0) continue;
      t = (-b - std::sqrt(disc)) / (2 * a);
      if (t < 0) t = (-b + std::sqrt(disc)) / (2 * a);
      if (t < 0) continue;
    }
    float y = r.origin.y + r.dir.y * t;
    if (y < n.feet.y || y > n.feet.y + kHeight + 0.5f) continue;
    if (t < best_t) best_t = t, best = i;
  }
  return best;
}

}  // namespace fi
