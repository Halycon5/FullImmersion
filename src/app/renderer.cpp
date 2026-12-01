#include "app/renderer.h"
#include <d3dcompiler.h>
#include <wincodec.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace fi {

namespace {

const char* kShaders = R"(
cbuffer Frame : register(b0) {
  row_major float4x4 view_proj;
  float4 eye;         // xyz the eye, w the floor's height
  float4 v_right;     // xyz
  float4 v_up;        // xyz
  float4 v_fwd;       // xyz
  float4 tans;        // left, right, down, up edges of the view, as tangents
  float4 opts;        // x: a scene is drawn (the sky only, no grid floor)
};
cbuffer Item : register(b1) {
  float4 p_centre;    // panel: xyz            beam: from
  float4 p_right;     // panel: half width     beam: to
  float4 p_up;        // panel: half height    beam: x width
  float4 p_state;     // panel: hovered, has picture, handle hovered, grabbed    beam: rgba
  float4 p_handle;    // panel: half width, gap, height, draw picture (1) or not (0)
  float4 p_uv;        // panel: the part of its picture shown, u0 v0 u1 v1
};

struct VO { float4 pos : SV_Position; float2 uv : TEXCOORD0; };

VO vs_full(uint id : SV_VertexID) {
  VO o; o.uv = float2((id << 1) & 2, id & 2);
  o.pos = float4(o.uv * float2(2, -2) + float2(-1, 1), 0, 1); return o;
}

// The sky and the floor, from each pixel's ray: no geometry.
float4 ps_world(VO i) : SV_Target {
  float2 t2 = float2(lerp(tans.x, tans.y, i.uv.x), lerp(tans.w, tans.z, i.uv.y));
  float3 d = normalize(v_fwd.xyz + v_right.xyz * t2.x + v_up.xyz * t2.y);
  float3 zenith = float3(0.010, 0.006, 0.030), horizon = float3(0.070, 0.035, 0.110);
  float3 col = lerp(horizon, zenith, saturate(d.y * 1.6));

  // The floor, worked out for every pixel and kept only below the horizon (gradients must not sit in a branch).
  float drop = eye.w - eye.y;                    // negative: the floor is below the eye
  float t = drop / min(d.y, -0.001);
  float2 p = eye.xz + d.xz * t;
  float2 g = abs(frac(p - 0.5) - 0.5) / fwidth(p);
  float grid = 1 - saturate(min(g.x, g.y));
  float fade = saturate(1 - t / 14);
  float3 floor_col = float3(0.018, 0.012, 0.030) + float3(0.55, 0.25, 0.75) * grid * 0.35 * fade;
  float rad = length(p);
  float ring = abs(rad - 1.4);                    // where panels stand by default
  floor_col += float3(0.6, 0.3, 0.9) * 0.10 * saturate(1 - ring / (0.02 + fwidth(rad))) * fade;
  float below = saturate(-d.y * 8);
  col = d.y < 0 ? lerp(horizon * 0.6, floor_col, below) : col;
  // In a scene: over a city at night, smog lit orange from below, fading up to a deep blue-black. No floor.
  float3 haze = float3(0.16, 0.075, 0.035), top = float3(0.008, 0.010, 0.022);
  float3 city = lerp(haze, top, sqrt(saturate(d.y * 2.2 + 0.25)));
  // The mind space (opts.y): deep space, far stars, and a dark board below with a faint metre grid and a
  // brighter one every five, fading out with distance (further the higher you fly).
  float3 sp = lerp(float3(0.020, 0.012, 0.045), float3(0.002, 0.003, 0.012), saturate(d.y * 1.5 + 0.3));
  float3 ad = abs(d);
  float2 face = ad.x > ad.y && ad.x > ad.z ? d.yz / ad.x : (ad.y > ad.z ? d.xz / ad.y : d.xy / ad.z);
  float2 cell = floor(face * 160);
  float hsh = frac(sin(dot(cell, float2(12.9898, 78.233))) * 43758.5453);
  float twinkle = saturate(1 - length(frac(face * 160) - 0.5) * 3) * step(0.985, hsh) * (hsh - 0.985) * 60;
  sp += twinkle * float3(0.75, 0.8, 1.0);
  float2 fw = fwidth(p);
  float m1 = max(fw.x, fw.y);
  float2 g1 = abs(frac(p - 0.5) - 0.5) / fw;
  float2 p5 = p / 5, fw5 = fwidth(p5);
  float2 g5 = abs(frac(p5 - 0.5) - 0.5) / fw5;
  float l1 = (1 - saturate(min(g1.x, g1.y))) * saturate(1 - m1 * 4);
  float l5 = (1 - saturate(min(g5.x, g5.y))) * saturate(1 - m1 * 0.8);
  float reach = abs(drop) * 5 + 40;
  float bfade = saturate(1 - t / reach);
  float3 board = float3(0.010, 0.010, 0.024) + float3(0.35, 0.30, 0.65) * (l1 * 0.07 + l5 * 0.2) * bfade;
  float3 space = d.y < 0 && drop < 0 ? lerp(sp, board, below) : sp;
  return float4(opts.y > 0.5 ? space : opts.x > 0.5 ? city : col, 1);
}

// The surroundings: textured triangles, lit by a few point lights, or shining by themselves.
cbuffer SceneCB : register(b2) {
  float4 s_ambient;      // rgb from above, w how many lights
  float4 s_ground;       // rgb from below, w the haze's density per metre
  float4 s_sun_dir;      // xyz toward the moon
  float4 s_sun;          // rgb
  float4 s_fog;          // rgb: the haze
  float4 s_lpos[8];      // xyz, w the radius it fades out by
  float4 s_lrgb[8];
  float4 s_tint;         // rgb, w strength (glow and add)
  float4 s_mode;         // x: 0 lit, 1 glow, 2 add
};
struct SVI { float3 pos : POSITION; float3 nrm : NORMAL; float2 uv : TEXCOORD0; };
struct SVO { float4 pos : SV_Position; float2 uv : TEXCOORD0; float3 wp : TEXCOORD1; float3 n : TEXCOORD2; };
SVO vs_scene(SVI i) {
  SVO o; o.pos = mul(view_proj, float4(i.pos, 1)); o.uv = i.uv; o.wp = i.pos; o.n = i.nrm; return o;
}
// The crowd: a body's posed frame, turned and set down (rows: a 3x4 matrix), dithered by how much it's there.
cbuffer CrowdCB : register(b3) {
  float4 c_row0, c_row1, c_row2;
  float4 c_fade;  // x: 0..1
};
SVO vs_crowd(SVI i) {
  float4 p = float4(i.pos, 1);
  float3 w = float3(dot(c_row0, p), dot(c_row1, p), dot(c_row2, p));
  float3 n = float3(dot(c_row0.xyz, i.nrm), dot(c_row1.xyz, i.nrm), dot(c_row2.xyz, i.nrm));
  SVO o; o.pos = mul(view_proj, float4(w, 1)); o.uv = i.uv; o.wp = w; o.n = n; return o;
}
Texture2D stex : register(t1); SamplerState swrap : register(s1);
float4 ps_scene(SVO i) : SV_Target {
  float4 t = stex.Sample(swrap, i.uv);
  float3 c = t.rgb * s_tint.rgb;
  float haze = 1 - exp(-s_ground.w * length(i.wp - eye.xyz));
  if (s_mode.x > 1.5) return float4(c * t.a * s_tint.w * (1 - haze), 0);          // added on: black is nothing
  if (s_mode.x > 0.5) {                                                            // premultiplied
    clip(t.a - 0.02);
    return float4(lerp(c * s_tint.w, s_fog.rgb, haze) * t.a, t.a);
  }
  clip(t.a - 0.5);
  float3 n = normalize(i.n);
  n = dot(n, eye.xyz - i.wp) < 0 ? -n : n;  // either side of a wall is lit as the side you see
  float3 light = lerp(s_ground.rgb, s_ambient.rgb, n.y * 0.5 + 0.5) + s_sun.rgb * saturate(dot(n, s_sun_dir.xyz));
  int count = (int)s_ambient.w;
  for (int k = 0; k < count; ++k) {
    float3 d = s_lpos[k].xyz - i.wp;
    float r = max(length(d), 1e-4);
    float fall = saturate(1 - r / s_lpos[k].w);
    float lam = saturate(dot(n, d / r) * 0.8 + 0.2);
    light += s_lrgb[k].rgb * fall * fall * lam * 1.6;
  }
  return float4(lerp(c * light, s_fog.rgb, haze), 1);
}
float4 ps_crowd(SVO i) : SV_Target {
  uint2 q = uint2(i.pos.xy) & 3;  // a 4x4 ordered dither: fading, it thins out evenly
  static const float bayer[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
  clip(c_fade.x - (bayer[q.y * 4 + q.x] + 0.5) / 16);
  return ps_scene(i);
}

// Six vertices: the picture (0..5); then the handle (6..11).
VO vs_panel(uint id : SV_VertexID) {
  static const float2 q[6] = { float2(0,0), float2(1,0), float2(0,1), float2(0,1), float2(1,0), float2(1,1) };
  uint k = id % 6;
  float2 uv = q[k];
  float3 pos;
  if (id < 6) {
    pos = p_centre.xyz + p_right.xyz * (uv.x * 2 - 1) + p_up.xyz * (1 - uv.y * 2);
  } else {
    float3 r = normalize(p_right.xyz), u = normalize(p_up.xyz);
    float y = -length(p_up.xyz) - p_handle.y - uv.y * p_handle.z;
    pos = p_centre.xyz + r * (uv.x * 2 - 1) * p_handle.x + u * y;
    uv = float2(uv.x + 2, uv.y);  // tells the pixel shader this is the handle
  }
  VO o; o.pos = mul(view_proj, float4(pos, 1)); o.uv = uv;
  if (id < 6 && p_handle.w < 0.5) o.pos = float4(0, 0, 0, 0);  // the headset draws the picture: skip it
  return o;
}

Texture2D tex : register(t0); SamplerState smp : register(s0);

float4 ps_panel(VO i) : SV_Target {
  if (i.uv.x >= 2) {
    float2 h = float2(i.uv.x - 2, i.uv.y);
    float edge = min(min(h.x, 1 - h.x) * p_handle.x * 2, min(h.y, 1 - h.y) * p_handle.z) / max(p_handle.z * 0.5, 1e-4);
    float a = saturate(edge * 4) * (p_state.z > 0 || p_state.w > 0 ? 0.95 : 0.55);
    return float4(float3(0.85, 0.75, 1.0) * a, a);
  }
  float3 col = p_state.y > 0 ? tex.Sample(smp, lerp(p_uv.xy, p_uv.zw, i.uv)).rgb : float3(0.06, 0.05, 0.08);
  // A soft glow round the edge when a pointer is on it.
  float2 e = min(i.uv, 1 - i.uv);
  float border = 1 - saturate(min(e.x, e.y) * 220);
  col = lerp(col, float3(0.75, 0.55, 1.0), border * (p_state.x > 0 ? 0.9 : 0.25));
  return float4(col, 1);
}

// A beam: a strip from p_centre to p_right, turned to face the eye, p_up.x wide.
VO vs_beam(uint id : SV_VertexID) {
  static const float2 q[6] = { float2(0,0), float2(1,0), float2(0,1), float2(0,1), float2(1,0), float2(1,1) };
  float2 uv = q[id];
  float3 a = p_centre.xyz, b = p_right.xyz;
  float3 along = b - a;
  float3 mid = lerp(a, b, uv.x);
  float3 side = normalize(cross(along, eye.xyz - mid)) * p_up.x * 0.5;
  float3 pos = mid + side * (uv.y * 2 - 1);
  VO o; o.pos = mul(view_proj, float4(pos, 1)); o.uv = uv; return o;
}
float4 ps_beam(VO i) : SV_Target {
  float across = 1 - abs(i.uv.y * 2 - 1);
  float a = p_state.a * saturate(across * 2) * lerp(0.35, 1, i.uv.x);  // brighter towards the tip
  return float4(p_state.rgb * a, a);
}

float4 ps_blit(VO i) : SV_Target { return float4(tex.SampleLevel(smp, i.uv, 0).rgb, 1); }

// The pointer's tip: a soft round dot with a dark rim, premultiplied.
float4 ps_dot(VO i) : SV_Target {
  float r = length(i.uv * 2 - 1);
  float core = 1 - smoothstep(0.55, 0.7, r);
  float rim = (1 - smoothstep(0.85, 1.0, r)) - core;
  float a = saturate(core + rim * 0.6);
  float3 c = float3(0.95, 0.85, 1.0) * core;
  return float4(c, a);
}
)";

struct FrameCB {
  float view_proj[16];
  float eye[4], right[4], up[4], fwd[4], tans[4], opts[4];
};
struct ItemCB {
  float a[4], b[4], c[4], state[4], handle[4], uv[4];
};

winrt::com_ptr<ID3DBlob> compile(const char* entry, const char* target) {
  winrt::com_ptr<ID3DBlob> code, err;
  if (FAILED(D3DCompile(kShaders, strlen(kShaders), "room", nullptr, nullptr, entry, target,
                        D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, code.put(), err.put())))
    throw std::runtime_error(err ? (const char*)err->GetBufferPointer() : "shader compile failed");
  return code;
}

}  // namespace

View View::of_camera(const Camera& cam, float aspect) {
  View v;
  cam.basis(v.fwd, v.right, v.up);
  v.pos = cam.pos;
  float ty = std::tan(cam.fov_y / 2), tx = ty * aspect;
  v.tan_left = -tx, v.tan_right = tx, v.tan_down = -ty, v.tan_up = ty;
  return v;
}

View View::of_pose(const Pose& pose, float tl, float tr, float td, float tu) {
  View v;
  v.pos = pose.position;
  v.right = rotate(pose.orientation, {1, 0, 0});
  v.up = rotate(pose.orientation, {0, 1, 0});
  v.fwd = rotate(pose.orientation, {0, 0, -1});
  v.tan_left = tl, v.tan_right = tr, v.tan_down = td, v.tan_up = tu;
  return v;
}

bool Renderer::init(HWND hwnd, ID3D11Device* device) {
  device_.copy_from(device);
  device->GetImmediateContext(ctx_.put());
  if (hwnd) {
    RECT rc;
    GetClientRect(hwnd, &rc);
    w_ = std::max<UINT>(1, rc.right - rc.left);
    h_ = std::max<UINT>(1, rc.bottom - rc.top);
    auto dxgi = device_.as<IDXGIDevice>();
    winrt::com_ptr<IDXGIAdapter> adapter;
    dxgi->GetAdapter(adapter.put());
    winrt::com_ptr<IDXGIFactory2> factory;
    adapter->GetParent(__uuidof(IDXGIFactory2), factory.put_void());
    DXGI_SWAP_CHAIN_DESC1 sd{};
    sd.Width = w_;
    sd.Height = h_;
    sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 2;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    winrt::check_hresult(factory->CreateSwapChainForHwnd(device_.get(), hwnd, &sd, nullptr, nullptr, swap_.put()));
    factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);
    make_targets();
  }

  auto vf = compile("vs_full", "vs_5_0"), vp = compile("vs_panel", "vs_5_0"), vb = compile("vs_beam", "vs_5_0");
  auto pw = compile("ps_world", "ps_5_0"), pp = compile("ps_panel", "ps_5_0"), pb = compile("ps_beam", "ps_5_0"),
       pd = compile("ps_dot", "ps_5_0"), pl = compile("ps_blit", "ps_5_0");
  winrt::check_hresult(device_->CreatePixelShader(pl->GetBufferPointer(), pl->GetBufferSize(), nullptr, ps_blit_.put()));
  winrt::check_hresult(device_->CreateVertexShader(vf->GetBufferPointer(), vf->GetBufferSize(), nullptr, vs_full_.put()));
  winrt::check_hresult(device_->CreateVertexShader(vp->GetBufferPointer(), vp->GetBufferSize(), nullptr, vs_panel_.put()));
  winrt::check_hresult(device_->CreateVertexShader(vb->GetBufferPointer(), vb->GetBufferSize(), nullptr, vs_beam_.put()));
  winrt::check_hresult(device_->CreatePixelShader(pw->GetBufferPointer(), pw->GetBufferSize(), nullptr, ps_world_.put()));
  winrt::check_hresult(device_->CreatePixelShader(pp->GetBufferPointer(), pp->GetBufferSize(), nullptr, ps_panel_.put()));
  winrt::check_hresult(device_->CreatePixelShader(pb->GetBufferPointer(), pb->GetBufferSize(), nullptr, ps_beam_.put()));
  winrt::check_hresult(device_->CreatePixelShader(pd->GetBufferPointer(), pd->GetBufferSize(), nullptr, ps_dot_.put()));

  auto vsc = compile("vs_scene", "vs_5_0"), psc = compile("ps_scene", "ps_5_0");
  winrt::check_hresult(device_->CreateVertexShader(vsc->GetBufferPointer(), vsc->GetBufferSize(), nullptr, vs_scene_.put()));
  winrt::check_hresult(device_->CreatePixelShader(psc->GetBufferPointer(), psc->GetBufferSize(), nullptr, ps_scene_.put()));
  auto vcr = compile("vs_crowd", "vs_5_0"), pcr = compile("ps_crowd", "ps_5_0");
  winrt::check_hresult(device_->CreateVertexShader(vcr->GetBufferPointer(), vcr->GetBufferSize(), nullptr, vs_crowd_.put()));
  winrt::check_hresult(device_->CreatePixelShader(pcr->GetBufferPointer(), pcr->GetBufferSize(), nullptr, ps_crowd_.put()));
  D3D11_INPUT_ELEMENT_DESC layout[] = {
      {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
      {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
      {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0},
  };
  winrt::check_hresult(device_->CreateInputLayout(layout, 3, vsc->GetBufferPointer(), vsc->GetBufferSize(),
                                                  scene_layout_.put()));

  D3D11_BUFFER_DESC bd{};
  bd.Usage = D3D11_USAGE_DYNAMIC;
  bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
  bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
  bd.ByteWidth = sizeof(FrameCB);
  winrt::check_hresult(device_->CreateBuffer(&bd, nullptr, cb_frame_.put()));
  bd.ByteWidth = sizeof(ItemCB);
  winrt::check_hresult(device_->CreateBuffer(&bd, nullptr, cb_panel_.put()));
  bd.ByteWidth = sizeof(float) * 4 * 23;
  winrt::check_hresult(device_->CreateBuffer(&bd, nullptr, cb_scene_.put()));
  bd.ByteWidth = sizeof(float) * 4 * 4;
  winrt::check_hresult(device_->CreateBuffer(&bd, nullptr, cb_crowd_.put()));

  D3D11_SAMPLER_DESC smd{};
  smd.Filter = D3D11_FILTER_ANISOTROPIC;  // panels are usually seen at an angle
  smd.MaxAnisotropy = 8;
  smd.AddressU = smd.AddressV = smd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
  smd.MaxLOD = D3D11_FLOAT32_MAX;
  winrt::check_hresult(device_->CreateSamplerState(&smd, sampler_.put()));
  smd.AddressU = smd.AddressV = smd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;  // walls repeat their textures
  winrt::check_hresult(device_->CreateSamplerState(&smd, wrap_.put()));
  smd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
  winrt::check_hresult(device_->CreateSamplerState(&smd, point_wrap_.put()));

  D3D11_BLEND_DESC bl{};
  bl.RenderTarget[0].BlendEnable = TRUE;
  bl.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;  // premultiplied
  bl.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
  bl.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
  bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
  bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
  bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
  bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
  winrt::check_hresult(device_->CreateBlendState(&bl, blend_.put()));
  bl.RenderTarget[0].DestBlend = D3D11_BLEND_ONE;  // neon: added on
  bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO;
  bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
  winrt::check_hresult(device_->CreateBlendState(&bl, add_.put()));

  D3D11_DEPTH_STENCIL_DESC dd{};
  dd.DepthEnable = FALSE;
  dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
  dd.DepthFunc = D3D11_COMPARISON_ALWAYS;
  winrt::check_hresult(device_->CreateDepthStencilState(&dd, ds_off_.put()));
  dd.DepthEnable = TRUE;
  dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
  dd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
  winrt::check_hresult(device_->CreateDepthStencilState(&dd, ds_write_.put()));
  dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
  winrt::check_hresult(device_->CreateDepthStencilState(&dd, ds_test_.put()));

  D3D11_RASTERIZER_DESC rd{};
  rd.FillMode = D3D11_FILL_SOLID;
  rd.CullMode = D3D11_CULL_NONE;
  rd.DepthClipEnable = TRUE;
  winrt::check_hresult(device_->CreateRasterizerState(&rd, raster_.put()));
  return true;
}

void Renderer::make_targets() {
  rtv_ = nullptr;
  winrt::com_ptr<ID3D11Texture2D> back;
  winrt::check_hresult(swap_->GetBuffer(0, __uuidof(ID3D11Texture2D), back.put_void()));
  D3D11_RENDER_TARGET_VIEW_DESC rd{};
  rd.Format = DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;  // shaders work in linear light
  rd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
  winrt::check_hresult(device_->CreateRenderTargetView(back.get(), &rd, rtv_.put()));
}

void Renderer::resize(UINT w, UINT h) {
  if (!swap_ || w == 0 || h == 0 || (w == w_ && h == h_)) return;
  w_ = w;
  h_ = h;
  ctx_->OMSetRenderTargets(0, nullptr, nullptr);
  rtv_ = nullptr;
  winrt::check_hresult(swap_->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN, 0));
  make_targets();
}

Ray Renderer::ray_through(const Camera& cam, float px, float py) const {
  return cam.ray(px, py, float(w_), float(h_));
}

void Renderer::draw(const Camera& cam, const std::vector<PanelDraw>& panels, const std::vector<Beam>& beams) {
  draw_window(View::of_camera(cam, float(w_) / float(h_)), panels, beams);
}

void Renderer::draw_window(const View& v, const std::vector<PanelDraw>& panels, const std::vector<Beam>& beams) {
  if (!rtv_) return;
  draw_view(v, rtv_.get(), w_, h_, panels, beams);
  if (crosshair_) {  // the mouse is looking: a small dot where you're aiming
    ID3D11RenderTargetView* rtv = rtv_.get();
    ctx_->OMSetRenderTargets(1, &rtv, nullptr);
    const float s = 9;
    D3D11_VIEWPORT vp{float(w_) / 2 - s / 2, float(h_) / 2 - s / 2, s, s, 0, 1};
    ctx_->RSSetViewports(1, &vp);
    ctx_->RSSetState(raster_.get());
    ctx_->OMSetBlendState(blend_.get(), nullptr, 0xffffffff);
    ctx_->OMSetDepthStencilState(nullptr, 0);
    ctx_->IASetInputLayout(nullptr);
    ctx_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx_->VSSetShader(vs_full_.get(), nullptr, 0);
    ctx_->PSSetShader(ps_dot_.get(), nullptr, 0);
    ctx_->Draw(3, 0);
  }
}

void Renderer::draw_view(const View& v, ID3D11RenderTargetView* rtv, UINT w, UINT h,
                         const std::vector<PanelDraw>& panels, const std::vector<Beam>& beams) {
  const float zn = 0.05f, zf = 400.0f;  // the city goes a long way out
  const float l = v.tan_left, r = v.tan_right, d = v.tan_down, u = v.tan_up;
  Vec3 back = v.fwd * -1.0f;
  // view: rows right, up, back, each with the eye taken off; then a lopsided right-handed perspective, depth 0..1
  float view[16] = {v.right.x, v.right.y, v.right.z, -dot(v.right, v.pos),
                    v.up.x,    v.up.y,    v.up.z,    -dot(v.up, v.pos),
                    back.x,    back.y,    back.z,    -dot(back, v.pos),
                    0,         0,         0,         1};
  float proj[16] = {2 / (r - l), 0, (r + l) / (r - l), 0,
                    0, 2 / (u - d), (u + d) / (u - d), 0,
                    0, 0, zf / (zn - zf), zn * zf / (zn - zf),
                    0, 0, -1, 0};
  FrameCB fc{};
  for (int i = 0; i < 4; ++i)
    for (int j = 0; j < 4; ++j)
      for (int k = 0; k < 4; ++k) fc.view_proj[i * 4 + j] += proj[i * 4 + k] * view[k * 4 + j];
  fc.eye[0] = v.pos.x, fc.eye[1] = v.pos.y, fc.eye[2] = v.pos.z, fc.eye[3] = v.floor_y;
  fc.right[0] = v.right.x, fc.right[1] = v.right.y, fc.right[2] = v.right.z;
  fc.up[0] = v.up.x, fc.up[1] = v.up.y, fc.up[2] = v.up.z;
  fc.fwd[0] = v.fwd.x, fc.fwd[1] = v.fwd.y, fc.fwd[2] = v.fwd.z;
  fc.tans[0] = l, fc.tans[1] = r, fc.tans[2] = d, fc.tans[3] = u;
  fc.opts[0] = has_scene() ? 1.f : 0.f;
  fc.opts[1] = space_ ? 1.f : 0.f;
  D3D11_MAPPED_SUBRESOURCE m;
  ctx_->Map(cb_frame_.get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m);
  memcpy(m.pData, &fc, sizeof fc);
  ctx_->Unmap(cb_frame_.get(), 0);

  ID3D11DepthStencilView* dsv = depth_for(w, h);
  ctx_->ClearDepthStencilView(dsv, D3D11_CLEAR_DEPTH, 1.0f, 0);
  ctx_->OMSetRenderTargets(1, &rtv, dsv);
  D3D11_VIEWPORT vp{0, 0, float(w), float(h), 0, 1};
  ctx_->RSSetViewports(1, &vp);
  ctx_->RSSetState(raster_.get());
  ctx_->IASetInputLayout(nullptr);
  ctx_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  ID3D11Buffer* cbs[3] = {cb_frame_.get(), cb_panel_.get(), cb_scene_.get()};
  ctx_->VSSetConstantBuffers(0, 3, cbs);
  ctx_->PSSetConstantBuffers(0, 3, cbs);
  ID3D11SamplerState* smps[2] = {sampler_.get(), wrap_.get()};
  ctx_->PSSetSamplers(0, 2, smps);

  ctx_->OMSetDepthStencilState(ds_off_.get(), 0);
  ctx_->OMSetBlendState(nullptr, nullptr, 0xffffffff);
  ctx_->VSSetShader(vs_full_.get(), nullptr, 0);
  ctx_->PSSetShader(ps_world_.get(), nullptr, 0);
  ctx_->Draw(3, 0);

  if (has_scene()) draw_scene(v.pos);
  for (int i = 0; i < kBodies && !space_; ++i)
    if (bodies_[i].shown && bodies_[i].ready) draw_body(i);
  if (!space_ && crowd_frames(0) && !crowd_members_.empty()) draw_crowd(v);
  ctx_->OMSetDepthStencilState(ds_test_.get(), 0);  // beams and panels: hidden behind walls, never hiding them

  auto put = [&](const ItemCB& ic) {
    ctx_->Map(cb_panel_.get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m);
    memcpy(m.pData, &ic, sizeof ic);
    ctx_->Unmap(cb_panel_.get(), 0);
  };

  draw_beams(beams, true);

  // Panels far to near, so nearer ones cover farther ones without a depth buffer.
  std::vector<const PanelDraw*> order;
  for (auto& p : panels) order.push_back(&p);
  std::sort(order.begin(), order.end(), [&](auto a, auto b) {
    if (a->on_top != b->on_top) return b->on_top;
    return length(a->panel->centre() - v.pos) > length(b->panel->centre() - v.pos);
  });
  ctx_->OMSetDepthStencilState(ds_write_.get(), 0);
  ctx_->OMSetBlendState(blend_.get(), nullptr, 0xffffffff);
  ctx_->VSSetShader(vs_panel_.get(), nullptr, 0);
  ctx_->PSSetShader(ps_panel_.get(), nullptr, 0);
  for (auto* pd : order) {
    if (pd->on_top) ctx_->OMSetDepthStencilState(ds_off_.get(), 0);
    const Panel& p = *pd->panel;
    Vec3 c = p.centre(), pr = p.right() * (p.width / 2), pu = p.up() * (p.panel_height() / 2);
    put(ItemCB{{c.x, c.y, c.z, 0},
               {pr.x, pr.y, pr.z, 0},
               {pu.x, pu.y, pu.z, 0},
               {pd->hovered ? 1.f : 0.f, pd->picture ? 1.f : 0.f, pd->handle_hovered ? 1.f : 0.f, pd->grabbed ? 1.f : 0.f},
               {pd->bare ? 0.f : p.handle_width() / 2, Panel::kHandleGap, Panel::kHandleHeight,
                pd->picture_elsewhere ? 0.f : 1.f},
               {pd->uv[0], pd->uv[1], pd->uv[2], pd->uv[3]}});
    ID3D11ShaderResourceView* srv = pd->picture;
    ctx_->PSSetShaderResources(0, 1, &srv);
    ctx_->Draw(12, 0);
  }
  ID3D11ShaderResourceView* none = nullptr;
  ctx_->PSSetShaderResources(0, 1, &none);

  ctx_->OMSetDepthStencilState(ds_test_.get(), 0);
  draw_beams(beams, false);
  ctx_->OMSetDepthStencilState(nullptr, 0);
}

ID3D11DepthStencilView* Renderer::depth_for(UINT w, UINT h) {
  for (auto& d : depths_)
    if (d.w == w && d.h == h) return d.dsv.get();
  if (depths_.size() >= 4) depths_.erase(depths_.begin());  // the window was resized: let old sizes go
  D3D11_TEXTURE2D_DESC td{};
  td.Width = w, td.Height = h, td.MipLevels = 1, td.ArraySize = 1;
  td.Format = DXGI_FORMAT_D32_FLOAT;
  td.SampleDesc.Count = 1;
  td.BindFlags = D3D11_BIND_DEPTH_STENCIL;
  winrt::com_ptr<ID3D11Texture2D> tex;
  winrt::check_hresult(device_->CreateTexture2D(&td, nullptr, tex.put()));
  Depth d;
  d.w = w, d.h = h;
  winrt::check_hresult(device_->CreateDepthStencilView(tex.get(), nullptr, d.dsv.put()));
  depths_.push_back(d);
  return depths_.back().dsv.get();
}

ID3D11ShaderResourceView* Renderer::texture(const std::wstring& dir, const std::string& name, bool& missing) {
  missing = false;
  for (auto& t : textures_)
    if (t.first == name) return t.second.get();
  std::vector<uint32_t> px;
  UINT w = 0, h = 0;
  if (name == "white") {
    px = {0xffffffffu}, w = h = 1;
  } else if (name == "glow" || name == "ring") {  // made here: a soft round glow, and a thin bright ring
    w = h = 128;
    px.resize(size_t(w) * h);
    for (UINT y = 0; y < h; ++y)
      for (UINT x = 0; x < w; ++x) {
        float dx = (float(x) + 0.5f) / float(w) * 2 - 1, dy = (float(y) + 0.5f) / float(h) * 2 - 1;
        float r = std::sqrt(dx * dx + dy * dy), a;
        if (name == "glow") {
          a = std::max(0.0f, 1 - r);
          a = a * a * (0.35f + 0.65f * a);
        } else {
          float e = (r - 0.86f) / 0.06f;
          a = std::exp(-e * e) + 0.25f * std::exp(-((r - 0.86f) / 0.2f) * ((r - 0.86f) / 0.2f));
          a = std::min(1.0f, a);
        }
        // white, its strength in alpha too (Add multiplies by alpha); colour in linear light becomes sRGB here
        uint32_t c = uint32_t(std::lround(std::pow(std::clamp(a, 0.0f, 1.0f), 1 / 2.2f) * 255));
        uint32_t al = uint32_t(std::lround(std::clamp(a, 0.0f, 1.0f) * 255));
        px[size_t(y) * w + x] = (al << 24) | (c << 16) | (c << 8) | c;
      }
  } else {
    winrt::com_ptr<IWICImagingFactory> wic;
    winrt::com_ptr<IWICBitmapDecoder> dec;
    winrt::com_ptr<IWICBitmapFrameDecode> frame;
    winrt::com_ptr<IWICFormatConverter> conv;
    std::wstring path = dir + L"\\" + std::wstring(name.begin(), name.end());
    bool ok = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic.put()))) &&
              SUCCEEDED(wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                                       WICDecodeMetadataCacheOnDemand, dec.put())) &&
              SUCCEEDED(dec->GetFrame(0, frame.put())) && SUCCEEDED(wic->CreateFormatConverter(conv.put())) &&
              SUCCEEDED(conv->Initialize(frame.get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr,
                                         0, WICBitmapPaletteTypeCustom)) &&
              SUCCEEDED(conv->GetSize(&w, &h)) && w > 0 && h > 0 && w <= 8192 && h <= 8192;
    if (ok) {
      px.resize(size_t(w) * h);
      ok = SUCCEEDED(conv->CopyPixels(nullptr, w * 4, UINT(px.size() * 4), reinterpret_cast<BYTE*>(px.data())));
    }
    if (!ok) {
      missing = true;
      px = {0xff404040u}, w = h = 1;  // grey: the room still stands without it
    }
  }
  {  // its average colour, in linear light, weighted by how opaque it is (what a sign would cast)
    double sum[3] = {0, 0, 0}, wsum = 0;
    size_t step = std::max<size_t>(1, px.size() / 4096);
    for (size_t i = 0; i < px.size(); i += step) {
      uint32_t p = px[i];
      double a = ((p >> 24) & 255) / 255.0;
      for (int k = 0; k < 3; ++k) sum[k] += std::pow(((p >> (8 * k)) & 255) / 255.0, 2.2) * a;
      wsum += a;
    }
    std::array<float, 3> avg{};
    for (int k = 0; k < 3; ++k) avg[k] = wsum > 0 ? float(sum[k] / wsum) : 0.f;
    averages_[name] = avg;
  }
  winrt::com_ptr<ID3D11ShaderResourceView> srv = upload_mipped(px, w, h);
  textures_.emplace_back(name, srv);
  return srv.get();
}

// Full mips, made on the card: walls and the city are seen from far off and at grazing angles.
winrt::com_ptr<ID3D11ShaderResourceView> Renderer::upload_mipped(const std::vector<uint32_t>& px, UINT w, UINT h) {
  D3D11_TEXTURE2D_DESC td{};
  td.Width = w, td.Height = h, td.MipLevels = 0, td.ArraySize = 1;
  td.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
  td.SampleDesc.Count = 1;
  td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
  td.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
  winrt::com_ptr<ID3D11Texture2D> tex;
  winrt::check_hresult(device_->CreateTexture2D(&td, nullptr, tex.put()));
  ctx_->UpdateSubresource(tex.get(), 0, nullptr, px.data(), w * 4, 0);
  winrt::com_ptr<ID3D11ShaderResourceView> srv;
  winrt::check_hresult(device_->CreateShaderResourceView(tex.get(), nullptr, srv.put()));
  ctx_->GenerateMips(srv.get());
  return srv;
}

// A body's own picture (a model material's: a PNG or JPEG inside it, or a file beside it); null if it can't be read.
winrt::com_ptr<ID3D11ShaderResourceView> Renderer::body_image(const std::vector<uint8_t>& bytes, const std::string& file) {
  winrt::com_ptr<IWICImagingFactory> wic;
  winrt::com_ptr<IWICStream> stream;
  winrt::com_ptr<IWICBitmapDecoder> dec;
  winrt::com_ptr<IWICBitmapFrameDecode> frame;
  winrt::com_ptr<IWICFormatConverter> conv;
  UINT w = 0, h = 0;
  bool ok = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic.put())));
  if (ok && !bytes.empty()) {
    ok = SUCCEEDED(wic->CreateStream(stream.put())) &&
         SUCCEEDED(stream->InitializeFromMemory(const_cast<BYTE*>(bytes.data()), DWORD(bytes.size()))) &&
         SUCCEEDED(wic->CreateDecoderFromStream(stream.get(), nullptr, WICDecodeMetadataCacheOnDemand, dec.put()));
  } else if (ok && !file.empty()) {
    int n = MultiByteToWideChar(CP_UTF8, 0, file.c_str(), -1, nullptr, 0);
    std::wstring wf(size_t(std::max(n, 1)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, file.c_str(), -1, wf.data(), n);
    ok = SUCCEEDED(wic->CreateDecoderFromFilename(wf.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, dec.put()));
  } else {
    ok = false;
  }
  ok = ok && SUCCEEDED(dec->GetFrame(0, frame.put())) && SUCCEEDED(wic->CreateFormatConverter(conv.put())) &&
       SUCCEEDED(conv->Initialize(frame.get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0,
                                  WICBitmapPaletteTypeCustom)) &&
       SUCCEEDED(conv->GetSize(&w, &h)) && w > 0 && h > 0 && w <= 8192 && h <= 8192;
  std::vector<uint32_t> px;
  if (ok) {
    px.resize(size_t(w) * h);
    ok = SUCCEEDED(conv->CopyPixels(nullptr, w * 4, UINT(px.size() * 4), reinterpret_cast<BYTE*>(px.data())));
  }
  if (!ok) return nullptr;
  return upload_mipped(px, w, h);
}

int Renderer::set_scene(const Scene* scene, const std::wstring& asset_dir) {
  scene_vb_ = nullptr, scene_ib_ = nullptr;
  scene_draws_.clear();
  scene_indices_ = 0;
  if (!scene || scene->indices.empty()) return 0;
  D3D11_BUFFER_DESC bd{};
  bd.Usage = D3D11_USAGE_IMMUTABLE;
  bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
  bd.ByteWidth = UINT(scene->vertices.size() * sizeof(SceneVertex));
  D3D11_SUBRESOURCE_DATA sd{scene->vertices.data()};
  winrt::check_hresult(device_->CreateBuffer(&bd, &sd, scene_vb_.put()));
  bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
  bd.ByteWidth = UINT(scene->indices.size() * sizeof(uint32_t));
  sd.pSysMem = scene->indices.data();
  winrt::check_hresult(device_->CreateBuffer(&bd, &sd, scene_ib_.put()));
  int missing = 0;
  // Lit first (they fill the depth), then what glows, then the neon added over it.
  for (Shade pass : {Shade::Lit, Shade::Glow, Shade::Add})
    for (auto& b : scene->batches) {
      if (b.shade != pass || b.count == 0) continue;
      bool miss = false;
      SceneDraw d;
      d.srv = texture(asset_dir, b.texture, miss);
      missing += miss ? 1 : 0;
      d.shade = b.shade;
      d.tint[0] = b.tint[0], d.tint[1] = b.tint[1], d.tint[2] = b.tint[2], d.tint[3] = b.strength;
      d.first = b.first, d.count = b.count;
      scene_draws_.push_back(d);
    }
  memset(scene_lights_, 0, sizeof scene_lights_);
  scene_light_count_ = int(std::min<size_t>(scene->lights.size(), 8));
  all_lights_ = scene->lights;
  float* L = scene_lights_;
  L[0] = scene->ambient[0], L[1] = scene->ambient[1], L[2] = scene->ambient[2], L[3] = float(scene_light_count_);
  L[4] = scene->ground[0], L[5] = scene->ground[1], L[6] = scene->ground[2], L[7] = scene->fog_density;
  L[8] = scene->sun_dir.x, L[9] = scene->sun_dir.y, L[10] = scene->sun_dir.z;
  L[12] = scene->sun[0], L[13] = scene->sun[1], L[14] = scene->sun[2];
  L[16] = scene->fog[0], L[17] = scene->fog[1], L[18] = scene->fog[2];
  for (int i = 0; i < scene_light_count_; ++i) {
    auto& l = scene->lights[i];
    float* p = &L[20 + i * 4];
    p[0] = l.pos.x, p[1] = l.pos.y, p[2] = l.pos.z, p[3] = l.radius;
    float* c = &L[20 + 32 + i * 4];
    c[0] = l.rgb[0], c[1] = l.rgb[1], c[2] = l.rgb[2];
  }
  scene_indices_ = UINT(scene->indices.size());
  return missing;
}

void Renderer::draw_scene(Vec3 eye) {
  UINT stride = sizeof(SceneVertex), offset = 0;
  ID3D11Buffer* vb = scene_vb_.get();
  ctx_->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
  ctx_->IASetIndexBuffer(scene_ib_.get(), DXGI_FORMAT_R32_UINT, 0);
  ctx_->IASetInputLayout(scene_layout_.get());
  ctx_->VSSetShader(vs_scene_.get(), nullptr, 0);
  ctx_->PSSetShader(ps_scene_.get(), nullptr, 0);
  float cb[4 * 23];
  memcpy(cb, scene_lights_, sizeof scene_lights_);
  // The 8 lights that matter most here: the nearest, for their reach.
  if (all_lights_.size() > 8) {
    std::vector<std::pair<float, size_t>> by;
    by.reserve(all_lights_.size());
    for (size_t i = 0; i < all_lights_.size(); ++i)
      by.push_back({length(all_lights_[i].pos - eye) - all_lights_[i].radius, i});
    std::partial_sort(by.begin(), by.begin() + 8, by.end());
    for (int i = 0; i < 8; ++i) {
      auto& l = all_lights_[by[i].second];
      float* p = &cb[20 + i * 4];
      p[0] = l.pos.x, p[1] = l.pos.y, p[2] = l.pos.z, p[3] = l.radius;
      float* c = &cb[20 + 32 + i * 4];
      c[0] = l.rgb[0], c[1] = l.rgb[1], c[2] = l.rgb[2], c[3] = 0;
    }
  }
  for (auto& d : scene_draws_) {
    float* t = &cb[20 + 64];
    t[0] = d.tint[0], t[1] = d.tint[1], t[2] = d.tint[2], t[3] = d.tint[3];
    t[4] = d.shade == Shade::Lit ? 0.f : d.shade == Shade::Glow ? 1.f : 2.f, t[5] = t[6] = t[7] = 0;
    D3D11_MAPPED_SUBRESOURCE m;
    ctx_->Map(cb_scene_.get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m);
    memcpy(m.pData, cb, sizeof cb);
    ctx_->Unmap(cb_scene_.get(), 0);
    if (d.shade == Shade::Lit) {
      ctx_->OMSetBlendState(nullptr, nullptr, 0xffffffff);
      ctx_->OMSetDepthStencilState(ds_write_.get(), 0);
    } else if (d.shade == Shade::Glow) {
      ctx_->OMSetBlendState(blend_.get(), nullptr, 0xffffffff);
      ctx_->OMSetDepthStencilState(ds_write_.get(), 0);
    } else {
      ctx_->OMSetBlendState(add_.get(), nullptr, 0xffffffff);
      ctx_->OMSetDepthStencilState(ds_test_.get(), 0);
    }
    ctx_->PSSetShaderResources(1, 1, &d.srv);
    ctx_->DrawIndexed(d.count, d.first, 0);
  }
  memcpy(scene_cb_, cb, sizeof cb);
  ID3D11ShaderResourceView* none = nullptr;
  ctx_->PSSetShaderResources(1, 1, &none);
  ctx_->IASetInputLayout(nullptr);
  ID3D11Buffer* nb = nullptr;
  ctx_->IASetVertexBuffers(0, 1, &nb, &stride, &offset);
}

void Renderer::draw_beams(const std::vector<Beam>& beams, bool behind) {
  D3D11_MAPPED_SUBRESOURCE m;
  ctx_->OMSetBlendState(blend_.get(), nullptr, 0xffffffff);
  ctx_->VSSetShader(vs_beam_.get(), nullptr, 0);
  ctx_->PSSetShader(ps_beam_.get(), nullptr, 0);
  for (auto& b : beams) {
    if (b.behind != behind) continue;
    ItemCB ic{{b.from.x, b.from.y, b.from.z, 0},
              {b.to.x, b.to.y, b.to.z, 0},
              {b.width, 0, 0, 0},
              {b.rgba[0], b.rgba[1], b.rgba[2], b.rgba[3]},
              {}};
    ctx_->Map(cb_panel_.get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m);
    memcpy(m.pData, &ic, sizeof ic);
    ctx_->Unmap(cb_panel_.get(), 0);
    ctx_->Draw(6, 0);
  }
}

void Renderer::draw_dot(ID3D11RenderTargetView* rtv, UINT size) {
  float clear[4] = {0, 0, 0, 0};
  ctx_->ClearRenderTargetView(rtv, clear);
  ctx_->OMSetRenderTargets(1, &rtv, nullptr);
  D3D11_VIEWPORT vp{0, 0, float(size), float(size), 0, 1};
  ctx_->RSSetViewports(1, &vp);
  ctx_->RSSetState(raster_.get());
  ctx_->OMSetBlendState(nullptr, nullptr, 0xffffffff);
  ctx_->IASetInputLayout(nullptr);
  ctx_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  ctx_->VSSetShader(vs_full_.get(), nullptr, 0);
  ctx_->PSSetShader(ps_dot_.get(), nullptr, 0);
  ctx_->Draw(3, 0);
}

void Renderer::blit(ID3D11ShaderResourceView* srv, ID3D11RenderTargetView* rtv, UINT w, UINT h) {
  ctx_->OMSetRenderTargets(1, &rtv, nullptr);
  D3D11_VIEWPORT vp{0, 0, float(w), float(h), 0, 1};
  ctx_->RSSetViewports(1, &vp);
  ctx_->RSSetState(raster_.get());
  ctx_->OMSetBlendState(nullptr, nullptr, 0xffffffff);
  ctx_->IASetInputLayout(nullptr);
  ctx_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  ctx_->VSSetShader(vs_full_.get(), nullptr, 0);
  ctx_->PSSetShader(ps_blit_.get(), nullptr, 0);
  ID3D11SamplerState* smp = sampler_.get();
  ctx_->PSSetSamplers(0, 1, &smp);
  ctx_->PSSetShaderResources(0, 1, &srv);
  ctx_->Draw(3, 0);
  ID3D11ShaderResourceView* none = nullptr;
  ctx_->PSSetShaderResources(0, 1, &none);
}

void Renderer::present(UINT sync_interval) {
  if (swap_) swap_->Present(sync_interval, 0);
}

std::array<float, 3> Renderer::average_colour(const std::wstring& asset_dir, const std::string& name) {
  bool miss = false;
  texture(asset_dir, name, miss);
  auto it = averages_.find(name);
  return it == averages_.end() ? std::array<float, 3>{0.5f, 0.5f, 0.5f} : it->second;
}

void Renderer::set_body(int slot, const std::vector<uint32_t>* indices, const std::vector<BodyRange>& ranges,
                        size_t vertices) {
  BodyDraw& d = bodies_[slot];
  d = BodyDraw{};
  d.ranges = ranges;
  // solid first, then what shines, then the glass over it all
  std::stable_sort(d.ranges.begin(), d.ranges.end(), [](const BodyRange& a, const BodyRange& b) {
    auto rank = [](Shade s) { return s == Shade::Lit ? 0 : s == Shade::Glow ? 1 : 2; };
    return rank(a.shade) < rank(b.shade);
  });
  d.patterns.resize(d.ranges.size());
  d.images.resize(d.ranges.size());
  for (size_t i = 0; i < d.ranges.size(); ++i) {
    const BodyRange& r = d.ranges[i];
    if (r.pattern_size <= 0 && (!r.image.empty() || !r.image_file.empty())) {  // (one picture, for every range wearing it)
      for (size_t j = 0; j < i && !d.images[i]; ++j)
        if (d.images[j] && d.ranges[j].image == r.image && d.ranges[j].image_file == r.image_file) d.images[i] = d.images[j];
      if (!d.images[i]) d.images[i] = body_image(r.image, r.image_file);
    }
    if (r.pattern_size <= 0 || r.pattern.size() != size_t(r.pattern_size) * r.pattern_size * 4) continue;
    D3D11_TEXTURE2D_DESC td{};
    td.Width = td.Height = UINT(r.pattern_size);
    td.MipLevels = 1, td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA px{r.pattern.data(), UINT(r.pattern_size * 4)};
    winrt::com_ptr<ID3D11Texture2D> tex;
    winrt::check_hresult(device_->CreateTexture2D(&td, &px, tex.put()));
    winrt::check_hresult(device_->CreateShaderResourceView(tex.get(), nullptr, d.patterns[i].put()));
  }
  if (!indices || indices->empty() || !vertices) return;
  D3D11_BUFFER_DESC bd{};
  bd.Usage = D3D11_USAGE_IMMUTABLE;
  bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
  bd.ByteWidth = UINT(indices->size() * 4);
  D3D11_SUBRESOURCE_DATA sd{indices->data()};
  winrt::check_hresult(device_->CreateBuffer(&bd, &sd, d.ib.put()));
  bd.Usage = D3D11_USAGE_DYNAMIC;
  bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
  bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
  bd.ByteWidth = UINT(vertices * sizeof(SceneVertex));
  winrt::check_hresult(device_->CreateBuffer(&bd, nullptr, d.vb.put()));
}

void Renderer::update_body(int slot, const std::vector<SceneVertex>& v) {
  BodyDraw& d = bodies_[slot];
  if (!d.vb || v.empty()) return;
  D3D11_MAPPED_SUBRESOURCE m;
  if (FAILED(ctx_->Map(d.vb.get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return;
  memcpy(m.pData, v.data(), v.size() * sizeof(SceneVertex));
  ctx_->Unmap(d.vb.get(), 0);
  d.ready = true;
}

void Renderer::draw_body(int slot) {
  BodyDraw& d = bodies_[slot];
  UINT stride = sizeof(SceneVertex), offset = 0;
  ID3D11Buffer* vb = d.vb.get();
  ctx_->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
  ctx_->IASetIndexBuffer(d.ib.get(), DXGI_FORMAT_R32_UINT, 0);
  ctx_->IASetInputLayout(scene_layout_.get());
  ctx_->VSSetShader(vs_scene_.get(), nullptr, 0);
  ctx_->PSSetShader(ps_scene_.get(), nullptr, 0);
  ctx_->OMSetBlendState(nullptr, nullptr, 0xffffffff);
  ctx_->OMSetDepthStencilState(ds_write_.get(), 0);
  float cb[4 * 23];
  memcpy(cb, scene_cb_, sizeof cb);
  if (!has_scene()) {  // the plain grid: a soft light from all round, no haze
    memset(cb, 0, sizeof cb);
    cb[0] = 0.55f, cb[1] = 0.55f, cb[2] = 0.6f, cb[4] = 0.25f, cb[5] = 0.25f, cb[6] = 0.28f;
    cb[8] = 0.3f, cb[9] = 0.8f, cb[10] = 0.5f, cb[12] = 0.4f, cb[13] = 0.4f, cb[14] = 0.4f;
  }
  bool miss = false;
  ID3D11ShaderResourceView* white = texture(L"", "white", miss);
  ID3D11SamplerState* point = point_wrap_.get();
  ctx_->PSSetSamplers(1, 1, &point);
  for (size_t i = 0; i < d.ranges.size(); ++i) {
    const BodyRange& r = d.ranges[i];
    ID3D11ShaderResourceView* srv = d.patterns[i] ? d.patterns[i].get() : d.images[i] ? d.images[i].get() : white;
    ctx_->PSSetShaderResources(1, 1, &srv);
    ID3D11SamplerState* sm = d.patterns[i] ? point_wrap_.get() : wrap_.get();  // (a pattern's texels square, as RZ's)
    ctx_->PSSetSamplers(1, 1, &sm);
    float* t = &cb[20 + 64];
    t[0] = r.rgb[0], t[1] = r.rgb[1], t[2] = r.rgb[2], t[3] = r.strength;
    t[4] = r.shade == Shade::Lit ? 0.f : r.shade == Shade::Glow ? 1.f : 2.f, t[5] = t[6] = t[7] = 0;
    D3D11_MAPPED_SUBRESOURCE m;
    ctx_->Map(cb_scene_.get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m);
    memcpy(m.pData, cb, sizeof cb);
    ctx_->Unmap(cb_scene_.get(), 0);
    if (r.shade == Shade::Lit) {
      ctx_->OMSetBlendState(nullptr, nullptr, 0xffffffff);
      ctx_->OMSetDepthStencilState(ds_write_.get(), 0);
    } else if (r.shade == Shade::Glow) {
      ctx_->OMSetBlendState(blend_.get(), nullptr, 0xffffffff);
      ctx_->OMSetDepthStencilState(ds_write_.get(), 0);
    } else {
      ctx_->OMSetBlendState(add_.get(), nullptr, 0xffffffff);
      ctx_->OMSetDepthStencilState(ds_test_.get(), 0);
    }
    ctx_->DrawIndexed(r.count, r.first, 0);
  }
  ctx_->OMSetBlendState(nullptr, nullptr, 0xffffffff);
  ctx_->OMSetDepthStencilState(ds_write_.get(), 0);
  ID3D11ShaderResourceView* none = nullptr;
  ctx_->PSSetShaderResources(1, 1, &none);
  ID3D11SamplerState* wrap = wrap_.get();
  ctx_->PSSetSamplers(1, 1, &wrap);
  ctx_->IASetInputLayout(nullptr);
  ID3D11Buffer* nb = nullptr;
  ctx_->IASetVertexBuffers(0, 1, &nb, &stride, &offset);
}

void Renderer::set_crowd(const std::vector<uint32_t>& indices, const std::vector<std::array<float, 4>>& colours,
                         const std::vector<std::pair<uint32_t, uint32_t>>& ranges,
                         const std::vector<std::vector<SceneVertex>>& frames, int body) {
  if (body < 0 || body > 255) return;
  if (body >= (int)crowd_.size()) crowd_.resize(size_t(body) + 1);
  CrowdBody& cb = crowd_[size_t(body)];
  cb = CrowdBody{};
  cb.colours = colours;
  cb.ranges = ranges;
  if (indices.empty() || frames.empty()) return;
  D3D11_BUFFER_DESC bd{};
  bd.Usage = D3D11_USAGE_IMMUTABLE;
  bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
  bd.ByteWidth = UINT(indices.size() * 4);
  D3D11_SUBRESOURCE_DATA sd{indices.data()};
  winrt::check_hresult(device_->CreateBuffer(&bd, &sd, cb.ib.put()));
  cb.bytes = bd.ByteWidth;
  bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
  for (auto& f : frames) {
    if (f.empty()) continue;
    bd.ByteWidth = UINT(f.size() * sizeof(SceneVertex));
    D3D11_SUBRESOURCE_DATA vd{f.data()};
    winrt::com_ptr<ID3D11Buffer> vb;
    winrt::check_hresult(device_->CreateBuffer(&bd, &vd, vb.put()));
    cb.vbs.push_back(vb);
    cb.bytes += bd.ByteWidth;
  }
}

size_t Renderer::crowd_bytes() const {
  size_t n = 0;
  for (auto& b : crowd_) n += b.bytes;
  return n;
}

void Renderer::draw_crowd(const View& v) {
  UINT stride = sizeof(SceneVertex), offset = 0;
  ctx_->IASetInputLayout(scene_layout_.get());
  ctx_->VSSetShader(vs_crowd_.get(), nullptr, 0);
  ctx_->PSSetShader(ps_crowd_.get(), nullptr, 0);
  ID3D11Buffer* ccb = cb_crowd_.get();
  ctx_->VSSetConstantBuffers(3, 1, &ccb);
  ctx_->PSSetConstantBuffers(3, 1, &ccb);
  ctx_->OMSetBlendState(nullptr, nullptr, 0xffffffff);
  ctx_->OMSetDepthStencilState(ds_write_.get(), 0);
  float cb[4 * 23];
  memcpy(cb, scene_cb_, sizeof cb);
  if (!has_scene()) {  // the plain grid: as draw_body lights it
    memset(cb, 0, sizeof cb);
    cb[0] = 0.55f, cb[1] = 0.55f, cb[2] = 0.6f, cb[4] = 0.25f, cb[5] = 0.25f, cb[6] = 0.28f;
    cb[8] = 0.3f, cb[9] = 0.8f, cb[10] = 0.5f, cb[12] = 0.4f, cb[13] = 0.4f, cb[14] = 0.4f;
  }
  bool miss = false;
  ID3D11ShaderResourceView* white = texture(L"", "white", miss);
  ctx_->PSSetShaderResources(1, 1, &white);
  for (auto& m : crowd_members_) {
    if (m.fade <= 0.02f) continue;
    // Far off, or behind the eye (allowing for its size): not drawn.
    Vec3 mid = m.feet + Vec3{0, 0.9f, 0}, to = mid - v.pos;
    if (dot(to, to) > 70.0f * 70.0f || dot(to, v.fwd) < -1.2f) continue;
    const CrowdBody& body = m.body > 0 && m.body < (int)crowd_.size() && !crowd_[m.body].vbs.empty() ? crowd_[m.body] : crowd_[0];
    ID3D11Buffer* vb = body.vbs[size_t(std::clamp(m.frame, 0, int(body.vbs.size()) - 1))].get();
    ctx_->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
    ctx_->IASetIndexBuffer(body.ib.get(), DXGI_FORMAT_R32_UINT, 0);
    // Frames face as yaw 0; this one turns by -yaw round y (as Body places itself: qy(pi - yaw)).
    Quat q = quat_axis_angle({0, 1, 0}, -m.yaw);
    Vec3 ex = rotate(q, {1, 0, 0}), ey = rotate(q, {0, 1, 0}), ez = rotate(q, {0, 0, 1});
    float rows[16] = {ex.x, ey.x, ez.x, m.feet.x, ex.y, ey.y, ez.y, m.feet.y, ex.z, ey.z, ez.z, m.feet.z,
                      std::clamp(m.fade, 0.0f, 1.0f), 0, 0, 0};
    D3D11_MAPPED_SUBRESOURCE mp;
    ctx_->Map(cb_crowd_.get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mp);
    memcpy(mp.pData, rows, sizeof rows);
    ctx_->Unmap(cb_crowd_.get(), 0);
    for (size_t i = 0; i < body.ranges.size() && i < body.colours.size(); ++i) {
      float* t = &cb[20 + 64];
      const auto& c = body.colours[i];
      for (int k = 0; k < 3; ++k) t[k] = c[k] + (m.tint[k] * (0.35f + 0.65f * c[k]) - c[k]) * m.tint_mix;
      t[3] = 1, t[4] = 0, t[5] = t[6] = t[7] = 0;
      D3D11_MAPPED_SUBRESOURCE ms;
      ctx_->Map(cb_scene_.get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms);
      memcpy(ms.pData, cb, sizeof cb);
      ctx_->Unmap(cb_scene_.get(), 0);
      ctx_->DrawIndexed(body.ranges[i].second, body.ranges[i].first, 0);
    }
  }
  ID3D11ShaderResourceView* none = nullptr;
  ctx_->PSSetShaderResources(1, 1, &none);
  ctx_->IASetInputLayout(nullptr);
  ID3D11Buffer* nb = nullptr;
  ctx_->IASetVertexBuffers(0, 1, &nb, &stride, &offset);
}

}  // namespace fi
