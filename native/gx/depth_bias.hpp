// SPDX-License-Identifier: MIT
#pragma once
#include <cmath>
namespace gcnllr {
// GX polygon offset in depth units, rounded away from zero. The specialized
// (gx.cpp build_pipeline) and general (total_fallback_pipeline.inc) pipeline
// builders share this rule, so a draw keeps its depth bias when it changes path.
template <class T> inline T round_away_from_zero(float value) noexcept {
    return static_cast<T>(value < 0.0f ? std::floor(value) : std::ceil(value));
}
}
