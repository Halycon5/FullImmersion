// Web pages in the room, tested without a window: which links count, the recent list, layouts, the agents' route.
#include "core/artifacts.h"
#include "core/room.h"
#include <cstdio>

using namespace fi;

static int g_failed = 0, g_checks = 0;
#define CHECK(cond)                                               \
  do {                                                            \
    ++g_checks;                                                   \
    if (!(cond)) {                                                \
      ++g_failed;                                                 \
      std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
    }                                                             \
  } while (0)

static void test_links() {
  CHECK(url_host("https://claude.ai/artifact/abc") == "claude.ai");
  CHECK(url_host("https://Claude.AI:443?x") == "claude.ai");
  CHECK(url_host("nope") == "");
  CHECK(is_web_url("https://example.com/a b") == false);
  CHECK(is_web_url("http://example.com"));
  CHECK(!is_web_url("file:///C:/x.html"));
  CHECK(is_claude_url("https://claude.ai/code/artifacts"));
  CHECK(is_claude_url("https://www.claude.ai/x"));
  CHECK(!is_claude_url("http://claude.ai/x"));            // https only
  CHECK(!is_claude_url("https://claude.ai.evil.com/x"));
  CHECK(!is_claude_url("https://evilclaude.ai/x"));
  CHECK(!is_claude_url("https://claude.ai@evil.com/x"));
  CHECK(is_artifact_url("https://claude.ai/artifact/1mgSyaGALos9mCNwsMe4Y3"));
  CHECK(is_artifact_url("https://claude.ai/code/artifact/0b1e"));
  CHECK(!is_artifact_url("https://claude.ai/new"));
  CHECK(link_in("look: <https://claude.ai/artifact/abc>.") == "https://claude.ai/artifact/abc");
  CHECK(link_in("\"https://claude.ai/artifact/abc\"") == "https://claude.ai/artifact/abc");
  CHECK(link_in("(see https://example.com/x?y=1).") == "https://example.com/x?y=1");
  CHECK(link_in("no link here") == "");
  CHECK(label_of({"https://claude.ai/artifact/abc", ""}) == "claude.ai/artifact/abc");
  CHECK(label_of({"https://x", "Plan"}) == "Plan");
  CHECK(label_of({"https://x", std::string(80, 'a')}, 20).size() == 20);
}

static void test_recent() {
  RecentLinks r;
  r.add("https://claude.ai/artifact/a", "A");
  r.add("https://claude.ai/artifact/b", "");
  r.add("https://claude.ai/artifact/a", "");  // again: to the front, keeping its title
  CHECK(r.items.size() == 2 && r.items[0].url == "https://claude.ai/artifact/a" && r.items[0].title == "A");
  r.retitle("https://claude.ai/artifact/b", "B");
  CHECK(r.items[1].title == "B");
  for (int i = 0; i < 20; ++i) r.add("https://claude.ai/artifact/" + std::to_string(i), "");
  CHECK(r.items.size() == RecentLinks::kMax && r.items[0].url == "https://claude.ai/artifact/19");
  RecentLinks back;
  CHECK(back.from_json(r.to_json()) && back.items.size() == r.items.size() && back.items[3].url == r.items[3].url);
  CHECK(!back.from_json("[nope"));
}

static void test_layout_keeps_web_pages() {
  Room room;
  Panel web;
  web.exe = kWebExe;
  web.title = "Plan";
  web.url = "https://claude.ai/artifact/abc";
  Panel win;
  win.exe = kWebExe;  // even a window with the same "program" isn't taken for a web page
  win.title = "Plan";
  room.panels = {web};
  Room back;
  CHECK(back.from_json(room.to_json()) && back.panels.size() == 1 && back.panels[0].url == web.url);
  CHECK(reattach(back.panels, {{42, kWebExe, "Plan"}}) == 0 && back.panels[0].window == 0);
}

static void test_route() {
  Room room;
  int opened = 0;
  auto open = [&](const Link& l) {
    Panel p;
    p.exe = kWebExe;
    p.url = l.url;
    p.title = l.title;
    room.panels.push_back(p);
    ++opened;
    return int(room.panels.size()) - 1;
  };
  AgentReply r;
  AgentRequest q{"POST", "/artifact", {}, "{\"url\": \"https://evil.com/x\"}", "Ada"};
  CHECK(artifact_request(q, room, open, r) && r.status == 403 && opened == 0);
  q.body = "{\"url\": \"https://claude.ai/artifact/abc\", \"title\": \"Plan\", \"yaw\": 30, \"width\": 1.2}";
  CHECK(artifact_request(q, room, open, r) && r.status == 200 && opened == 1);
  CHECK(room.panels[0].url == "https://claude.ai/artifact/abc" && room.panels[0].width > 1.19f && room.panels[0].yaw > 0.5f);
  q.body = "";
  CHECK(artifact_request(q, room, open, r) && r.status == 200 && room.panels[1].url == kArtifactGallery);
  q.method = "GET";
  CHECK(artifact_request(q, room, open, r) && r.status == 405);
  q.path = "/scene";
  CHECK(!artifact_request(q, room, open, r));
}

int main() {
  test_links();
  test_recent();
  test_layout_keeps_web_pages();
  test_route();
  std::printf("%d checks, %d failed\n", g_checks, g_failed);
  return g_failed ? 1 : 0;
}
