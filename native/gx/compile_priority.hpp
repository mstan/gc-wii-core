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
// Called per compile item: `urgent` means a draw is waiting on it. The applied
// value is cached per thread, so an unchanged priority makes no system call.
inline void compile_thread_priority(bool preparation,bool urgent) noexcept {
#ifdef _WIN32
    static thread_local int applied=THREAD_PRIORITY_ERROR_RETURN;
    const int wanted=preparation || urgent ? THREAD_PRIORITY_NORMAL : THREAD_PRIORITY_BELOW_NORMAL;
    if(wanted!=applied && SetThreadPriority(GetCurrentThread(),wanted))applied=wanted;
#else
    // Retain the host's scheduler policy on portable platforms. No process-wide
    // nice/affinity adjustment, privileged policy or nonportable API is needed.
    (void)preparation;(void)urgent;
#endif
}
}
