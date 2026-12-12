// SPDX-License-Identifier: MIT
#pragma once
// Gameplay Diagnostics renderer path (consumer: gcnllr session_replay.h).
//
// The only renderer decision that depends on host timing and can reach guest
// state is the retail draw's choice between its specialized pipeline and the
// general fallback: the specialized pipeline compiles asynchronously, and the
// two paths rasterize different bytes, which GPU copies, EFB peeks and copy
// materialization then publish into guest memory. A session owns that choice
// through this hook; without one, readiness decides as before.
//
// policy(user, pipeline, ready) is called on the FIFO translation thread for
// every retail draw that may use the general fallback (canFallback and a
// specialized recipe exists), in guest command-stream order, before the
// draw is recorded. ready: the specialized pipeline has compiled. Nonzero
// selects the specialized pipeline (compiled first, blocking, when not ready);
// zero selects the general fallback. A recording returns ready unchanged.
#include <cstdint>
#include <vector>

namespace gcnllr::render_path {
using Policy = int (*)(void* user, uint64_t pipeline, int ready);
struct Hook {
  Policy policy;
  void* user;
};
// Defined with the pipeline cache (adapt_render_path.cmake). Set before the
// first guest draw and cleared after the last; never changed concurrently.
extern Hook hook;
// Every pipeline usable now (compiled), in no particular order.
std::vector<uint64_t> ready_pipelines();
}
