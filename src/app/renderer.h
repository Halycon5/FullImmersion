// The room drawn with Direct3D 11: the sky and floor, the panels far to near, and pointer beams.
// The same code draws the flat window (from the camera) and each eye in the headset (from its pose and its
// lopsided field of view).
#pragma once
#include "common/desktop.h"
#include "core/room.h"
#include "core/scene.h"
#include <array>
#include <map>
#include <string>
#include <vector>

namespace fi {

struct PanelDraw {
  const Panel* panel = nullptr;
  ID3D11ShaderResourceView* picture = nullptr;  // sRGB view of the window's capture; null draws a placeholder
  bool hovered = false;
  bool handle_hovered = false;
  bool grabbed = false;
  bool picture_elsewhere = false;  // the headset composites the picture itself (a quad layer): draw the handle only
  bool bare = false;               // no handle: a card, not a window
  float uv[4] = {0, 0, 1, 1};      // the part of the picture shown (u0, v0, u1, v1): the TV crops to the video
  bool on_top = false;             // over everything, walls too (the spawn menu): drawn last
};

struct Beam {  // a pointer: from a hand to what it points at
  Vec3 from, to;
  float width = 0.004f;
  float rgba[4] = {0.8f, 0.6f, 1.0f, 0.8f};  // premultiplied by the shader
  bool behind = false;  // drawn before the panels, so they cover it (an agent's line to what it looks at)
};

struct View {  // where a picture is seen from
  Vec3 pos;
  Vec3 fwd{0, 0, -1}, right{1, 0, 0}, up{0, 1, 0};
  float tan_left = -1, tan_right = 1, tan_down = -1, tan_up = 1;  // the field of view's edges
  float floor_y = -1.2f;                                          // the floor, in the same space

  static View of_camera(const Camera& cam, float aspect);
  static View of_pose(const Pose& pose, float tl, float tr, float td, float tu);
};

class Renderer {
 public:
  bool init(HWND hwnd, ID3D11Device* device);  // hwnd may be null: no window, eyes only
  void resize(UINT w, UINT h);
  // Into the window, from the camera.
  void draw(const Camera& cam, const std::vector<PanelDraw>& panels, const std::vector<Beam>& beams = {});
  // Into the window, from a view (the headset's mirror).
  void draw_window(const View& v, const std::vector<PanelDraw>& panels, const std::vector<Beam>& beams);
  // Into any target (an eye's swapchain image), w x h.
  void draw_view(const View& v, ID3D11RenderTargetView* rtv, UINT w, UINT h, const std::vector<PanelDraw>& panels,
                 const std::vector<Beam>& beams);
  void present(UINT sync_interval = 1);  // 0 in the headset: the monitor must never hold its frames back
  UINT width() const { return w_; }
  UINT height() const { return h_; }
  Ray ray_through(const Camera& cam, float px, float py) const;  // a pixel of the window into the room

  // A small round dot drawn into any target: the pointer's tip, for a quad layer.
  void draw_dot(ID3D11RenderTargetView* rtv, UINT size);

  // The surroundings, drawn round everything (null takes them away). Textures are PNGs from `asset_dir`, each
  // loaded once and kept; a missing one is drawn grey. Returns how many textures were missing.
  int set_scene(const Scene* scene, const std::wstring& asset_dir);
  bool has_scene() const { return scene_indices_ > 0; }
  // Bodies (0: yours, 1: Claude's): triangles and colours once (null takes one away), then their skinned vertices
  // each frame.
  static constexpr int kBodies = 2;
  struct BodyRange {  // a run of a body's triangles in one colour (linear)
    uint32_t first = 0, count = 0;
    float rgb[3] = {1, 1, 1};
    Shade shade = Shade::Lit;  // Glow: eyes; Add: glass, a sheen over what's behind it
    float strength = 1;
    // a pattern laid on it (SophontBatch's: sRGB RGBA8, pattern_size square, wrapping), times rgb; none: plain white
    std::vector<uint8_t> pattern;
    int pattern_size = 0;
    // else its model's own picture (a PNG or JPEG's bytes, or a file), on its own UVs, times rgb
    std::vector<uint8_t> image;
    std::string image_file;
  };
  void set_body(int slot, const std::vector<uint32_t>* indices, const std::vector<BodyRange>& ranges, size_t vertices);
  void update_body(int slot, const std::vector<SceneVertex>& vertices);
  void show_body(int slot, bool on) { bodies_[slot].shown = on; }
  void show_crosshair(bool on) { crosshair_ = on; }
  // The mind space: its own backdrop (deep space over a dark board at the view's floor), and no bodies or crowd.
  void set_space(bool on) { space_ = on; }
  bool space() const { return space_; }
  // The crowd (the city's NPCs, src/core/crowd.h): one body posed ahead of time into a few frames (a vertex buffer
  // each, its feet at the origin facing as yaw 0), every NPC drawn in one of them, turned and set down where it
  // stands. Nothing is skinned while drawing. set_crowd with no frames takes it away.
  struct CrowdMember {
    int frame = 0;
    Vec3 feet;
    float yaw = 0;                     // as the camera's
    float tint[3] = {1, 1, 1};         // its own colour, mixed into the body's by tint_mix
    float tint_mix = 0;
    float fade = 1;                    // 0..1: dithered away as it fades
    int body = 0;                      // which of the crowd's bodies (set_crowd's `body`)
  };
  // Body 0 is everyone's plain body; more are the named NPCs' own (their looks), each with its own frames.
  void set_crowd(const std::vector<uint32_t>& indices, const std::vector<std::array<float, 4>>& colours,
                 const std::vector<std::pair<uint32_t, uint32_t>>& ranges,
                 const std::vector<std::vector<SceneVertex>>& frames, int body = 0);
  void set_crowd_members(std::vector<CrowdMember> m) { crowd_members_ = std::move(m); }
  int crowd_frames(int body = 0) const {
    return body >= 0 && body < (int)crowd_.size() ? int(crowd_[body].vbs.size()) : 0;
  }
  size_t crowd_bytes() const;  // what the crowd's frames take on the GPU
  // A texture's average colour (linear, 0..1), loading it if it isn't yet: what a sign would light round it with.
  std::array<float, 3> average_colour(const std::wstring& asset_dir, const std::string& name);
  // A picture copied (and scaled) into any target: a window into its quad layer's swapchain.
  void blit(ID3D11ShaderResourceView* srv, ID3D11RenderTargetView* rtv, UINT w, UINT h);

 private:
  void make_targets();
  void draw_beams(const std::vector<Beam>& beams, bool behind);
  void draw_scene(Vec3 eye);
  void draw_body(int slot);
  ID3D11DepthStencilView* depth_for(UINT w, UINT h);
  ID3D11ShaderResourceView* texture(const std::wstring& dir, const std::string& name, bool& missing);
  winrt::com_ptr<ID3D11ShaderResourceView> upload_mipped(const std::vector<uint32_t>& px, UINT w, UINT h);
  winrt::com_ptr<ID3D11ShaderResourceView> body_image(const std::vector<uint8_t>& bytes, const std::string& file);
  struct Depth {
    UINT w = 0, h = 0;
    winrt::com_ptr<ID3D11DepthStencilView> dsv;
  };
  std::vector<Depth> depths_;  // one for each size drawn into (the window, the eyes)
  struct SceneDraw {
    ID3D11ShaderResourceView* srv = nullptr;
    Shade shade = Shade::Lit;
    float tint[4] = {1, 1, 1, 1};  // rgb, strength
    uint32_t first = 0, count = 0;
  };
  std::vector<SceneDraw> scene_draws_;
  std::vector<std::pair<std::string, winrt::com_ptr<ID3D11ShaderResourceView>>> textures_;
  winrt::com_ptr<ID3D11Buffer> scene_vb_, scene_ib_, cb_scene_;
  winrt::com_ptr<ID3D11InputLayout> scene_layout_;
  winrt::com_ptr<ID3D11VertexShader> vs_scene_;
  winrt::com_ptr<ID3D11PixelShader> ps_scene_;
  winrt::com_ptr<ID3D11SamplerState> wrap_;
  winrt::com_ptr<ID3D11SamplerState> point_wrap_;  // bodies: their patterns' texels square and unblended, as RZ draws them
  winrt::com_ptr<ID3D11BlendState> add_;
  winrt::com_ptr<ID3D11DepthStencilState> ds_off_, ds_write_, ds_test_;
  UINT scene_indices_ = 0;
  float scene_lights_[20 + 8 * 8] = {};  // SceneCB up to the tint: ambient, ground, moon, haze, then the lights
  int scene_light_count_ = 0;
  struct BodyDraw {
    winrt::com_ptr<ID3D11Buffer> vb, ib;
    std::vector<BodyRange> ranges;
    std::vector<winrt::com_ptr<ID3D11ShaderResourceView>> patterns;  // each range's, as sorted (null: none)
    std::vector<winrt::com_ptr<ID3D11ShaderResourceView>> images;    // ... its picture's (null: none)
    bool shown = false, ready = false;
  } bodies_[kBodies];
  void draw_crowd(const View& v);
  struct CrowdBody {
    std::vector<winrt::com_ptr<ID3D11Buffer>> vbs;
    winrt::com_ptr<ID3D11Buffer> ib;
    std::vector<std::array<float, 4>> colours;
    std::vector<std::pair<uint32_t, uint32_t>> ranges;
    size_t bytes = 0;
  };
  std::vector<CrowdBody> crowd_;
  winrt::com_ptr<ID3D11Buffer> cb_crowd_;
  winrt::com_ptr<ID3D11VertexShader> vs_crowd_;
  winrt::com_ptr<ID3D11PixelShader> ps_crowd_;
  std::vector<CrowdMember> crowd_members_;
  bool crosshair_ = false;
  bool space_ = false;
  float scene_cb_[4 * 23] = {};  // the lights as last drawn with (the body is lit the same)
  std::vector<SceneLight> all_lights_;           // the scene's, the nearest 8 drawn with
  std::map<std::string, std::array<float, 3>> averages_;  // each texture's average colour
  winrt::com_ptr<ID3D11Device> device_;
  winrt::com_ptr<ID3D11DeviceContext> ctx_;
  winrt::com_ptr<IDXGISwapChain1> swap_;
  winrt::com_ptr<ID3D11RenderTargetView> rtv_;
  winrt::com_ptr<ID3D11VertexShader> vs_full_, vs_panel_, vs_beam_;
  winrt::com_ptr<ID3D11PixelShader> ps_blit_;
  winrt::com_ptr<ID3D11PixelShader> ps_world_, ps_panel_, ps_beam_, ps_dot_;
  winrt::com_ptr<ID3D11Buffer> cb_frame_, cb_panel_;
  winrt::com_ptr<ID3D11SamplerState> sampler_;
  winrt::com_ptr<ID3D11BlendState> blend_;
  winrt::com_ptr<ID3D11RasterizerState> raster_;
  UINT w_ = 0, h_ = 0;
};

}  // namespace fi
