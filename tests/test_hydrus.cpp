// The gallery (Hydrus feeds, and pictures hung on walls), tested without Hydrus or a window.
#include "core/hydrus.h"

#include <cmath>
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
static bool near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) < eps; }
static bool near3(Vec3 a, Vec3 b, float eps = 1e-3f) { return near(a.x, b.x, eps) && near(a.y, b.y, eps) && near(a.z, b.z, eps); }

static void test_settings() {
  HydrusSettings s;
  std::string err;
  CHECK(parse_hydrus_settings(R"({"api": "http://127.0.0.1:45869/", "key": " abc ",
    "feeds": [{"name": "Foxes", "tags": ["species:fox", " system:archive "]}, {"tags": []}, {"tags": ["kitsune"], "sort": 4}]})",
                              s, err));
  CHECK(s.api == "http://127.0.0.1:45869" && s.key == "abc");
  CHECK(s.feeds.size() == 2);
  if (s.feeds.size() == 2) {
    CHECK(s.feeds[0].name == "Foxes" && s.feeds[0].tags.size() == 2 && s.feeds[0].tags[1] == "system:archive");
    CHECK(s.feeds[1].name == "kitsune" && s.feeds[1].sort == 4 && s.feeds[1].own);
  }
  HydrusSettings back;
  CHECK(parse_hydrus_settings(hydrus_settings_json(s), back, err));
  CHECK(back.key == "abc" && back.feeds.size() == 2 && back.feeds[1].sort == 4);
  CHECK(!parse_hydrus_settings("[1]", back, err));
  CHECK(parse_hydrus_settings("{}", back, err) && back.api == "http://127.0.0.1:45869" && back.key.empty());
}

static void test_paths() {
  CHECK(url_encode("a b/[1,2]") == "a%20b%2F%5B1%2C2%5D");
  HydrusFeed f;
  f.tags = {"system:inbox"};
  std::string p = hydrus_search_path(f, 500);
  CHECK(p.rfind("/get_files/search_files?tags=", 0) == 0);
  CHECK(p.find(url_encode("[\"system:inbox\",\"system:limit = 500\"]")) != std::string::npos);
  CHECK(p.find("file_sort_type=2") != std::string::npos && p.find("file_sort_asc=false") != std::string::npos);
  f.tags.push_back("system:limit = 10");  // hers wins
  CHECK(hydrus_search_path(f, 500).find("500") == std::string::npos);
  CHECK(hydrus_metadata_path({1, 22}) ==
        "/get_files/file_metadata?file_ids=%5B1%2C22%5D&only_return_basic_information=true&include_services_object=false");
  CHECK(hydrus_request_permissions_path("FullImmersion") ==
        "/request_new_permissions?name=FullImmersion&basic_permissions=%5B3%2C4%5D");
  CHECK(hydrus_file_url("http://127.0.0.1:45869", "k", 7) ==
        "http://127.0.0.1:45869/get_files/file?file_id=7&Hydrus-Client-API-Access-Key=k");
  CHECK(hydrus_show_files_body({"ab"}, "x").find("\"hashes\": [\"ab\"]") != std::string::npos);

  auto t = typed_feed(" Fox,  white fur ,");
  CHECK(t && t->tags.size() == 2 && t->tags[0] == "fox" && t->tags[1] == "white fur");
  CHECK(!typed_feed(" , "));
  CHECK(standard_feeds().front().tags.front() == "system:inbox");

  HydrusAddress a;
  CHECK(parse_hydrus_address("http://127.0.0.1:45869", a) && !a.https && a.host == "127.0.0.1" && a.port == 45869);
  CHECK(parse_hydrus_address("https://hydrus.local/", a) && a.https && a.port == 443 && a.host == "hydrus.local");
  CHECK(parse_hydrus_address("http://box", a) && a.port == 80);
  CHECK(!parse_hydrus_address("127.0.0.1:45869", a));
  CHECK(!parse_hydrus_address("http://h:99999", a));
}

static void test_answers() {
  std::vector<HydrusPage> pages;
  CHECK(parse_hydrus_pages(R"({"pages": {"name": "top pages notebook", "page_key": "t", "page_type": 10, "is_media_page": false,
    "pages": [
      {"name": "files", "page_key": "d4", "page_type": 6, "is_media_page": true},
      {"name": "subs", "page_key": "2e", "page_type": 10, "is_media_page": false,
       "pages": [{"name": "foxes", "page_key": "9f", "page_type": 1, "is_media_page": true},
                 {"name": "dupes", "page_key": "aa", "page_type": 8, "is_media_page": false}]}]}})",
                           pages));
  CHECK(pages.size() == 2);
  if (pages.size() == 2) {
    CHECK(pages[0].name == "files" && pages[0].path.empty() && pages[0].type == 6);
    CHECK(pages[1].name == "foxes" && pages[1].path == "subs" && pages[1].key == "9f");
  }
  std::vector<int64_t> ids;
  CHECK(parse_hydrus_file_ids(R"({"file_ids": [125462, 4852415, 123]})", ids) && ids.size() == 3 && ids[1] == 4852415);
  CHECK(parse_hydrus_file_ids(R"({"page_info": {"name": "x", "media": {"num_files": 2, "hash_ids": [5, 6]}}})", ids) &&
        ids.size() == 2 && ids[0] == 5);
  CHECK(!parse_hydrus_file_ids(R"({"nope": 1})", ids));

  std::vector<HydrusFile> files;
  CHECK(parse_hydrus_metadata(R"({"metadata": [
      {"file_id": 1, "hash": "aa", "mime": "image/png", "width": 640, "height": 480, "duration": null, "num_frames": null},
      {"file_id": 2, "hash": "bb", "mime": "video/webm", "width": 1920, "height": 1080, "duration": 12500, "has_audio": true},
      {"hash": "no id"}]})",
                              files));
  CHECK(files.size() == 2);
  if (files.size() == 2) {
    CHECK(!files[0].video() && near(files[0].aspect(), 0.75f));
    CHECK(files[1].video() && files[1].audio && near(float(files[1].duration), 12.5f));
  }
  std::string key;
  CHECK(parse_hydrus_access_key(R"({"access_key": ")" + std::string(64, 'a') + "\"}", key) && key.size() == 64);
  CHECK(!parse_hydrus_access_key(R"({"access_key": "short"})", key));
  bool s = false, pg = false;
  std::string name;
  CHECK(parse_hydrus_verify(R"({"name": "fi", "permits_everything": false, "basic_permissions": [0, 3]})", s, pg, name));
  CHECK(s && !pg && name == "fi");
  CHECK(parse_hydrus_verify(R"({"permits_everything": true, "basic_permissions": []})", s, pg, name) && s && pg);
}

static void test_browser() {
  GalleryBrowser b;
  b.feeds = {"Inbox", "Archive"};
  b.connected = true;
  b.count = 100;
  CHECK(b.columns() >= 5 && b.rows() >= 3);
  CHECK(b.max_scroll() == (100 + b.columns() - 1) / b.columns() - b.rows());
  b.wheel(-1000);
  CHECK(b.scroll == b.max_scroll());
  b.wheel(1000);
  CHECK(b.scroll == 0);
  auto c = [&](const GalleryBrowser::Rect& r) {
    return std::make_pair((r.x + r.w / 2.0f) / GalleryBrowser::kW, (r.y + r.h / 2.0f) / GalleryBrowser::kH);
  };
  auto [u0, v0] = c(b.tile_rect(0));
  CHECK(b.hit(u0, v0).kind == GalleryBrowser::Hit::Tile && b.hit(u0, v0).index == 0);
  b.wheel(-1);
  CHECK(b.hit(u0, v0).index == b.columns());
  auto [uf, vf] = c(b.feed_rect(1));
  CHECK(b.hit(uf, vf).kind == GalleryBrowser::Hit::Feed && b.hit(uf, vf).index == 1);
  b.pick_feed(1);
  CHECK(b.feed == 1 && b.scroll == 0);
  b.count = 3;  // past the last file is nothing
  auto [u4, v4] = c(b.tile_rect(4));
  CHECK(b.hit(u4, v4).kind == GalleryBrowser::Hit::None);
  auto [ux, vx] = c(b.close_rect());
  CHECK(b.hit(ux, vx).kind == GalleryBrowser::Hit::Close);
  b.connected = false;
  CHECK(b.hit(u0, v0).kind == GalleryBrowser::Hit::None);
  auto [uc, vc] = c(b.connect_rect());
  CHECK(b.hit(uc, vc).kind == GalleryBrowser::Hit::Connect);
  // Many feeds: they scroll down the side.
  b.feeds.assign(40, "f");
  CHECK(b.feeds_shown() < 40 && b.feed_rect(39).w == 0);
  b.wheel_feeds(-100);
  CHECK(b.feed_rect(39).w > 0 && b.feed_rect(0).w == 0);

  int w, h;
  fit_in(300, 150, 142, w, h);
  CHECK(w == 142 && h == 71);
  fit_in(50, 100, 142, w, h);
  CHECK(w == 50 && h == 100);
}

static void test_hanging() {
  HydrusFile f;
  f.id = 9, f.hash = "cd", f.mime = "video/mp4", f.width = 1080, f.height = 1920;
  HungPicture p = hung_from(f);
  CHECK(p.video() && !p.gif() && near(p.aspect, 1920.f / 1080) && p.width < 1.0f && p.width >= 0.3f);
  // In the map: kept in its metres, and found again where it was however the map is turned round the desk.
  Vec3 spawn{100, -50, 200};
  float yaw = 0.7f, floor_y = -1.6f;
  Vec3 at{1.5f, 0.2f, -3}, out = normalize(Vec3{0.3f, 0.1f, 1});
  set_picture_pose(p, at, out, true, spawn, yaw, floor_y);
  CHECK(p.in_map);
  Vec3 c, o;
  picture_pose(p, true, spawn, yaw, floor_y, c, o);
  CHECK(near3(c, at) && near3(o, out));
  // Turned the other way round the desk next time: the same place in the map.
  Vec3 c2, o2;
  picture_pose(p, true, spawn, yaw + 1.0f, floor_y, c2, o2);
  CHECK(!near3(c2, at));
  // Saved and read back.
  std::vector<HungPicture> back;
  std::string err;
  CHECK(parse_gallery(gallery_json({p}), back, err) && back.size() == 1);
  if (back.size() == 1) {
    CHECK(back[0].id == 9 && back[0].hash == "cd" && back[0].in_map && near3(back[0].centre, p.centre) &&
          near3(back[0].out, p.out) && near(back[0].width, p.width));
  }
  // Round the desk (no map).
  set_picture_pose(p, at, out, false, spawn, yaw, floor_y);
  CHECK(!p.in_map && near3(p.centre, at));
  CHECK(parse_gallery(gallery_json({p}), back, err) && back.size() == 1 && !back[0].in_map);
  // Its panel faces the way it hangs, its middle where it is.
  Panel pn = picture_panel(p, at, out);
  CHECK(near3(pn.centre(), at) && near(pn.width, p.width) && near(pn.aspect, p.aspect));
  CHECK(dot(pn.out(), out) > 0.99f);
  CHECK(parse_gallery("{}", back, err) && back.empty());
  CHECK(!parse_gallery("{\"pictures\": 3}", back, err));
  HungPicture g;
  g.mime = "image/gif";
  CHECK(g.gif() && !g.video());
}

int main() {
  test_settings();
  test_paths();
  test_answers();
  test_browser();
  test_hanging();
  std::printf("%d checks, %d failed\n", g_checks, g_failed);
  return g_failed ? 1 : 0;
}
