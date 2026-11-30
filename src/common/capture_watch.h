// Who is capturing the screen right now, as Windows records it for Settings > Privacy & security > Screen
// capture: per program, when it last started and stopped. Read from the registry (HKCU), so it costs nothing
// and needs no permission. Programs using the older desktop duplication (some OBS display captures) aren't
// recorded there: Ctrl+Alt+L marks you live by hand for those.
#pragma once
#include "core/live.h"
#include <string>
#include <vector>

namespace fi {

class CaptureWatch {
 public:
  CaptureWatch();
  // Reads the registry at most once a second; returns the programs capturing now (not FullImmersion itself).
  const std::vector<std::string>& poll(double now_ms);
  const std::vector<std::string>& capturing() const { return names_; }
  std::vector<CaptureUse> read_all() const;  // everything Windows has, for the log and for checking by hand

 private:
  std::string self_;  // our own exe's path
  std::vector<std::string> names_;
  double read_at_ = -1e18;
};

}  // namespace fi
