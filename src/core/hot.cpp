// Live editing: when a changed file has settled, and what a new build is handed (see hot.h).
#include "core/hot.h"

#include <cstdio>
#include <sstream>

namespace fi {

bool Settling::look(const std::string& sig) {
  if (!started) {
    started = true;
    acted = seen = sig;
    return false;
  }
  bool settled = sig == seen && sig != acted;
  seen = sig;
  if (settled) acted = sig;
  return settled;
}

std::string Handover::to_text() const {
  char buf[256];
  std::snprintf(buf, sizeof buf, "fi-handover 1\n%.4f %.4f %.4f %.5f %.5f %d %.3f %d\n", pos.x, pos.y, pos.z, yaw,
                pitch, third_person ? 1 : 0, follow, visible ? 1 : 0);
  return buf;
}

bool Handover::from_text(const std::string& s, Handover* out) {
  std::istringstream in(s);
  std::string tag;
  int version = 0, third = 0, vis = 1;
  Handover h;
  if (!(in >> tag >> version) || tag != "fi-handover" || version != 1) return false;
  if (!(in >> h.pos.x >> h.pos.y >> h.pos.z >> h.yaw >> h.pitch >> third >> h.follow >> vis)) return false;
  h.third_person = third != 0;
  h.visible = vis != 0;
  if (!(h.follow > 0.1f && h.follow < 100)) h.follow = 2.4f;
  *out = h;
  return true;
}

std::vector<std::wstring> own_args(const std::vector<std::wstring>& args) {
  std::vector<std::wstring> out;
  for (size_t i = 0; i < args.size(); ++i) {
    if ((args[i] == L"--shadow-of" || args[i] == L"--after") && i + 1 < args.size()) {
      ++i;
      continue;
    }
    out.push_back(args[i]);
  }
  return out;
}

}  // namespace fi
