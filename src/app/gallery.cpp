// The gallery (see gallery.h): Hydrus asked over WinHTTP on a few threads of its own, pictures decoded there with
// WIC, videos played by Media Foundation's media engine into textures of ours.
#include "app/gallery.h"

#include <unknwn.h>
#include <mfapi.h>
#include <mfmediaengine.h>
#include <wincodec.h>
#include <winhttp.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>

#include "common/desktop.h"

namespace fi {

// ---------------------------------------------------------------------------------------------------------------
// Pictures, decoded with WIC (on the pool's threads).
namespace {

constexpr COLORREF kBack = RGB(22, 18, 32), kSide = RGB(30, 25, 44), kText = RGB(240, 232, 255),
                   kDim = RGB(170, 160, 195), kAccent = RGB(255, 170, 110), kTile = RGB(34, 28, 48);

struct Image {
  int w = 0, h = 0;
  std::vector<uint32_t> px;  // RGBA (R in the low byte), straight alpha
};

winrt::com_ptr<IWICImagingFactory> wic_factory() {
  winrt::com_ptr<IWICImagingFactory> f;
  CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(f.put()));
  return f;
}

winrt::com_ptr<IWICBitmapDecoder> decoder_of(IWICImagingFactory* wic, const std::string& bytes,
                                             winrt::com_ptr<IWICStream>& stream) {
  winrt::com_ptr<IWICBitmapDecoder> dec;
  if (!wic || bytes.empty()) return dec;
  if (FAILED(wic->CreateStream(stream.put())) ||
      FAILED(stream->InitializeFromMemory((BYTE*)bytes.data(), DWORD(bytes.size()))) ||
      FAILED(wic->CreateDecoderFromStream(stream.get(), nullptr, WICDecodeMetadataCacheOnDemand, dec.put())))
    dec = nullptr;
  return dec;
}

// A frame as RGBA, made no bigger than `max_side` on its longer side.
bool frame_pixels(IWICImagingFactory* wic, IWICBitmapSource* src, int max_side, Image& out) {
  UINT w = 0, h = 0;
  if (FAILED(src->GetSize(&w, &h)) || !w || !h) return false;
  winrt::com_ptr<IWICBitmapSource> from;
  from.copy_from(src);
  if (int(std::max(w, h)) > max_side) {
    float k = float(max_side) / float(std::max(w, h));
    UINT nw = std::max(1u, UINT(std::lround(w * k))), nh = std::max(1u, UINT(std::lround(h * k)));
    winrt::com_ptr<IWICBitmapScaler> sc;
    if (FAILED(wic->CreateBitmapScaler(sc.put())) || FAILED(sc->Initialize(src, nw, nh, WICBitmapInterpolationModeFant)))
      return false;
    from = sc;
    w = nw, h = nh;
  }
  winrt::com_ptr<IWICFormatConverter> conv;
  if (FAILED(wic->CreateFormatConverter(conv.put())) ||
      FAILED(conv->Initialize(from.get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0,
                              WICBitmapPaletteTypeCustom)))
    return false;
  out.w = int(w), out.h = int(h);
  out.px.assign(size_t(w) * h, 0);
  return SUCCEEDED(conv->CopyPixels(nullptr, w * 4, UINT(out.px.size() * 4), (BYTE*)out.px.data()));
}

bool decode_still(const std::string& bytes, int max_side, Image& out) {
  auto wic = wic_factory();
  winrt::com_ptr<IWICStream> stream;
  auto dec = decoder_of(wic.get(), bytes, stream);
  winrt::com_ptr<IWICBitmapFrameDecode> frame;
  return dec && SUCCEEDED(dec->GetFrame(0, frame.put())) && frame_pixels(wic.get(), frame.get(), max_side, out);
}

// A gif's frames, each laid over what came before as a gif means them to be (where it says, and cleared away
// again when it says so), with how long each shows.
bool decode_gif(const std::string& bytes, int max_side, std::vector<Image>& frames, std::vector<int>& delays) {
  auto wic = wic_factory();
  winrt::com_ptr<IWICStream> stream;
  auto dec = decoder_of(wic.get(), bytes, stream);
  UINT n = 0;
  if (!dec || FAILED(dec->GetFrameCount(&n)) || n == 0) return false;
  n = std::min(n, 400u);
  // The canvas: the gif's own size.
  UINT cw = 0, ch = 0;
  winrt::com_ptr<IWICMetadataQueryReader> meta;
  if (SUCCEEDED(dec->GetMetadataQueryReader(meta.put()))) {
    PROPVARIANT v;
    PropVariantInit(&v);
    if (SUCCEEDED(meta->GetMetadataByName(L"/logscrdesc/Width", &v)) && v.vt == VT_UI2) cw = v.uiVal;
    PropVariantClear(&v);
    if (SUCCEEDED(meta->GetMetadataByName(L"/logscrdesc/Height", &v)) && v.vt == VT_UI2) ch = v.uiVal;
    PropVariantClear(&v);
  }
  std::vector<uint32_t> canvas;
  for (UINT i = 0; i < n; ++i) {
    winrt::com_ptr<IWICBitmapFrameDecode> f;
    if (FAILED(dec->GetFrame(i, f.put()))) break;
    Image part;
    if (!frame_pixels(wic.get(), f.get(), 1 << 14, part)) break;
    UINT left = 0, top = 0, delay = 10, dispose = 0;
    winrt::com_ptr<IWICMetadataQueryReader> fm;
    if (SUCCEEDED(f->GetMetadataQueryReader(fm.put()))) {
      PROPVARIANT v;
      PropVariantInit(&v);
      if (SUCCEEDED(fm->GetMetadataByName(L"/imgdesc/Left", &v)) && v.vt == VT_UI2) left = v.uiVal;
      PropVariantClear(&v);
      if (SUCCEEDED(fm->GetMetadataByName(L"/imgdesc/Top", &v)) && v.vt == VT_UI2) top = v.uiVal;
      PropVariantClear(&v);
      if (SUCCEEDED(fm->GetMetadataByName(L"/grctlext/Delay", &v)) && v.vt == VT_UI2) delay = v.uiVal;
      PropVariantClear(&v);
      if (SUCCEEDED(fm->GetMetadataByName(L"/grctlext/Disposal", &v)) && v.vt == VT_UI1) dispose = v.bVal;
      PropVariantClear(&v);
    }
    if (!cw || !ch) cw = UINT(part.w), ch = UINT(part.h);
    if (canvas.empty()) canvas.assign(size_t(cw) * ch, 0);
    std::vector<uint32_t> before = canvas;
    for (int y = 0; y < part.h; ++y)
      for (int x = 0; x < part.w; ++x) {
        UINT cx = left + UINT(x), cy = top + UINT(y);
        if (cx >= cw || cy >= ch) continue;
        uint32_t p = part.px[size_t(y) * part.w + x];
        if ((p >> 24) >= 128) canvas[size_t(cy) * cw + cx] = p | 0xff000000u;
      }
    // This frame as it shows, scaled down if it must be.
    Image shown;
    shown.w = int(cw), shown.h = int(ch), shown.px = canvas;
    if (int(std::max(cw, ch)) > max_side) {
      winrt::com_ptr<IWICBitmap> bmp;
      Image scaled;
      if (SUCCEEDED(wic->CreateBitmapFromMemory(cw, ch, GUID_WICPixelFormat32bppRGBA, cw * 4, UINT(canvas.size() * 4),
                                                (BYTE*)canvas.data(), bmp.put())) &&
          frame_pixels(wic.get(), bmp.get(), max_side, scaled))
        shown = std::move(scaled);
    }
    frames.push_back(std::move(shown));
    delays.push_back(std::clamp(int(delay) * 10, 20, 5000));
    if (dispose == 2) {  // back to nothing where it was
      for (int y = 0; y < part.h; ++y)
        for (int x = 0; x < part.w; ++x) {
          UINT cx = left + UINT(x), cy = top + UINT(y);
          if (cx < cw && cy < ch) canvas[size_t(cy) * cw + cx] = 0;
        }
    } else if (dispose == 3) {  // back to what was there before it
      canvas = std::move(before);
    }
  }
  return !frames.empty();
}

// A thumbnail fitted into the browser's box, laid over the tile's colour, as GDI's BGRA.
bool decode_thumb(const std::string& bytes, int box, int& w, int& h, std::vector<uint32_t>& bgra) {
  Image im;
  if (!decode_still(bytes, box, im)) return false;
  w = im.w, h = im.h;
  bgra.resize(im.px.size());
  const int tr = int(kTile & 255), tg = int((kTile >> 8) & 255), tb = int((kTile >> 16) & 255);
  for (size_t i = 0; i < im.px.size(); ++i) {
    uint32_t p = im.px[i];
    int a = int(p >> 24), r = int(p & 255), g = int((p >> 8) & 255), b = int((p >> 16) & 255);
    r = (r * a + tr * (255 - a)) / 255, g = (g * a + tg * (255 - a)) / 255, b = (b * a + tb * (255 - a)) / 255;
    bgra[i] = 0xff000000u | (uint32_t(r) << 16) | (uint32_t(g) << 8) | uint32_t(b);
  }
  return true;
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// Asking Hydrus: a few threads, each with its own WinHTTP session. A job's `work` runs there after the answer
// arrives (decoding, say); its `done` runs on the room's thread, from Gallery::tick.
struct HydrusReply {
  int status = 0;  // HTTP status; 0: Hydrus didn't answer at all
  std::string body, error;
  Image image;
  std::vector<Image> frames;
  std::vector<int> delays;
  int thumb_w = 0, thumb_h = 0;
  std::vector<uint32_t> thumb;
};
struct HydrusJob {
  std::string method = "GET", path, body;
  std::function<void(HydrusReply&)> work;
  std::function<void(HydrusReply&)> done;
  bool thumb = false;  // dropped when the browser moves on (see drop_thumbs)
};

class HydrusPool {
 public:
  HydrusPool(int threads) {
    for (int i = 0; i < threads; ++i) threads_.emplace_back([this] { run(); });
  }
  ~HydrusPool() {
    {
      std::lock_guard<std::mutex> l(m_);
      quit_ = true;
    }
    cv_.notify_all();
    for (auto& t : threads_) t.join();
  }
  void set_target(const HydrusAddress& a, const std::string& key) {
    std::lock_guard<std::mutex> l(m_);
    addr_ = a, key_ = key;
  }
  void add(HydrusJob j, bool first = false) {
    {
      std::lock_guard<std::mutex> l(m_);
      if (first) jobs_.push_front(std::move(j));
      else jobs_.push_back(std::move(j));
    }
    cv_.notify_one();
  }
  // Thumbnails not fetched yet, taken off the queue: their `done`s, to be told so (status -1).
  void drop_thumbs(std::vector<std::function<void(HydrusReply&)>>& dropped) {
    std::lock_guard<std::mutex> l(m_);
    for (auto it = jobs_.begin(); it != jobs_.end();)
      if (it->thumb) {
        dropped.push_back(std::move(it->done));
        it = jobs_.erase(it);
      } else {
        ++it;
      }
  }
  void finished(std::vector<std::pair<HydrusReply, std::function<void(HydrusReply&)>>>& out) {
    std::lock_guard<std::mutex> l(m_);
    out.swap(done_);
  }

 private:
  void run() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);  // for WIC
    HINTERNET session = WinHttpOpen(L"FullImmersion/1", WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME,
                                    WINHTTP_NO_PROXY_BYPASS, 0);
    if (session) WinHttpSetTimeouts(session, 3000, 3000, 15000, 60000);
    for (;;) {
      HydrusJob j;
      HydrusAddress a;
      std::string key;
      {
        std::unique_lock<std::mutex> l(m_);
        cv_.wait(l, [&] { return quit_ || !jobs_.empty(); });
        if (quit_) break;
        j = std::move(jobs_.front());
        jobs_.pop_front();
        a = addr_, key = key_;
      }
      HydrusReply r;
      ask(session, a, key, j, r);
      if (j.work && r.status == 200) j.work(r);
      std::lock_guard<std::mutex> l(m_);
      done_.emplace_back(std::move(r), std::move(j.done));
    }
    if (session) WinHttpCloseHandle(session);
    CoUninitialize();
  }
  static void ask(HINTERNET session, const HydrusAddress& a, const std::string& key, const HydrusJob& j, HydrusReply& r) {
    if (!session) {
      r.error = "WinHTTP didn't start";
      return;
    }
    HINTERNET con = WinHttpConnect(session, widen(a.host).c_str(), INTERNET_PORT(a.port), 0);
    HINTERNET req = con ? WinHttpOpenRequest(con, widen(j.method).c_str(), widen(j.path).c_str(), nullptr,
                                             WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                             a.https ? WINHTTP_FLAG_SECURE : 0)
                        : nullptr;
    std::wstring headers;
    if (!key.empty()) headers += L"Hydrus-Client-API-Access-Key: " + widen(key) + L"\r\n";
    if (!j.body.empty()) headers += L"Content-Type: application/json\r\n";
    bool ok = req && WinHttpSendRequest(req, headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(),
                                        headers.empty() ? 0 : DWORD(-1), (void*)j.body.data(), DWORD(j.body.size()),
                                        DWORD(j.body.size()), 0) &&
              WinHttpReceiveResponse(req, nullptr);
    if (ok) {
      DWORD status = 0, size = sizeof status;
      WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                          &status, &size, WINHTTP_NO_HEADER_INDEX);
      r.status = int(status);
      for (;;) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(req, &avail) || avail == 0) break;
        size_t at = r.body.size();
        r.body.resize(at + avail);
        DWORD got = 0;
        if (!WinHttpReadData(req, r.body.data() + at, avail, &got)) {
          r.body.resize(at);
          break;
        }
        r.body.resize(at + got);
        if (r.body.size() > (size_t(1) << 30)) break;  // a gigabyte: enough
      }
    } else {
      r.error = "no answer (error " + std::to_string(GetLastError()) + ")";
    }
    if (req) WinHttpCloseHandle(req);
    if (con) WinHttpCloseHandle(con);
  }

  std::mutex m_;
  std::condition_variable cv_;
  std::deque<HydrusJob> jobs_;
  std::vector<std::pair<HydrusReply, std::function<void(HydrusReply&)>>> done_;
  std::vector<std::thread> threads_;
  HydrusAddress addr_;
  std::string key_;
  bool quit_ = false;
};

// ---------------------------------------------------------------------------------------------------------------
// A video, played by Media Foundation's media engine on our device, its frames copied into a texture we draw.
namespace {

std::once_flag g_mf_once;
bool g_mf_ok = false;

struct EngineNotify : winrt::implements<EngineNotify, IMFMediaEngineNotify> {
  std::atomic<bool> error{false}, ready{false};
  HRESULT STDMETHODCALLTYPE EventNotify(DWORD event, DWORD_PTR, DWORD) override {
    if (event == MF_MEDIA_ENGINE_EVENT_ERROR) error = true;
    if (event == MF_MEDIA_ENGINE_EVENT_LOADEDMETADATA || event == MF_MEDIA_ENGINE_EVENT_CANPLAY) ready = true;
    return S_OK;
  }
};

}  // namespace

class VideoPlayer {
 public:
  VideoPlayer(ID3D11Device* device, const std::string& url, bool sound) {
    std::call_once(g_mf_once, [] { g_mf_ok = SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_FULL)); });
    if (!g_mf_ok) return;
    device_.copy_from(device);
    device->GetImmediateContext(ctx_.put());
    UINT token = 0;
    winrt::com_ptr<IMFMediaEngineClassFactory> factory;
    winrt::com_ptr<IMFAttributes> attrs;
    notify_ = winrt::make_self<EngineNotify>();
    bool ok = SUCCEEDED(MFCreateDXGIDeviceManager(&token, manager_.put())) &&
              SUCCEEDED(manager_->ResetDevice(device, token)) &&
              SUCCEEDED(CoCreateInstance(CLSID_MFMediaEngineClassFactory, nullptr, CLSCTX_INPROC_SERVER,
                                         IID_PPV_ARGS(factory.put()))) &&
              SUCCEEDED(MFCreateAttributes(attrs.put(), 3)) &&
              SUCCEEDED(attrs->SetUnknown(MF_MEDIA_ENGINE_DXGI_MANAGER, manager_.get())) &&
              SUCCEEDED(attrs->SetUnknown(MF_MEDIA_ENGINE_CALLBACK, notify_.get())) &&
              SUCCEEDED(attrs->SetUINT32(MF_MEDIA_ENGINE_VIDEO_OUTPUT_FORMAT, DXGI_FORMAT_B8G8R8A8_UNORM)) &&
              SUCCEEDED(factory->CreateInstance(0, attrs.get(), engine_.put()));
    if (!ok) {
      engine_ = nullptr;
      return;
    }
    engine_->SetLoop(TRUE);
    engine_->SetMuted(!sound);
    engine_->SetAutoPlay(TRUE);
    BSTR src = SysAllocString(widen(url).c_str());
    if (FAILED(engine_->SetSource(src))) engine_ = nullptr;
    SysFreeString(src);
  }
  ~VideoPlayer() {
    if (engine_) engine_->Shutdown();
  }
  bool failed() const { return !engine_ || notify_->error; }
  void set_sound(bool on) {
    if (engine_) engine_->SetMuted(!on);
  }
  // A new frame, if there is one, into our texture.
  void tick() {
    if (!engine_ || notify_->error) return;
    LONGLONG pts = 0;
    if (engine_->OnVideoStreamTick(&pts) != S_OK) return;
    DWORD w = 0, h = 0;
    if (FAILED(engine_->GetNativeVideoSize(&w, &h)) || !w || !h) return;
    // No bigger than 1920 across (or tall): plenty for a picture on a wall.
    float k = std::min(1.0f, 1920.0f / float(std::max(w, h)));
    UINT tw = std::max(2u, UINT(w * k)), th = std::max(2u, UINT(h * k));
    if (!target_ || tw != w_ || th != h_) {
      target_ = nullptr, shown_ = nullptr, srv_ = nullptr;
      D3D11_TEXTURE2D_DESC td{};
      td.Width = tw, td.Height = th, td.MipLevels = 1, td.ArraySize = 1, td.SampleDesc.Count = 1;
      td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
      td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
      if (FAILED(device_->CreateTexture2D(&td, nullptr, target_.put()))) return;
      td.Format = DXGI_FORMAT_B8G8R8A8_TYPELESS;  // drawn through an sRGB view, as the windows are
      td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
      if (FAILED(device_->CreateTexture2D(&td, nullptr, shown_.put()))) return;
      D3D11_SHADER_RESOURCE_VIEW_DESC vd{};
      vd.Format = DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
      vd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
      vd.Texture2D.MipLevels = 1;
      if (FAILED(device_->CreateShaderResourceView(shown_.get(), &vd, srv_.put()))) return;
      w_ = tw, h_ = th;
    }
    RECT dst{0, 0, LONG(w_), LONG(h_)};
    MFARGB black{0, 0, 0, 255};
    if (SUCCEEDED(engine_->TransferVideoFrame(target_.get(), nullptr, &dst, &black))) {
      ctx_->CopyResource(shown_.get(), target_.get());
      has_frame_ = true;
    }
  }
  ID3D11ShaderResourceView* picture() const { return has_frame_ ? srv_.get() : nullptr; }
  float aspect() const { return w_ ? float(h_) / float(w_) : 0; }

 private:
  winrt::com_ptr<ID3D11Device> device_;
  winrt::com_ptr<ID3D11DeviceContext> ctx_;
  winrt::com_ptr<IMFDXGIDeviceManager> manager_;
  winrt::com_ptr<IMFMediaEngine> engine_;
  winrt::com_ptr<EngineNotify> notify_;
  winrt::com_ptr<ID3D11Texture2D> target_, shown_;
  winrt::com_ptr<ID3D11ShaderResourceView> srv_;
  UINT w_ = 0, h_ = 0;
  bool has_frame_ = false;
};

// ---------------------------------------------------------------------------------------------------------------
// The gallery.
namespace {

std::string read_file(const std::wstring& path) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return {};
  std::stringstream s;
  s << f.rdbuf();
  return s.str();
}
void write_file(const std::wstring& path, const std::string& text) {
  std::wstring tmp = path + L".tmp";
  {
    std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
    f << text;
  }
  MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
}
std::string first_line(std::string s) {
  s = s.substr(0, s.find('\n'));
  return s.size() > 140 ? s.substr(0, 140) + "..." : s;
}

}  // namespace

Gallery::Gallery(ID3D11Device* device, std::wstring dir, Log log) : dir_(std::move(dir)), log_(std::move(log)) {
  device_.copy_from(device);
  device->GetImmediateContext(ctx_.put());
  pool_ = std::make_unique<HydrusPool>(4);
  load_settings();
  load_gallery();
  verify();
}

Gallery::~Gallery() {
  hung_.clear();  // the players first
  pool_.reset();
}

void Gallery::load_settings() {
  std::string text = read_file(settings_path());
  std::string err;
  if (text.empty()) {
    settings_ = HydrusSettings{};
    save_settings();  // so there's a file to put a key and searches in
  } else if (!parse_hydrus_settings(text, settings_, err)) {
    if (log_) log_("gallery: " + err);
  }
  HydrusAddress a;
  if (!parse_hydrus_address(settings_.api, a)) {
    if (log_) log_("gallery: can't read the api address \"" + settings_.api + "\"; using 127.0.0.1:45869");
    a = HydrusAddress{};
  }
  pool_->set_target(a, settings_.key);
}

void Gallery::save_settings() const { write_file(settings_path(), hydrus_settings_json(settings_)); }

void Gallery::load_gallery() {
  std::string text = read_file(gallery_path()), err;
  std::vector<HungPicture> pics;
  if (!text.empty() && !parse_gallery(text, pics, err) && log_) log_("gallery: " + err);
  hung_.clear();
  for (auto& p : pics) {
    Hung h;
    h.p = std::move(p);
    hung_.push_back(std::move(h));
  }
}

void Gallery::save_gallery() const {
  std::vector<HungPicture> pics;
  for (auto& h : hung_) pics.push_back(h.p);
  write_file(gallery_path(), gallery_json(pics));
}

void Gallery::get(const std::string& path, std::function<void(int, std::string&)> done) {
  HydrusJob j;
  j.path = path;
  j.done = [done](HydrusReply& r) { done(r.status, r.status ? r.body : r.error); };
  pool_->add(std::move(j));
}

// Whether the key works, and what Hydrus is.
void Gallery::verify() {
  if (settings_.key.empty()) {
    get("/api_version", [this](int status, std::string&) {
      link_ = status == 200 ? Link::NoKey : Link::NoHydrus;
      status_ = status == 200 ? "Hydrus is here. Connect to it to see your files."
                              : "Hydrus isn't answering: is it running, with its Client API on?";
      browser_.connected = false;
      dirty_ = true;
    });
    return;
  }
  get("/verify_access_key", [this](int status, std::string& body) {
    bool s = false, pg = false;
    std::string name;
    if (status == 200 && parse_hydrus_verify(body, s, pg, name)) {
      link_ = Link::Connected;
      status_ = std::string("Connected to Hydrus") + (name.empty() ? "" : " as \"" + name + "\"") +
                (s ? "" : ". The key can't search files: give it \"search for and fetch files\".") +
                (pg ? "" : ". The key can't see your pages: give it \"manage pages\".");
      if (log_) log_("gallery: " + status_);
      browser_.connected = s;
      if (open_) read_pages(), read_feed();
    } else if (status == 0) {
      link_ = Link::NoHydrus;
      status_ = "Hydrus isn't answering: is it running, with its Client API on?";
      browser_.connected = false;
      next_verify_ = 1;  // try again shortly (see tick)
    } else {
      link_ = Link::BadKey;
      status_ = "Hydrus doesn't know the key in hydrus.json (" + std::to_string(status) + "). Connect again.";
      browser_.connected = false;
    }
    dirty_ = true;
  });
}

void Gallery::connect() {
  load_settings();
  get(hydrus_request_permissions_path("FullImmersion"), [this](int status, std::string& body) {
    std::string key;
    if (status == 200 && parse_hydrus_access_key(body, key)) {
      asked_key_ = key;
      link_ = Link::Asking;
      status_ = "Approve \"FullImmersion\" in Hydrus's dialog (search files, manage pages)...";
      ask_until_ = -1;  // tick starts the clock
    } else if (status == 403 || status == 409) {  // the dialog isn't open (409 in newer Hydrus)
      link_ = Link::NoKey;
      status_ = "In Hydrus open services > review services > client api > add > from api request, then Connect.";
    } else if (status == 0) {
      link_ = Link::NoHydrus;
      status_ = "Hydrus isn't answering: is it running, with its Client API on?";
    } else {
      status_ = "Hydrus said " + std::to_string(status) + ": " + first_line(body);
    }
    if (log_) log_("gallery: " + status_);
    dirty_ = true;
  });
}

// --- the browser ---
void Gallery::open() {
  open_ = true;
  dirty_ = true;
  std::string key = settings_.key;
  load_settings();
  build_feeds();
  if (link_ == Link::Asking) return;  // waiting on Milk in Hydrus
  if (settings_.key != key || link_ != Link::Connected) verify();
  else read_pages(), read_feed();
}

void Gallery::close() {
  open_ = false;
  std::vector<std::function<void(HydrusReply&)>> dropped;
  pool_->drop_thumbs(dropped);
  for (auto& d : dropped) {
    HydrusReply r;
    r.status = -1;
    d(r);
  }
  // Thumbnails not needed again soon go, so a long scroll doesn't keep them all.
  if (thumbs_.size() > 1500) thumbs_.clear(), thumb_asked_.clear();
}

void Gallery::read_pages() {
  get("/manage_pages/get_pages", [this](int status, std::string& body) {
    std::vector<HydrusPage> pages;
    if (status == 200 && parse_hydrus_pages(body, pages)) {
      pages_ = std::move(pages);
      build_feeds();
      dirty_ = true;
    }
  });
}

void Gallery::build_feeds() {
  std::string was = browser_.feed < (int)feeds_.size() ? feeds_[browser_.feed].name : "";
  feeds_ = standard_feeds();
  if (typed_) feeds_.insert(feeds_.begin(), *typed_);
  for (auto& f : settings_.feeds) feeds_.push_back(f);
  for (auto& p : pages_) {
    HydrusFeed f;
    f.kind = HydrusFeed::Kind::Page;
    f.name = (p.path.empty() ? "" : p.path + " / ") + p.name;
    f.page_key = p.key;
    feeds_.push_back(f);
  }
  browser_.feeds.clear();
  for (auto& f : feeds_) browser_.feeds.push_back(f.kind == HydrusFeed::Kind::Page ? "\xE2\x96\xA4 " + f.name : f.name);
  int keep = 0;  // the one she was on, found again by name
  for (int i = 0; i < (int)feeds_.size(); ++i)
    if (feeds_[i].name == was) keep = i;
  browser_.feed = keep;
  dirty_ = true;
}

void Gallery::read_feed() {
  if (!connected() || feeds_.empty()) return;
  int gen = ++gen_;
  ids_.clear();
  browser_.count = 0;
  feed_loading_ = true;
  feed_error_.clear();
  std::vector<std::function<void(HydrusReply&)>> dropped;
  pool_->drop_thumbs(dropped);
  for (auto& d : dropped) {
    HydrusReply r;
    r.status = -1;
    d(r);
  }
  const HydrusFeed& f = feeds_[std::clamp(browser_.feed, 0, int(feeds_.size()) - 1)];
  std::string path = f.kind == HydrusFeed::Kind::Page ? hydrus_page_info_path(f.page_key) : hydrus_search_path(f, settings_.limit);
  get(path, [this, gen](int status, std::string& body) {
    if (gen != gen_) return;
    feed_loading_ = false;
    std::vector<int64_t> ids;
    if (status == 200 && parse_hydrus_file_ids(body, ids)) {
      if ((int)ids.size() > settings_.limit) ids.resize(size_t(settings_.limit));
      ids_ = std::move(ids);
      browser_.count = int(ids_.size());
      browser_.scroll = std::min(browser_.scroll, browser_.max_scroll());
    } else {
      feed_error_ = status == 0 ? "Hydrus didn't answer." : "Hydrus said " + std::to_string(status) + ": " + first_line(body);
      if (status == 404 || status == 400) read_pages();  // a page that's gone: the list again
    }
    dirty_ = true;
  });
}

void Gallery::want_visible() {
  if (!connected()) return;
  int from = browser_.first(), to = std::min<int>(int(ids_.size()), from + browser_.slots() * 2);  // and the next page
  std::vector<int64_t> need;
  for (int i = from; i < to; ++i)
    if (!meta_.count(ids_[i]) && !meta_asked_.count(ids_[i])) need.push_back(ids_[i]), meta_asked_.insert(ids_[i]);
  for (size_t at = 0; at < need.size(); at += 64) {
    std::vector<int64_t> part(need.begin() + at, need.begin() + std::min(need.size(), at + 64));
    get(hydrus_metadata_path(part), [this, part](int status, std::string& body) {
      std::vector<HydrusFile> files;
      if (status == 200 && parse_hydrus_metadata(body, files))
        for (auto& f : files) meta_[f.id] = f;
      else
        for (auto id : part) meta_asked_.erase(id);  // asked again when seen
      dirty_ = true;
    });
  }
  int box = GalleryBrowser::kThumb - 8;
  for (int i = from; i < std::min<int>(int(ids_.size()), from + browser_.slots()); ++i) {
    int64_t id = ids_[i];
    if (thumbs_.count(id) || thumb_asked_.count(id)) continue;
    thumb_asked_.insert(id);
    HydrusJob j;
    j.thumb = true;
    j.path = hydrus_thumbnail_path(id);
    j.work = [box](HydrusReply& r) {
      if (!decode_thumb(r.body, box, r.thumb_w, r.thumb_h, r.thumb)) r.thumb_w = 0;
      r.body.clear();
    };
    j.done = [this, id](HydrusReply& r) {
      thumb_asked_.erase(id);
      if (r.status == -1) return;  // dropped: asked again when seen
      Thumb t;
      t.w = r.thumb_w, t.h = r.thumb_h, t.px = std::move(r.thumb);
      t.failed = r.status != 200 || t.w == 0;
      thumbs_[id] = std::move(t);
      dirty_ = true;
    };
    pool_->add(std::move(j));
  }
}

std::optional<HydrusFile> Gallery::click(const GalleryBrowser::Hit& h) {
  switch (h.kind) {
    case GalleryBrowser::Hit::Feed:
      if (h.index != browser_.feed) {
        browser_.pick_feed(h.index);
        read_feed();
      } else {
        read_feed();  // the same one again: fresh
      }
      break;
    case GalleryBrowser::Hit::Up: browser_.wheel(browser_.rows()); break;
    case GalleryBrowser::Hit::Down: browser_.wheel(-browser_.rows()); break;
    case GalleryBrowser::Hit::Connect: connect(); break;
    case GalleryBrowser::Hit::Tile:
      if (h.index >= 0 && h.index < (int)ids_.size())
        if (auto it = meta_.find(ids_[h.index]); it != meta_.end()) return it->second;
      break;
    default: break;
  }
  dirty_ = true;
  return std::nullopt;
}

void Gallery::wheel(int steps, const GalleryBrowser::Hit& at) {
  if (at.kind == GalleryBrowser::Hit::Feed) browser_.wheel_feeds(steps);
  else browser_.wheel(steps);
  dirty_ = true;
}

bool Gallery::type(wchar_t c) {
  dirty_ = true;
  if (c == 27) {
    if (browser_.typed.empty()) return false;
    browser_.typed.clear();
    return true;
  }
  if (c == L'\r') {
    typed_ = typed_feed(browser_.typed);
    build_feeds();
    if (typed_) {
      browser_.pick_feed(0);
      read_feed();
    }
    return true;
  }
  if (c == L'\b') {
    if (!browser_.typed.empty()) {  // a whole UTF-8 letter
      size_t n = browser_.typed.size() - 1;
      while (n > 0 && (browser_.typed[n] & 0xC0) == 0x80) --n;
      browser_.typed.resize(n);
    }
    return true;
  }
  if (c >= 32 && browser_.typed.size() < 200) browser_.typed += narrow(std::wstring(1, c));
  return true;
}

// The board's picture, drawn with GDI as the spawn menu's is, the thumbnails copied in.
ID3D11ShaderResourceView* Gallery::picture(const GalleryBrowser::Hit& hover) {
  if (open_) want_visible();
  std::string key = std::to_string(int(hover.kind)) + ":" + std::to_string(hover.index) + "|" + browser_.typed;
  if (srv_ && !dirty_ && key == drawn_) return srv_.get();
  dirty_ = false;
  drawn_ = key;

  const int W = GalleryBrowser::kW, H = GalleryBrowser::kH;
  using R = GalleryBrowser::Rect;
  HDC dc = CreateCompatibleDC(nullptr);
  BITMAPINFO bi{};
  bi.bmiHeader.biSize = sizeof bi.bmiHeader;
  bi.bmiHeader.biWidth = W;
  bi.bmiHeader.biHeight = -H;
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  void* bits = nullptr;
  HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
  HGDIOBJ old = SelectObject(dc, bmp);
  SetBkMode(dc, TRANSPARENT);
  auto font = [](int px, int weight) {
    return CreateFontW(-px, 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
  };
  HFONT big = font(34, FW_SEMIBOLD), mid = font(24, FW_SEMIBOLD), name = font(20, FW_SEMIBOLD), little = font(17, FW_NORMAL),
        badge = font(16, FW_BOLD);
  auto mix = [](COLORREF a, COLORREF b, float t) {
    auto m = [&](int x, int y) { return BYTE(x + (y - x) * t); };
    return RGB(m(GetRValue(a), GetRValue(b)), m(GetGValue(a), GetGValue(b)), m(GetBValue(a), GetBValue(b)));
  };
  auto fill = [&](const R& r, COLORREF c, int round = 14) {
    HBRUSH b = CreateSolidBrush(c);
    HPEN p = CreatePen(PS_SOLID, 1, c);
    HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, p);
    RoundRect(dc, r.x, r.y, r.x + r.w, r.y + r.h, round, round);
    SelectObject(dc, ob), SelectObject(dc, op);
    DeleteObject(b), DeleteObject(p);
  };
  auto outline = [&](const R& r, COLORREF c, int width = 3, int round = 14) {
    HPEN p = CreatePen(PS_SOLID, width, c);
    HGDIOBJ op = SelectObject(dc, p), ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
    RoundRect(dc, r.x, r.y, r.x + r.w, r.y + r.h, round, round);
    SelectObject(dc, op), SelectObject(dc, ob);
    DeleteObject(p);
  };
  auto text = [&](const std::wstring& s, RECT r, HFONT f, COLORREF c, UINT how) {
    SelectObject(dc, f);
    SetTextColor(dc, c);
    DrawTextW(dc, s.c_str(), -1, &r, how | DT_NOPREFIX);
  };

  RECT all{0, 0, W, H};
  HBRUSH back = CreateSolidBrush(kBack);
  FillRect(dc, &all, back);
  DeleteObject(back);
  fill({0, 0, GalleryBrowser::kSide, H}, kSide, 0);
  outline({1, 1, W - 2, H - 2}, mix(kBack, kAccent, 0.45f), 3, 0);
  text(L"Gallery", {GalleryBrowser::kPad, GalleryBrowser::kPad, GalleryBrowser::kSide - GalleryBrowser::kPad, GalleryBrowser::kTop - 8},
       big, kText, DT_SINGLELINE | DT_VCENTER);

  // The feeds.
  for (int i = browser_.feed_scroll; i < (int)browser_.feeds.size() && i < browser_.feed_scroll + browser_.feeds_shown(); ++i) {
    R r = browser_.feed_rect(i);
    bool on = i == browser_.feed, lit = hover.kind == GalleryBrowser::Hit::Feed && hover.index == i;
    if (on || lit) fill(r, on ? mix(kSide, kAccent, 0.5f) : mix(kSide, kAccent, 0.2f), 12);
    text(widen(browser_.feeds[i]), {r.x + 14, r.y, r.x + r.w - 8, r.y + r.h}, name, on ? RGB(255, 255, 255) : kText,
         DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
  }

  // The search box and buttons.
  R sr = browser_.search_rect();
  bool typing = !browser_.typed.empty();
  fill(sr, RGB(38, 32, 54), 12);
  outline(sr, typing ? kAccent : RGB(70, 60, 96), 2, 12);
  text(typing ? widen(browser_.typed) + L"|  (Enter)" : L"Type tags to search: fox, white fur...",
       {sr.x + 18, sr.y, sr.x + sr.w - 12, sr.y + sr.h}, mid, typing ? kText : kDim,
       DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
  auto button = [&](const R& r, const wchar_t* label, bool lit, bool can) {
    fill(r, lit && can ? mix(kBack, kAccent, 0.5f) : RGB(38, 32, 54), 12);
    text(label, {r.x, r.y, r.x + r.w, r.y + r.h}, mid, can ? kText : RGB(80, 72, 100), DT_SINGLELINE | DT_VCENTER | DT_CENTER);
  };
  int more = browser_.max_scroll();
  button(browser_.up_rect(), L"\x25B2", hover.kind == GalleryBrowser::Hit::Up, browser_.scroll > 0);
  button(browser_.down_rect(), L"\x25BC", hover.kind == GalleryBrowser::Hit::Down, browser_.scroll < more);
  button(browser_.close_rect(), L"\x2715", hover.kind == GalleryBrowser::Hit::Close, true);

  // The tiles, or why there are none.
  int gx = GalleryBrowser::kSide + GalleryBrowser::kPad;
  struct Paste {
    R at;
    const Thumb* t;
  };
  std::vector<Paste> pastes;
  if (!connected()) {
    text(widen(status_), {gx, GalleryBrowser::kTop + 40, W - GalleryBrowser::kPad, GalleryBrowser::kTop + 190}, mid, kText,
         DT_WORDBREAK | DT_CENTER);
    if (link_ != Link::Connected) {
      R c = browser_.connect_rect();
      bool lit = hover.kind == GalleryBrowser::Hit::Connect;
      fill(c, lit ? mix(kBack, kAccent, 0.65f) : mix(kBack, kAccent, 0.4f), 16);
      text(link_ == Link::Asking ? L"Waiting for Hydrus..." : L"Connect to Hydrus", {c.x, c.y, c.x + c.w, c.y + c.h}, mid,
           RGB(255, 255, 255), DT_SINGLELINE | DT_VCENTER | DT_CENTER);
    }
  } else if (feed_loading_ || ids_.empty()) {
    std::wstring why = feed_loading_ ? L"Asking Hydrus..." : !feed_error_.empty() ? widen(feed_error_) : L"Nothing in this feed.";
    text(why, {gx, GalleryBrowser::kTop + 40, W - GalleryBrowser::kPad, GalleryBrowser::kTop + 140}, mid, kDim, DT_WORDBREAK);
  } else {
    for (int s = 0; s < browser_.slots() && browser_.first() + s < (int)ids_.size(); ++s) {
      int idx = browser_.first() + s;
      int64_t id = ids_[idx];
      R r = browser_.tile_rect(s);
      bool lit = hover.kind == GalleryBrowser::Hit::Tile && hover.index == idx;
      fill(r, lit ? mix(kTile, kAccent, 0.35f) : kTile, 10);
      auto t = thumbs_.find(id);
      if (t != thumbs_.end() && !t->second.failed && t->second.w > 0) pastes.push_back({browser_.thumb_rect(s), &t->second});
      else text(t != thumbs_.end() ? L"?" : L"\x2026", {r.x, r.y, r.x + r.w, r.y + r.h}, mid, kDim, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
    }
  }
  // The foot: how it stands, and where in the feed.
  std::wstring foot = connected() ? widen(status_) : L"";
  if (connected() && !ids_.empty()) {
    int last = std::min<int>(int(ids_.size()), browser_.first() + browser_.slots());
    foot = std::to_wstring(browser_.first() + 1) + L"\x2013" + std::to_wstring(last) + L" of " + std::to_wstring(ids_.size()) +
           (int(ids_.size()) >= settings_.limit ? L" (the newest " + std::to_wstring(settings_.limit) + L")" : L"") +
           L".   Click one and it comes to your hand; click again to hang it.";
  }
  text(foot, {gx, H - GalleryBrowser::kFoot, W - GalleryBrowser::kPad, H - 6}, little, kDim,
       DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
  if (more > 0) {
    int track = H - GalleryBrowser::kTop - GalleryBrowser::kFoot,
        bar = std::max(40, track * browser_.rows() / (browser_.rows() + more));
    int y = GalleryBrowser::kTop + (track - bar) * browser_.scroll / more;
    fill({W - 10, y, 5, bar}, mix(kBack, kAccent, 0.6f), 4);
  }

  GdiFlush();
  auto* px = static_cast<uint32_t*>(bits);
  for (auto& p : pastes) {  // each thumbnail in the middle of its square
    int x0 = p.at.x + (p.at.w - p.t->w) / 2, y0 = p.at.y + (p.at.h - p.t->h) / 2;
    for (int y = 0; y < p.t->h; ++y) {
      int yy = y0 + y;
      if (yy < 0 || yy >= H) continue;
      for (int x = 0; x < p.t->w; ++x) {
        int xx = x0 + x;
        if (xx >= 0 && xx < W) px[size_t(yy) * W + xx] = p.t->px[size_t(y) * p.t->w + x];
      }
    }
  }
  // Badges over them: a video's length, a gif.
  for (int s = 0; s < browser_.slots() && connected() && browser_.first() + s < (int)ids_.size(); ++s) {
    auto m = meta_.find(ids_[browser_.first() + s]);
    if (m == meta_.end()) continue;
    std::wstring b;
    if (m->second.video()) {
      int secs = int(m->second.duration + 0.5);
      b = L"\x25B6 " + std::to_wstring(secs / 60) + L":" + (secs % 60 < 10 ? L"0" : L"") + std::to_wstring(secs % 60);
    } else if (m->second.mime == "image/gif" && m->second.frames > 1) {
      b = L"GIF";
    }
    if (b.empty()) continue;
    R r = browser_.tile_rect(s);
    R at{r.x + 6, r.y + r.h - 28, int(b.size()) * 10 + 14, 22};
    fill(at, RGB(10, 8, 16), 8);
    text(b, {at.x, at.y, at.x + at.w, at.y + at.h}, badge, RGB(255, 255, 255), DT_SINGLELINE | DT_VCENTER | DT_CENTER);
  }
  GdiFlush();
  for (int i = 0; i < W * H; ++i) px[i] |= 0xff000000u;
  pixels_.assign(px, px + W * H);
  if (!tex_) {
    D3D11_TEXTURE2D_DESC td{};
    td.Width = W, td.Height = H, td.MipLevels = 1, td.ArraySize = 1, td.SampleDesc.Count = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_TYPELESS;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (SUCCEEDED(device_->CreateTexture2D(&td, nullptr, tex_.put()))) {
      D3D11_SHADER_RESOURCE_VIEW_DESC vd{};
      vd.Format = DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
      vd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
      vd.Texture2D.MipLevels = 1;
      if (FAILED(device_->CreateShaderResourceView(tex_.get(), &vd, srv_.put()))) tex_ = nullptr;
    }
  }
  if (tex_) ctx_->UpdateSubresource(tex_.get(), 0, nullptr, bits, UINT(W * 4), 0);
  SelectObject(dc, old);
  DeleteObject(bmp);
  for (HFONT f : {big, mid, name, little, badge}) DeleteObject(f);
  DeleteDC(dc);
  return srv_.get();
}

// --- what hangs ---
winrt::com_ptr<ID3D11ShaderResourceView> Gallery::upload(const std::vector<uint32_t>& rgba, int w, int h, bool mips) {
  winrt::com_ptr<ID3D11ShaderResourceView> srv;
  if (w <= 0 || h <= 0 || rgba.size() < size_t(w) * h) return srv;
  D3D11_TEXTURE2D_DESC td{};
  td.Width = UINT(w), td.Height = UINT(h), td.MipLevels = mips ? 0 : 1, td.ArraySize = 1, td.SampleDesc.Count = 1;
  td.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
  td.BindFlags = D3D11_BIND_SHADER_RESOURCE | (mips ? D3D11_BIND_RENDER_TARGET : 0);
  td.MiscFlags = mips ? D3D11_RESOURCE_MISC_GENERATE_MIPS : 0;
  winrt::com_ptr<ID3D11Texture2D> tex;
  D3D11_SUBRESOURCE_DATA sd{rgba.data(), UINT(w * 4), 0};
  if (FAILED(device_->CreateTexture2D(&td, mips ? nullptr : &sd, tex.put()))) return srv;
  if (mips) ctx_->UpdateSubresource(tex.get(), 0, nullptr, rgba.data(), UINT(w * 4), 0);
  if (FAILED(device_->CreateShaderResourceView(tex.get(), nullptr, srv.put()))) return nullptr;
  if (mips) ctx_->GenerateMips(srv.get());
  return srv;
}

void Gallery::set_pose(Hung& h) {
  Vec3 c, o;
  picture_pose(h.p, map_, spawn_, spawn_yaw_, floor_y_, c, o);
  h.panel = picture_panel(h.p, c, o);
}

void Gallery::place(bool map, Vec3 spawn, float spawn_yaw, float floor_y) {
  map_ = map, spawn_ = spawn, spawn_yaw_ = spawn_yaw, floor_y_ = floor_y;
  placed_ = true;
  for (auto& h : hung_) {
    set_pose(h);
    if (!h.srv && h.frames.empty() && !h.video && !h.loading) load(h);
  }
}

// Its picture from Hydrus: a video played from it, a gif's frames, or a still (Hydrus's own rendering of it when
// WIC can't read the file, and its thumbnail when nothing else will do).
void Gallery::load(Hung& h) {
  h.failed = false;
  h.serial = 0;  // 0: waiting to be loaded, once Hydrus is there (see tick)
  if (settings_.key.empty()) return;
  h.serial = ++serial_;
  int serial = h.serial;
  if (h.p.video()) {
    h.video = std::make_shared<VideoPlayer>(device_.get(), hydrus_file_url(settings_.api, settings_.key, h.p.id), h.p.sound);
    return;
  }
  h.loading = true;
  bool gif = h.p.gif();
  auto find = [this](int serial) -> Hung* {
    for (auto& x : hung_)
      if (x.serial == serial) return &x;
    return nullptr;
  };
  auto still_from = [this, find, serial](std::string path, bool last) {
    HydrusJob j;
    j.path = std::move(path);
    j.work = [](HydrusReply& r) {
      if (!decode_still(r.body, 4096, r.image)) r.image = {};
      r.body.clear();
    };
    j.done = [this, find, serial, last](HydrusReply& r) {
      Hung* h = find(serial);
      if (!h) return;
      if (r.image.w > 0) {
        h->srv = upload(r.image.px, r.image.w, r.image.h, true);
        h->loading = false;
        float aspect = float(r.image.h) / float(r.image.w);
        if (std::fabs(aspect - h->p.aspect) > 0.01f && !last) {  // its true shape (a page's file may say none)
          h->p.aspect = aspect;
          set_pose(*h);
        }
      } else if (last) {
        h->loading = false;
        h->failed = true;
        if (log_) log_("gallery: no picture for file " + std::to_string(h->p.id));
      }
    };
    return j;
  };
  HydrusJob first;
  first.path = hydrus_file_path(h.p.id);
  first.work = [gif](HydrusReply& r) {
    if (gif && decode_gif(r.body, 1024, r.frames, r.delays) && r.frames.size() > 1) {
      r.body.clear();
      return;
    }
    r.frames.clear();
    if (!decode_still(r.body, 4096, r.image)) r.image = {};
    r.body.clear();
  };
  first.done = [this, find, serial, still_from](HydrusReply& r) {
    Hung* h = find(serial);
    if (!h) return;
    if (r.status == 0) {  // Hydrus isn't there: again when it is
      h->loading = false;
      h->serial = 0;
      return;
    }
    if (r.frames.size() > 1) {
      for (auto& f : r.frames) h->frames.push_back(upload(f.px, f.w, f.h, false));
      h->delays = std::move(r.delays);
      h->frame = 0;
      h->frame_at = 0;
      h->loading = false;
      return;
    }
    if (r.image.w > 0) {
      h->srv = upload(r.image.px, r.image.w, r.image.h, true);
      h->loading = false;
      return;
    }
    // WIC couldn't read it: Hydrus's rendering of it as a PNG, else its thumbnail.
    auto j = still_from("/get_files/render?file_id=" + std::to_string(h->p.id) + "&render_format=2", false);
    auto inner_done = j.done;
    j.done = [this, find, serial, still_from, inner_done](HydrusReply& rr) {
      inner_done(rr);
      Hung* hh = find(serial);
      if (hh && !hh->srv && hh->loading) pool_->add(still_from(hydrus_thumbnail_path(hh->p.id), true));
    };
    pool_->add(std::move(j), true);
  };
  pool_->add(std::move(first), true);
}

int Gallery::hang(const HydrusFile& f, Vec3 centre, Vec3 out) {
  Hung h;
  h.p = hung_from(f);
  set_picture_pose(h.p, centre, out, map_, spawn_, spawn_yaw_, floor_y_);
  set_pose(h);
  hung_.push_back(std::move(h));
  load(hung_.back());
  save_gallery();
  if (log_) log_("gallery: hung file " + std::to_string(f.id) + " (" + f.mime + ")");
  return count() - 1;
}

void Gallery::move_live(int i, Vec3 centre, Vec3 out) {
  if (i < 0 || i >= count()) return;
  set_picture_pose(hung_[i].p, centre, out, map_, spawn_, spawn_yaw_, floor_y_);
  set_pose(hung_[i]);
}
void Gallery::let_go(int i) {
  if (i >= 0 && i < count()) save_gallery();
}
void Gallery::remove(int i) {
  if (i < 0 || i >= count()) return;
  hung_.erase(hung_.begin() + i);
  save_gallery();
}
void Gallery::resize(int i, float times) {
  if (i < 0 || i >= count()) return;
  hung_[i].p.width = std::clamp(hung_[i].p.width * times, 0.1f, 12.0f);
  set_pose(hung_[i]);
  save_gallery();
}
void Gallery::toggle_sound(int i) {
  if (i < 0 || i >= count() || !hung_[i].p.video()) return;
  hung_[i].p.sound = !hung_[i].p.sound;
  if (hung_[i].video) hung_[i].video->set_sound(hung_[i].p.sound);
  save_gallery();
}
void Gallery::show_in_hydrus(int i) {
  if (i < 0 || i >= count() || hung_[i].p.hash.empty()) return;
  HydrusJob j;
  j.method = "POST";
  j.path = "/manage_pages/new_page";
  j.body = hydrus_show_files_body({hung_[i].p.hash}, "from FullImmersion");
  j.done = [this](HydrusReply& r) {
    if (r.status != 200 && log_) log_("gallery: Hydrus didn't open a page: " + std::to_string(r.status) + " " + first_line(r.body));
  };
  pool_->add(std::move(j), true);
}
std::string Gallery::label(int i) const {
  if (i < 0 || i >= count()) return "";
  const HungPicture& p = hung_[i].p;
  std::string kind = p.video() ? "A video" : p.gif() ? "A gif" : "A picture";
  return kind + " from Hydrus (" + (p.hash.size() > 8 ? p.hash.substr(0, 8) : std::to_string(p.id)) + ")";
}

std::optional<std::pair<int, float>> Gallery::pick(const Ray& r) const {
  Room all;
  for (auto& h : hung_) all.panels.push_back(h.panel);
  auto hit = all.pick(r);
  if (!hit || hit->handle) return std::nullopt;
  return std::make_pair(hit->panel, hit->t);
}

void Gallery::tick(double now_ms) {
  std::vector<std::pair<HydrusReply, std::function<void(HydrusReply&)>>> done;
  pool_->finished(done);
  for (auto& [r, f] : done)
    if (f) f(r);
  // Waiting for Milk to approve the key in Hydrus.
  if (link_ == Link::Asking && !asked_key_.empty()) {
    if (ask_until_ < 0) ask_until_ = now_ms + 180000;
    if (now_ms > ask_until_) {
      link_ = Link::NoKey;
      status_ = "Hydrus wasn't told yes in time. Connect again.";
      asked_key_.clear();
      load_settings();  // back to the key there was
      dirty_ = true;
    } else if (now_ms > next_verify_) {
      next_verify_ = now_ms + 1500;
      std::string key = asked_key_;
      HydrusAddress a;
      parse_hydrus_address(settings_.api, a);
      pool_->set_target(a, key);  // asked with the new key; if it isn't approved yet Hydrus says 403
      get("/verify_access_key", [this, key](int status, std::string&) {
        if (status != 200 || link_ != Link::Asking) return;
        settings_.key = key;
        asked_key_.clear();
        save_settings();
        if (log_) log_("gallery: Hydrus gave FullImmersion a key; saved in hydrus.json");
        verify();
      });
    }
  } else if (link_ == Link::NoHydrus && next_verify_ > 0 && (next_verify_ == 1 || now_ms > next_verify_)) {
    if (next_verify_ == 1) next_verify_ = now_ms + 10000;
    else next_verify_ = 0, verify();
  }
  // Videos' new frames, gifs' turns. A picture whose load waited for a key loads now there is one.
  for (auto& h : hung_) {
    if (h.video) {
      h.video->tick();
      if (float a = h.video->aspect(); a > 0 && std::fabs(a - h.p.aspect) > 0.01f) {
        h.p.aspect = a;
        set_pose(h);
      }
      if (h.video->failed() && !h.failed) {  // its thumbnail instead
        h.failed = true;
        if (log_) log_("gallery: video " + std::to_string(h.p.id) + " (" + h.p.mime + ") won't play; showing its thumbnail");
        HydrusJob j;
        j.path = hydrus_thumbnail_path(h.p.id);
        j.work = [](HydrusReply& r) {
          if (!decode_still(r.body, 1024, r.image)) r.image = {};
          r.body.clear();
        };
        int serial = h.serial;
        j.done = [this, serial](HydrusReply& r) {
          for (auto& x : hung_)
            if (x.serial == serial && r.image.w > 0) x.srv = upload(r.image.px, r.image.w, r.image.h, true), x.video.reset();
        };
        pool_->add(std::move(j), true);
      }
    }
    if (h.frames.size() > 1) {
      if (h.frame_at == 0) h.frame_at = now_ms;
      while (now_ms - h.frame_at >= h.delays[h.frame]) {
        h.frame_at += h.delays[h.frame];
        h.frame = (h.frame + 1) % int(h.frames.size());
        if (now_ms - h.frame_at > 2000) h.frame_at = now_ms;  // a long stall: don't race to catch up
      }
    }
  }
  if (connected() && placed_)
    for (auto& h : hung_)
      if (!h.srv && h.frames.empty() && !h.video && !h.loading && !h.failed && h.serial == 0) load(h);
}

void Gallery::add_draws(std::vector<PanelDraw>& draws) const {
  for (auto& h : hung_) {
    PanelDraw d;
    d.panel = &h.panel;
    d.picture = h.video && !h.video->failed() ? h.video->picture() : !h.frames.empty() ? h.frames[size_t(h.frame) % h.frames.size()].get() : h.srv.get();
    d.bare = true;
    draws.push_back(d);
  }
}

}  // namespace fi
