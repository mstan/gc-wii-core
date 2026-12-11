// SPDX-License-Identifier: MIT
#pragma once
#include "gfx/common.hpp"
#include "gfx/pipeline_cache.hpp"
namespace aurora::gfx::gxcore {
struct PipelineConfig;
PipelineRef resident_pipeline_ref(const PipelineConfig& config);
}
namespace aurora::gx {
struct PipelineConfig;
bool retail_general_supported(const PipelineConfig& config);
gfx::gxcore::PipelineConfig retail_general_config(const PipelineConfig& config);
gfx::PipelineRef retail_pipeline_ref(const PipelineConfig& config, bool fallback);
// Bounded diagnostic summary: unique first encounters, never all warm draws.
struct RetailShaderEncounter {
  bool first = false, general = false;
  uint64_t blocked_before = 0;
  explicit RetailShaderEncounter(const PipelineConfig& config);
  ~RetailShaderEncounter();
};
}
