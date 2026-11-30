// RZ Engine: a few worker threads for work that splits into independent pieces.
//
// parallel_for(n, f) runs f(0) .. f(n - 1), each once, spread over the workers and the calling thread, and returns when
// every one is done. The pieces must not touch the same things: each writes only its own (an NPC's pose, a Cloaker's
// senses) and reads only what nothing writes meanwhile (the world's brushes, the physics between its steps). What has to
// happen in order (sounds, particles, events) is done before or after, on the calling thread, in the same order as ever,
// so the game plays out the same whichever thread did which piece.
//
// The workers sleep between jobs. How many: the machine's cores less one (the calling thread is the other), at most 15;
// `set_workers(0)` runs everything on the calling thread (the dev hook's `threads`, to compare).
#pragma once
#include <functional>

namespace rz {

void parallel_for(int n, const std::function<void(int)>& f);
int job_workers();         // how many workers there are now (0: none, all on the calling thread)
void set_workers(int n);   // (-1: as many as there are cores less one)

}  // namespace rz
