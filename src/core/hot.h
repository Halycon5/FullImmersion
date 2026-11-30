// Live editing: what you change (a file of the room's, or FullImmersion itself, rebuilt) takes while it runs.
//
// This is the part with no platform in it: when a changed file has settled, and what a new build is handed so you
// carry on where you were. The watching and the swap are src/app/live_edit.h.
#pragma once
#include <string>
#include <vector>

#include "core/vec.h"

namespace fi {

// A file (or a folder's files) is seen as a signature: names, sizes and write times. A change is acted on once the
// signature has stayed the same for one more look, so a file half written (a build, an editor's save) waits.
struct Settling {
  std::string acted;  // the signature last acted on
  std::string seen;   // the one seen at the last look
  bool started = false;
  // True once per settled change. The first look only learns what's there.
  bool look(const std::string& sig);
};

// What a new build of FullImmersion is handed by the one it replaces.
struct Handover {
  Vec3 pos{};
  float yaw = 0, pitch = 0;
  bool third_person = false;
  float follow = 2.4f;
  bool visible = true;
  std::string to_text() const;
  static bool from_text(const std::string& s, Handover* out);
};

// The arguments a run was started with, less the ones that only said where it came from (--shadow-of <exe>,
// --after <pid>): what the next build is started with again.
std::vector<std::wstring> own_args(const std::vector<std::wstring>& args);

}  // namespace fi
