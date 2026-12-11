// SPDX-License-Identifier: MIT
#pragma once
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
namespace gcnllr {
inline void compile_thread_priority(bool preparation,bool urgent) noexcept {
#ifdef _WIN32
    SetThreadPriority(GetCurrentThread(),preparation || urgent ? THREAD_PRIORITY_NORMAL : THREAD_PRIORITY_BELOW_NORMAL);
#else
    // Retain the host's scheduler policy on portable platforms. No process-wide
    // nice/affinity adjustment, privileged policy or nonportable API is needed.
    (void)preparation;(void)urgent;
#endif
}
}
