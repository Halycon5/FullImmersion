#include "core/artifacts.h"
#include "core/json.h"
#include <algorithm>
#include <cctype>

namespace fi {

using json::quote;

std::string url_host(const std::string& url) {
  auto scheme = url.find("://");
  if (scheme == std::string::npos) return {};
  size_t start = scheme + 3, end = url.find_first_of("/?#", start);
  std::string host = url.substr(start, end == std::string::npos ? std::string::npos : end - start);
  if (auto at = host.rfind('@'); at != std::string::npos) host = host.substr(at + 1);  // no user:pass@
  if (auto colon = host.find(':'); colon != std::string::npos) host = host.substr(0, colon);
  return to_lower(host);
}

static bool starts_with_ci(const std::string& s, const char* prefix) {
  size_t n = std::char_traits<char>::length(prefix);
  return s.size() >= n && to_lower(s.substr(0, n)) == prefix;
}

bool is_web_url(const std::string& url) {
  if (!starts_with_ci(url, "https://") && !starts_with_ci(url, "http://")) return false;
  if (std::any_of(url.begin(), url.end(), [](unsigned char c) { return c <= ' ' || c == 0x7F; })) return false;
  return !url_host(url).empty();
}

bool is_claude_url(const std::string& url) {
  if (!starts_with_ci(url, "https://") || !is_web_url(url)) return false;
  if (url.substr(8, url.find_first_of("/?#", 8) - 8).find('@') != std::string::npos) return false;  // no tricks
  std::string h = url_host(url);
  return h == "claude.ai" || (h.size() > 10 && h.compare(h.size() - 10, 10, ".claude.ai") == 0);
}

bool is_artifact_url(const std::string& url) {
  if (!is_claude_url(url)) return false;
  auto path = url.find('/', 8);
  return path != std::string::npos && url.find("/artifact", path) != std::string::npos;
}

std::string link_in(const std::string& text) {
  std::string lower = to_lower(text);
  size_t best = std::string::npos;
  for (const char* p : {"https://", "http://"}) best = std::min(best, lower.find(p));
  if (best == std::string::npos) return {};
  size_t end = best;
  while (end < text.size() && !std::isspace((unsigned char)text[end]) && text[end] != '"' && text[end] != '\'' &&
         text[end] != '<' && text[end] != '>' && text[end] != '`')
    ++end;
  std::string url = text.substr(best, end - best);
  while (!url.empty() && std::string(").,;:!?]").find(url.back()) != std::string::npos) url.pop_back();
  return is_web_url(url) ? url : std::string();
}

std::string label_of(const Link& l, size_t max) {
  std::string s = l.title;
  if (s.empty()) {
    s = l.url;
    for (const char* p : {"https://", "http://"})
      if (starts_with_ci(s, p)) s = s.substr(std::char_traits<char>::length(p));
  }
  if (s.size() > max) {
    size_t cut = max - 3;
    while (cut > 0 && (s[cut] & 0xC0) == 0x80) --cut;  // not in the middle of a character
    s = s.substr(0, cut) + "...";
  }
  return s;
}

void RecentLinks::add(const std::string& url, const std::string& title) {
  std::string keep = title;
  for (auto it = items.begin(); it != items.end(); ++it)
    if (it->url == url) {
      if (keep.empty()) keep = it->title;
      items.erase(it);
      break;
    }
  items.insert(items.begin(), {url, keep});
  if (items.size() > kMax) items.resize(kMax);
}

void RecentLinks::retitle(const std::string& url, const std::string& title) {
  for (auto& l : items)
    if (l.url == url && !title.empty()) l.title = title;
}

std::string RecentLinks::to_json() const {
  std::string o = "{\n  \"recent\": [";
  for (size_t i = 0; i < items.size(); ++i)
    o += std::string(i ? ",\n    " : "\n    ") + "{\"url\": " + quote(items[i].url) + ", \"title\": " + quote(items[i].title) + "}";
  return o + (items.empty() ? "]\n}\n" : "\n  ]\n}\n");
}

bool RecentLinks::from_json(const std::string& text) {
  json::Value v;
  if (!json::parse(text, v) || v.kind != json::Value::Kind::Object) return false;
  RecentLinks r;
  if (auto a = v.get("recent"); a && a->kind == json::Value::Kind::Array)
    for (auto& e : a->a) {
      std::string url = e.str("url");
      if (is_web_url(url) && r.items.size() < kMax) r.items.push_back({url, e.str("title")});
    }
  *this = std::move(r);
  return true;
}

bool artifact_request(const AgentRequest& req, Room& room, const std::function<int(const Link&)>& open,
                      AgentReply& reply) {
  if (req.path != "/artifact") return false;
  auto fail = [&](int status, const std::string& why) {
    reply = {status, "application/json", "{\"error\": " + quote(why) + "}\n"};
    return true;
  };
  if (req.method != "POST") return fail(405, "POST /artifact {url, title?, yaw?, height?, distance?, width?}");
  json::Value b;
  if (!json::parse(req.body.empty() ? "{}" : req.body, b) || b.kind != json::Value::Kind::Object)
    return fail(400, "The body must be a JSON object.");
  std::string url = b.str("url");
  if (url.empty()) url = kArtifactGallery;
  if (!is_claude_url(url))
    return fail(403, "Agents can open claude.ai pages only (an artifact's link, or the gallery).");
  int i = open ? open({url, b.str("title")}) : -1;
  if (i < 0 || i >= (int)room.panels.size()) return fail(503, "Web pages can't be shown here (see the log).");
  Panel& p = room.panels[i];
  constexpr float kDeg = 3.14159265f / 180.0f;
  if (auto v = b.get("yaw"); v && v->kind == json::Value::Kind::Number) p.yaw = float(v->n) * kDeg;
  if (auto v = b.get("height"); v && v->kind == json::Value::Kind::Number) p.height = std::clamp(float(v->n), -3.0f, 3.0f);
  if (auto v = b.get("distance"); v && v->kind == json::Value::Kind::Number) p.distance = std::clamp(float(v->n), 0.4f, 8.0f);
  if (auto v = b.get("width"); v && v->kind == json::Value::Kind::Number) p.width = std::clamp(float(v->n), 0.15f, 8.0f);
  reply = {200, "application/json", "{\"panel\": " + std::to_string(i) + ", \"url\": " + quote(url) + "}\n"};
  return true;
}

}  // namespace fi
