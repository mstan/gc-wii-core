// SPDX-License-Identifier: MIT
#pragma once
#include "gfx/common.hpp"
#include "gfx/pipeline_cache.hpp"
#include "hitch_sink.hpp"
#ifndef GCNLLR_GXCORE_DRAW_HEADER
#error The retail fallback requires its configured GXCore draw header
#endif
#include GCNLLR_GXCORE_DRAW_HEADER
namespace aurora::gfx::gxcore {
struct PipelineConfig;
}
namespace aurora::gx {
struct PipelineConfig;
bool retail_general_supported(const PipelineConfig& config);
uint32_t retail_general_reason(const PipelineConfig& config);
gfx::gxcore::PipelineConfig retail_general_config(const PipelineConfig& config);
std::array<gfx::gxcore::PipelineConfig, 4> retail_general_preparation_variants(const PipelineConfig& config);
gfx::PipelineRef retail_pipeline_ref(const PipelineConfig& config, bool fallback);
}
