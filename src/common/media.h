// What's playing on the PC: Windows' media sessions (the ones its volume flyout shows), read on a thread of
// their own every second so the frame loop never waits on them.
#pragma once
#include "core/tv.h"
#include <atomic>
#include <mutex>
#include <thread>
#include <vector>

namespace fi {

class MediaWatch {
 public:
  MediaWatch();
  ~MediaWatch();
  MediaWatch(const MediaWatch&) = delete;
  MediaWatch& operator=(const MediaWatch&) = delete;

  std::vector<MediaSession> sessions() const;  // as last read
  bool available() const { return available_; }  // false: Windows wouldn't give us its sessions

 private:
  void run();
  mutable std::mutex mu_;
  std::vector<MediaSession> sessions_;
  std::atomic<bool> stop_{false}, available_{true};
  std::thread thread_;
};

}  // namespace fi
