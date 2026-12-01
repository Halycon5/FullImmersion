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
bool is_idle(const TaskInfo& t) { return to_lower(t.state) == "idle"; }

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
  if (k == "any") return "the workspot";
  if (k == "entrance") return "the entrance";
  return "the plaza";
}

int Crowd::find(const std::string& id) const {
  for (int i = 0; i < (int)npcs.size(); ++i)
    if (npcs[i].task.id == id) return i;
  return -1;
}

std::vector<int> Crowd::spots_for(const std::string& kind) const {
  bool any_mine = std::any_of(spots.begin(), spots.end(), [](const Spot& s) { return s.mine && s.kind != "entrance"; });
  std::vector<int> out;
  auto take = [&](auto keep) {
    for (int i = 0; i < (int)spots.size(); ++i)
      if (spots[i].kind != "entrance" && spots[i].mine == any_mine && keep(spots[i])) out.push_back(i);
    return !out.empty();
  };
  if (take([&](const Spot& s) { return s.kind == kind; })) return out;
  if (take([&](const Spot& s) { return s.kind == (any_mine ? "any" : "chat"); })) return out;
  take([](const Spot&) { return true; });
  return out;
}

Vec3 Crowd::entrance(Vec3 milk) const {
  for (auto& s : spots)
    if (s.kind == "entrance" && s.mine) return s.at;
  for (auto& s : spots)
    if (s.kind == "entrance") return s.at;
  return milk + Vec3{0, 0, 6};
}

Vec3 Crowd::on_floor(Vec3 p, float within) const {
  Vec3 out;
  if (nav_ && !nav_->empty() && nav_->nearest(p, out, within)) return out;
  return p;
}

float Crowd::pace_of(const Npc& n, float usual) const {
  auto it = n.task.look.empty() ? extras.end() : extras.find(n.task.look);
  return it != extras.end() && it->second.pace > 0 ? usual * it->second.pace / 1.3f : usual;
}

void Crowd::choose_spot(Npc& n) {
  auto it = n.task.look.empty() ? extras.end() : extras.find(n.task.look);
  auto list = spots_for(it != extras.end() && !it->second.hangout.empty() ? it->second.hangout : n.task.kind);
  n.spot = list.empty() ? -1 : list[n.seed % list.size()];
  // Its place there: the lowest free one among those sharing it.
  std::vector<int> taken;
  for (auto& o : npcs)
    if (&o != &n && !o.claude && o.spot == n.spot && o.mode != Npc::Mode::Leaving) taken.push_back(o.slot);
  n.slot = 0;
  while (std::find(taken.begin(), taken.end(), n.slot) != taken.end()) ++n.slot;
}

// Its own place in its workspot: spread round inside it (a sunflower's seeds), on the floor, facing the middle.
void Crowd::place_in(Npc& n) {
  const Spot* s = spot_of(n);
  if (!s) {
    n.goal = n.feet;
    return;
  }
  float k = float(n.slot);
  float r = std::min(s->radius, 0.75f * std::sqrt(k + 0.6f)) + 0.0f;
  float a = k * 2.39996f + float(n.seed % 7) * 0.05f;
  n.goal = on_floor(s->at + Vec3{std::sin(a) * r, 0, -std::cos(a) * r}, s->radius + 1.5f);
  n.face = flat(n.goal, s->at) > 0.2f ? yaw_to(n.goal, s->at) : float(n.seed % 628) / 100.0f;
}

void Crowd::aim(Npc& n, Vec3 milk) {
  if (n.claude || n.mode == Npc::Mode::Leaving) return;
  if (waiting_state(n.task.state)) {
    // Over to Milk, in a half ring in front of her, each in its own place.
    int k = 0;
    for (auto& o : npcs)
      if (&o != &n && !o.claude && o.mode == Npc::Mode::Coming && o.slot < n.slot) ++k;
    float a = (float(k) - 1) * 0.7f + float(n.seed % 5) * 0.03f;
    if (n.mode != Npc::Mode::Coming || flat(n.goal, milk) > 3.0f) {
      n.goal = on_floor(milk + Vec3{std::sin(a) * 1.5f, 0, -std::cos(a) * 1.5f}, 3.0f);
      n.mode = Npc::Mode::Coming;
    }
    n.face = yaw_to(n.goal, milk);
    n.pace = pace_of(n, 1.6f);
    return;
  }
  if (n.spot < 0 || n.spot >= (int)spots.size()) choose_spot(n);
  place_in(n);
  n.mode = Npc::Mode::Going;
  n.pace = pace_of(n, 1.3f);
}

void Crowd::reaim(Vec3 milk) {
  for (auto& n : npcs)
    if (!n.claude && n.mode != Npc::Mode::Leaving) n.spot = -1;
  for (auto& n : npcs)
    if (!n.claude && n.mode != Npc::Mode::Leaving) {
      choose_spot(n);
      if (n.mode != Npc::Mode::Coming) aim(n, milk);
    }
}

void Crowd::sync(const std::vector<TaskInfo>& tasks_in, Vec3 milk) {
  std::vector<TaskInfo> tasks = tasks_in;
  std::stable_sort(tasks.begin(), tasks.end(), [](const TaskInfo& a, const TaskInfo& b) { return a.seen_ms > b.seen_ms; });

  // Claude itself.
  if (with_claude && find("claude") < 0) {
    Npc c;
    c.claude = true;
    c.task.id = "claude";
    c.task.name = "Claude";
    c.task.kind = "claude";
    c.task.source = "claude";
    c.task.look = "claude";
    c.seed = next_seed_++ * 2654435761u;
    c.feet = c.goal = on_floor(milk + Vec3{1.4f, 0, -1.0f}, 4.0f);
    c.fade = 1;
    c.mode = Npc::Mode::Visiting;
    npcs.insert(npcs.begin(), c);
  }
  int working = 0, waiting = 0;
  for (auto& t : tasks) {
    if (done_state(t.state) || !t.background || t.owner == "tfc") continue;  // Claude's own: the bots under it
    if (waiting_state(t.state)) ++waiting;
    else if (!is_idle(t)) ++working;
  }
  if (int ci = find("claude"); ci >= 0) {
    TaskInfo& ct = npcs[ci].task;
    ct.state = working ? "checking in" : "here";
    ct.title = std::to_string(working) + (working == 1 ? " task underway" : " tasks underway") +
               (waiting ? ", " + std::to_string(waiting) + " waiting on you" : "");
    ct.says = ct.title;
  }

  // Missing from the feed: noted (they go home after a while, in step). Done: home now.
  for (auto& n : npcs) {
    if (n.claude || n.mode == Npc::Mode::Leaving) continue;
    auto it = std::find_if(tasks.begin(), tasks.end(), [&](const TaskInfo& t) { return t.id == n.task.id; });
    if (it == tasks.end()) {
      if (n.missing < 0) n.missing = 0;
      continue;
    }
    n.missing = -1;
    if (done_state(it->state)) {
      n.task = *it;
      n.mode = Npc::Mode::Leaving;
      n.goal = on_floor(entrance(milk), 4.0f);
      n.reroute = true;
      n.pace = 1.4f;
    }
  }
  int shown = 0;  // background bots about
  for (auto& n : npcs) shown += !n.claude && n.task.background && n.mode != Npc::Mode::Leaving;
  // New and changed.
  for (auto& t : tasks) {
    if (done_state(t.state)) continue;
    int i = find(t.id);
    if (i >= 0 && npcs[i].mode == Npc::Mode::Leaving) {  // back again before it got away
      npcs[i].mode = Npc::Mode::Going;
      npcs[i].missing = -1;
      npcs[i].spot = -1;
      aim(npcs[i], milk);
      shown += t.background;
    }
    if (i < 0) {
      if (t.background && shown >= kMax) continue;  // full: those already about stay (no swapping in and out)
      Npc n;
      n.task = t;
      if (n.task.kind.empty()) n.task.kind = kind_of(t.title + " " + t.name + " " + t.says);
      n.seed = next_seed_++ * 2654435761u;
      n.feet = on_floor(entrance(milk), 4.0f);  // in by the entrance, fading in as it comes
      n.fade = 0;
      npcs.push_back(n);
      i = int(npcs.size()) - 1;
      choose_spot(npcs[i]);
      aim(npcs[i], milk);
      npcs[i].yaw = yaw_to(npcs[i].feet, npcs[i].goal);
      if (first_) {  // already at work when the room opens
        npcs[i].feet = npcs[i].goal;
        npcs[i].yaw = npcs[i].face;
        npcs[i].fade = 1;
        npcs[i].mode = is_idle(t) ? Npc::Mode::Idle : Npc::Mode::Working;
        npcs[i].reroute = false;
        npcs[i].route.clear();
      }
      shown += t.background;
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
    if (new_kind) n.spot = -1;
    if (moved) aim(n, milk);
  }
  first_ = false;
}

// Along its route to its goal; a new route when the goal moved (a few a frame at most).
void Crowd::walk(Npc& n, float dt, int& routes_left) {
  bool have_nav = nav_ && !nav_->empty();
  if (flat(n.routed_to, n.goal) > 0.3f) n.reroute = true;
  if (n.reroute && routes_left > 0) {
    --routes_left;
    n.reroute = false;
    n.routed_to = n.goal;
    n.leg = 0;
    if (!have_nav) {
      n.route = {n.goal};
    } else {
      n.route = nav_->path(n.feet, n.goal);
      // Off the walkable floor (put somewhere odd): it steps back onto it first.
      if (n.route.empty()) {
        Vec3 back;
        if (nav_->nearest(n.feet, back, 30.0f, false)) n.route = {back};
      }
    }
  }
  Vec3 before = n.feet;
  float want = 0;
  float budget = n.pace * dt;
  while (budget > 1e-5f && n.leg < n.route.size()) {
    Vec3 to = n.route[n.leg];
    Vec3 d = to - n.feet;
    d.y = 0;
    float left = length(d);
    if (left < 0.05f) {
      ++n.leg;
      continue;
    }
    float go = std::min(left, budget);
    n.feet = n.feet + d * (go / left);
    budget -= go;
    want = n.pace;
    float target = std::atan2(d.x, -d.z);
    n.yaw = wrap(n.yaw + wrap(target - n.yaw) * std::min(1.0f, dt * 8));
  }
  // Up and down with the floor, eased (stairs aren't a jolt).
  if (have_nav) {
    float y = nav_->height(n.feet.x, n.feet.z, n.feet.y);
    n.feet.y += (y - n.feet.y) * std::min(1.0f, dt * 10);
  }
  float actual = dt > 0 ? flat(n.feet, before) / dt : 0;
  n.speed += (std::min(actual, want + 0.5f) - n.speed) * std::min(1.0f, dt * 8);
}

void Crowd::step(float dt, Vec3 milk) {
  dt = std::clamp(dt, 0.0f, 0.1f);
  int routes_left = 3;
  for (int i = 0; i < (int)npcs.size(); ++i) {
    Npc& n = npcs[i];
    // Gone from the feed a while: home it goes.
    if (n.missing >= 0 && n.mode != Npc::Mode::Leaving) {
      n.missing += dt;
      if (n.missing > kMissingS) {
        n.mode = Npc::Mode::Leaving;
        n.goal = on_floor(entrance(milk), 4.0f);
        n.pace = 1.4f;
      }
    }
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
          if (pick == n.visiting && busy.size() > 1)
            pick = busy[size_t(std::find(busy.begin(), busy.end(), pick) - busy.begin() + 1) % busy.size()];
          n.visiting = pick;
        }
        n.timer = 9 + rand01(n.seed) * 6;
      }
      if (n.visiting >= 0) {
        const Npc& o = npcs[n.visiting];
        if (o.mode == Npc::Mode::Working || o.mode == Npc::Mode::Idle || o.mode == Npc::Mode::Coming) {
          // Beside it, on the side it came from: looking at what it's doing.
          float a = yaw_to(o.feet, n.feet) + 0.5f;
          Vec3 want = o.feet + Vec3{std::sin(a) * 1.0f, 0, -std::cos(a) * 1.0f};
          if (flat(want, n.goal) > 0.8f) n.goal = on_floor(want, 2.0f);
          n.face = yaw_to(n.goal, o.feet);
        }
      } else {
        Vec3 want = milk + Vec3{1.3f, 0, -0.9f};
        if (flat(n.goal, milk) > 2.5f) n.goal = on_floor(want, 3.0f);
        n.face = yaw_to(n.goal, milk);
      }
      n.pace = flat(n.feet, n.goal) > 20 ? 3.5f : 1.5f;  // far behind: it hurries
    }

    walk(n, dt, routes_left);
    bool arrived = n.leg >= n.route.size() && !n.reroute;
    float left = flat(n.feet, n.goal);
    bool still = arrived || left < 0.1f;

    // Fading: in as it comes in, out once it's through the entrance.
    if (n.mode == Npc::Mode::Leaving) {
      if (still) {
        n.fade -= dt;
        if (n.fade <= 0) n.gone = true;
      }
    } else {
      n.fade = std::min(1.0f, n.fade + dt);
    }

    if (still) {
      n.yaw = wrap(n.yaw + wrap(n.face - n.yaw) * std::min(1.0f, dt * 4));
      if (n.mode == Npc::Mode::Going) {
        n.mode = is_idle(n.task) ? Npc::Mode::Idle : Npc::Mode::Working;
        n.timer = 5 + rand01(n.seed) * 10;
      }
    }

    // At its workspot: hands busy, now and then a step about inside it and back.
    bool at_work = n.mode == Npc::Mode::Working || (n.claude && n.visiting >= 0);
    if (n.mode == Npc::Mode::Working || n.mode == Npc::Mode::Idle) {
      bool idle = is_idle(n.task);
      if (idle != (n.mode == Npc::Mode::Idle)) n.mode = idle ? Npc::Mode::Idle : Npc::Mode::Working;
      n.timer -= dt;
      if (n.timer <= 0 && still) {
        if (const Spot* s = spot_of(n)) {
          place_in(n);
          float a = rand01(n.seed) * 2 * kPi, r = 0.25f + rand01(n.seed) * 0.4f;
          n.goal = on_floor(n.goal + Vec3{std::sin(a) * r, 0, -std::cos(a) * r}, s->radius + 1.0f);
          n.face = yaw_to(n.goal, s->at) + (rand01(n.seed) - 0.5f) * 0.8f;
          n.pace = 0.7f;
        }
        n.timer = n.mode == Npc::Mode::Idle ? 10 + rand01(n.seed) * 15 : 6 + rand01(n.seed) * 10;
      }
    }
    float busy_to = still && at_work ? (n.claude ? 0.35f : 1.0f) : 0.0f;
    n.busy += (busy_to - n.busy) * std::min(1.0f, dt * 3);
  }
  // Drop those gone home, keeping Claude's eye on the one it was visiting.
  std::string visiting;
  for (auto& n : npcs)
    if (n.claude && n.visiting >= 0 && n.visiting < (int)npcs.size()) visiting = npcs[n.visiting].task.id;
  npcs.erase(std::remove_if(npcs.begin(), npcs.end(), [](const Npc& n) { return n.gone; }), npcs.end());
  for (auto& n : npcs)
    if (n.claude) n.visiting = visiting.empty() ? -1 : find(visiting);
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
    if (a < 1e-8f) {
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
