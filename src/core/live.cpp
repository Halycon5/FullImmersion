#include "core/live.h"
#include <algorithm>
#include <cctype>
#include <cstdio>

namespace fi {

namespace {

std::string lower(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}

// Paths the way Windows keeps them in the consent store: '#' for each '\' (and '/'), any case.
std::string canonical_path(const std::string& s) {
  std::string out = lower(s);
  for (auto& c : out)
    if (c == '\\' || c == '/') c = '#';
  return out;
}

struct Known {
  const char* file;  // lower case, no ".exe"; or a package name's start
  const char* name;
};
constexpr Known kKnown[] = {
    {"obs64", "OBS"},
    {"obs32", "OBS"},
    {"obs", "OBS"},
    {"discord", "Discord"},
    {"discordptb", "Discord"},
    {"discordcanary", "Discord"},
    {"chrome", "Chrome"},
    {"msedge", "Edge"},
    {"msedgewebview2", "Edge"},
    {"firefox", "Firefox"},
    {"brave", "Brave"},
    {"opera", "Opera"},
    {"vivaldi", "Vivaldi"},
    {"zoom", "Zoom"},
    {"ms-teams", "Teams"},
    {"teams", "Teams"},
    {"slack", "Slack"},
    {"streamlabs obs", "Streamlabs"},
    {"streamlabs desktop", "Streamlabs"},
    {"sharex", "ShareX"},
    {"nvcontainer", "NVIDIA ShadowPlay"},
    {"nvidia share", "NVIDIA ShadowPlay"},
    {"steamwebhelper", "Steam"},
    {"steam", "Steam"},
    {"parsecd", "Parsec"},
    {"anydesk", "AnyDesk"},
    {"teamviewer", "TeamViewer"},
    {"microsoft.screensketch", "Snipping Tool"},
    {"microsoft.xboxgamingoverlay", "Xbox Game Bar"},
    {"msteams", "Teams"},
    {"microsoftteams", "Teams"},
    {"clipchamp", "Clipchamp"},
};

}  // namespace

std::string friendly_app_name(const std::string& key) {
  std::string k = key;
  std::string base;
  auto cut = k.find_last_of("#\\/");
  if (cut != std::string::npos) {  // a path: its file name, without ".exe"
    base = k.substr(cut + 1);
    if (base.size() > 4 && lower(base.substr(base.size() - 4)) == ".exe") base.resize(base.size() - 4);
  } else {  // a package: "Publisher.Name_hash"
    base = k.substr(0, k.find('_'));
  }
  std::string lb = lower(base);
  for (const Known& n : kKnown)
    if (lb == n.file) return n.name;
  for (const Known& n : kKnown)  // packages: "Microsoft.ScreenSketch" and the like, by their start
    if (cut == std::string::npos && lb.rfind(n.file, 0) == 0 && std::string(n.file).find('.') != std::string::npos)
      return n.name;
  if (cut == std::string::npos) {  // an unknown package: the part after the publisher
    auto dot = base.find_last_of('.');
    if (dot != std::string::npos && dot + 1 < base.size()) return base.substr(dot + 1);
  }
  return base.empty() ? key : base;
}

bool same_program(const std::string& key, const std::string& exe_path) {
  return !key.empty() && canonical_path(key) == canonical_path(exe_path);
}

std::vector<std::string> capturing_now(const std::vector<CaptureUse>& uses, const std::string& self) {
  std::vector<std::string> names;
  for (const CaptureUse& u : uses) {
    if (!u.capturing() || same_program(u.key, self)) continue;
    std::string n = friendly_app_name(u.key);
    if (std::find(names.begin(), names.end(), n) == names.end()) names.push_back(n);
  }
  std::sort(names.begin(), names.end());
  return names;
}

LiveMode next_mode(LiveMode m) {
  switch (m) {
    case LiveMode::Auto: return LiveMode::On;
    case LiveMode::On: return LiveMode::Off;
    default: return LiveMode::Auto;
  }
}

const char* describe(LiveMode m) {
  switch (m) {
    case LiveMode::On: return "Live badge: always on";
    case LiveMode::Off: return "Live badge: off";
    default: return "Live badge: when something captures your screen";
  }
}

std::string clock_text(double ms) {
  long s = ms > 0 ? long(ms / 1000) : 0;
  char buf[32];
  if (s >= 3600) std::snprintf(buf, sizeof buf, "%ld:%02ld:%02ld", s / 3600, (s / 60) % 60, s % 60);
  else std::snprintf(buf, sizeof buf, "%ld:%02ld", s / 60, s % 60);
  return buf;
}

LiveView decide(const LiveInputs& in) {
  LiveView v;
  v.live = in.mode == LiveMode::On || (in.mode == LiveMode::Auto && !in.capturing.empty());
  if (!v.live) return v;
  v.show_badge = in.badge_possible;
  v.fill_monitor = in.headset && in.room_shown;
  v.title = "LIVE  " + clock_text(in.now_ms - in.live_since_ms);

  if (in.capturing.empty()) {
    v.detail = "Marked live by you (Ctrl+Alt+L)";
  } else {
    std::string who;
    for (size_t i = 0; i < in.capturing.size(); ++i) {
      if (i) who += i + 1 == in.capturing.size() ? " and " : ", ";
      who += in.capturing[i];
    }
    v.detail = who + (in.capturing.size() == 1 ? " is" : " are") + " capturing your screen";
  }
  if (!in.room_shown) v.warning = "The room is hidden: viewers see your desktop (Ctrl+Alt+F)";
  else if (in.headset) v.warning = "Viewers see your view, full screen on this monitor";
  return v;
}

}  // namespace fi
