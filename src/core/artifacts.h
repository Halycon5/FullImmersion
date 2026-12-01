// Web pages in the room: Claude's artifacts (and any page) shown on panels FullImmersion draws itself.
//
// The page lives in a window of FullImmersion's own (src/app/web_views.h, Edge WebView2), pinned like any other
// window: you point at it, click, scroll and type into it the same way. This is the part with no platform: which
// links count, the list of ones you've opened lately, and the agents' route for opening one.
//
//   POST /artifact {url, title?, yaw?, height?, distance?, width?}   a claude.ai page on a new panel
#pragma once
#include "core/agents.h"
#include <functional>
#include <string>
#include <vector>

namespace fi {

// Where your artifacts are listed on claude.ai: a good first page (sign in there once; it's remembered).
inline constexpr const char* kArtifactGallery = "https://claude.ai/code/artifacts";
inline constexpr const char* kWebExe = "FullImmersion web";  // a web panel's "exe": how /scene and menus show it

struct Link {
  std::string url, title;
};

std::string url_host(const std::string& url);   // "claude.ai" from "https://claude.ai/artifact/x"; "" if none
bool is_web_url(const std::string& url);        // http:// or https:// with a host, no spaces
bool is_claude_url(const std::string& url);     // https on claude.ai or a subdomain of it
bool is_artifact_url(const std::string& url);   // a claude.ai page with /artifact in its path
// The first web link in some text (what's on the clipboard), trimmed of quotes, brackets and trailing stops.
std::string link_in(const std::string& text);
// A short label for a menu: the title, else the link without https:// (cut to `max` characters).
std::string label_of(const Link& l, size_t max = 60);

// The pages you've opened lately, newest first, each once.
struct RecentLinks {
  std::vector<Link> items;
  static constexpr size_t kMax = 12;
  void add(const std::string& url, const std::string& title);  // to the front (an existing one keeps its title if none given)
  void retitle(const std::string& url, const std::string& title);
  std::string to_json() const;
  bool from_json(const std::string& text);
};

// POST /artifact. Agents may open claude.ai pages only (Milk's own artifacts, and the gallery); `open` makes the
// panel and returns its index, or -1. Returns false if the request isn't this route.
bool artifact_request(const AgentRequest& req, Room& room, const std::function<int(const Link&)>& open,
                      AgentReply& reply);

}  // namespace fi
