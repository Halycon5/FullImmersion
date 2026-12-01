#include "common/media.h"
#include "common/desktop.h"
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.Control.h>
#include <algorithm>
#include <chrono>

namespace fi {

using namespace winrt::Windows::Media::Control;
using winrt::Windows::Media::MediaPlaybackType;

MediaWatch::MediaWatch() : thread_([this] { run(); }) {}

MediaWatch::~MediaWatch() {
  stop_ = true;
  if (thread_.joinable()) thread_.join();
}

void MediaWatch::send(const std::string& app, MediaCommand c, double seconds) {
  std::lock_guard<std::mutex> lock(mu_);
  orders_.push_back({app, c, seconds});
}

namespace {

double seconds_of(winrt::Windows::Foundation::TimeSpan t) { return double(t.count()) / 1e7; }

// One order to the session it's for. Back and Ahead go from where it is now.
void carry_out(GlobalSystemMediaTransportControlsSession const& s, MediaCommand c, double seconds) {
  switch (c) {
    case MediaCommand::TogglePlay: s.TryTogglePlayPauseAsync().get(); break;
    case MediaCommand::Stop:
      // Browsers don't stop, only pause: then pausing is the nearest thing.
      if (!s.TryStopAsync().get()) s.TryPauseAsync().get();
      break;
    case MediaCommand::Next: s.TrySkipNextAsync().get(); break;
    case MediaCommand::Previous: s.TrySkipPreviousAsync().get(); break;
    case MediaCommand::Back:
    case MediaCommand::Ahead:
    case MediaCommand::SeekTo: {
      auto tl = s.GetTimelineProperties();
      double now = seconds_of(tl.Position());
      if (s.GetPlaybackInfo().PlaybackStatus() == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing)
        now += std::chrono::duration<double>(winrt::clock::now() - tl.LastUpdatedTime()).count();
      double to = c == MediaCommand::SeekTo ? seconds : now + (c == MediaCommand::Ahead ? kSkipSeconds : -kSkipSeconds);
      double end = seconds_of(tl.EndTime());
      if (end > 0) to = std::min(to, end - 1);
      to = std::max(0.0, to);
      s.TryChangePlaybackPositionAsync(int64_t(to * 1e7)).get();
      break;
    }
  }
}

}  // namespace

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
    std::vector<Order> orders;
    {
      std::lock_guard<std::mutex> lock(mu_);
      orders.swap(orders_);
    }
    for (auto& o : orders) {
      try {
        for (auto const& s : manager.GetSessions())
          if (narrow(s.SourceAppUserModelId()) == o.app) {
            carry_out(s, o.command, o.seconds);
            break;
          }
      } catch (...) {  // gone, or it said no
      }
    }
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
          auto tl = s.GetTimelineProperties();
          double end = seconds_of(tl.EndTime()) - seconds_of(tl.StartTime());
          if (end > 0) {
            m.duration = end;
            m.position = seconds_of(tl.Position()) - seconds_of(tl.StartTime());
            if (m.status == MediaSession::Status::Playing)  // it said where it was when it last said
              m.position += std::chrono::duration<double>(winrt::clock::now() - tl.LastUpdatedTime()).count();
            m.position = std::clamp(m.position, 0.0, end);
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
    // A second between reads, or less when an order comes (then read again at once, to show what it did).
    for (int i = 0; i < 10 && !stop_; ++i) {
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
      std::lock_guard<std::mutex> lock(mu_);
      if (!orders_.empty()) break;
    }
  }
}

}  // namespace fi
