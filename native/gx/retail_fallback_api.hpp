// SPDX-License-Identifier: MIT
#pragma once
#include "gfx/common.hpp"
#include "gfx/pipeline_cache.hpp"
#include "hitch_sink.hpp"
#include "retail_draw_policy.hpp"
#include <vector>
#ifndef GCNLLR_GXCORE_DRAW_HEADER
#error The retail fallback requires its configured GXCore draw header
#endif
#include GCNLLR_GXCORE_DRAW_HEADER
namespace aurora::gfx::gxcore {
struct PipelineConfig;
}
namespace aurora::gx {
struct PipelineConfig;
// Draws switch between the general and the specialized pipeline per draw,
// mid-frame, so both must render the same picture. The specialized generator
// (shader.cpp) treats every draw as late-Z (alpha-test discard, no early-depth
// prepass) and writes no Z-texture depth. Keep the general path's early-Z and
// Z-texture emulation compiled but off; flip this to true only in the same
// change that teaches the specialized generator zCompLocBeforeTex and
// Z-textures (planned with the next recipe config ABI bump, W4).
inline constexpr bool retail_general_depth_emulation = false;
bool retail_general_supported(const PipelineConfig& config);
uint32_t retail_general_reason(const PipelineConfig& config);
gfx::gxcore::PipelineConfig retail_general_config(const PipelineConfig& config);
std::vector<gfx::gxcore::PipelineConfig> retail_general_preparation_variants(const PipelineConfig& config);
// False for an enum/index no renderer can use (recipe rows are skipped).
bool retail_config_valid(const PipelineConfig& config);
// Mirrors the specialized builder's hard failures: false means only the
// general path can draw this valid config.
bool retail_specialized_supported(const PipelineConfig& config);
// Whether a general-shader variant may be prepared from a learned recipe row.
// Early-Z, its depth-only prepass and Z-texture variants are never requested
// while retail_general_depth_emulation is false.
bool retail_general_variant_enabled(const gfx::gxcore::PipelineConfig& general);
// `specialized` receives whether a specialized pipeline may be requested for
// the config (invalid configs report true: they keep the blocking path). A
// general-only config always returns an empty ref and requests nothing, with
// or without `fallback`: the caller draws it on the general path or skips it
// (gcnllr::retail::draw_route). Never pass that empty ref to pipeline_ready.
gfx::PipelineRef retail_pipeline_ref(const PipelineConfig& config, bool fallback,
                                     bool* specialized = nullptr);
}
