#include "common/media.h"
#include "common/desktop.h"
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.Control.h>
#include <chrono>

namespace fi {

using namespace winrt::Windows::Media::Control;
using winrt::Windows::Media::MediaPlaybackType;

MediaWatch::MediaWatch() : thread_([this] { run(); }) {}

MediaWatch::~MediaWatch() {
  stop_ = true;
  if (thread_.joinable()) thread_.join();
}

std::vector<MediaSession> MediaWatch::sessions() const {
  std::lock_guard<std::mutex> lock(mu_);
  return sessions_;
}

void MediaWatch::run() {
  winrt::init_apartment(winrt::apartment_type::multi_threaded);
  GlobalSystemMediaTransportControlsSessionManager manager{nullptr};
  try {
    manager = GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get();
  } catch (...) {
    available_ = false;
    return;
  }
  while (!stop_) {
    std::vector<MediaSession> now;
    try {
      for (auto const& s : manager.GetSessions()) {
        MediaSession m;
        m.app = narrow(s.SourceAppUserModelId());
        try {
          auto info = s.GetPlaybackInfo();
          switch (info.PlaybackStatus()) {
            case GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing:
              m.status = MediaSession::Status::Playing;
              break;
            case GlobalSystemMediaTransportControlsSessionPlaybackStatus::Paused:
              m.status = MediaSession::Status::Paused;
              break;
            default:
              break;
          }
          if (auto type = info.PlaybackType()) {
            switch (type.Value()) {
              case MediaPlaybackType::Music: m.kind = MediaSession::Kind::Music; break;
              case MediaPlaybackType::Video: m.kind = MediaSession::Kind::Video; break;
              case MediaPlaybackType::Image: m.kind = MediaSession::Kind::Image; break;
              default: break;
            }
          }
          auto props = s.TryGetMediaPropertiesAsync().get();
          m.title = narrow(props.Title());
          m.artist = narrow(props.Artist());
          if (auto type = props.PlaybackType(); type && m.kind == MediaSession::Kind::Unknown) {
            if (type.Value() == MediaPlaybackType::Music) m.kind = MediaSession::Kind::Music;
            else if (type.Value() == MediaPlaybackType::Video) m.kind = MediaSession::Kind::Video;
          }
        } catch (...) {
          // A session that went away while we asked: keep what we have of it.
        }
        now.push_back(std::move(m));
      }
    } catch (...) {
    }
    {
      std::lock_guard<std::mutex> lock(mu_);
      sessions_ = std::move(now);
    }
    for (int i = 0; i < 10 && !stop_; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
}

}  // namespace fi
