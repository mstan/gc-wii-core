// SPDX-License-Identifier: MIT
// Shader/target formats are owned by the current device. The common catalog
// contains guest raster state only and goes through the same normalization as
// a runtime draw. find_pipeline_impl de-duplicates the normalized variants.
// Recipe rows the loader did not prepare as stored, reported in one line per
// load (load_pipeline_cache). Rows stay in the store.
struct RecipeLoadSkips {
  size_t invalid{},generalOnly{},depthVariants{};
};
static RecipeLoadSkips g_recipeLoadSkips;

static void prepare_retail_general(const gx::PipelineConfig& input) {
  if(input.cullMode==GX_CULL_ALL || (input.depthCompare && input.depthFunc==GX_NEVER))return;
  if(!gx::retail_general_supported(input))return;
  for(auto general:gx::retail_general_preparation_variants(input)) {
    if(general.key.shader.use_dst_alpha && !webgpu::g_dualSourceBlendingSupported)continue;
    general.msaaSamples=std::max(1u,webgpu::g_graphicsConfig.msaaSamples);
    // Preparation has not encountered the material yet. The first real draw
    // must be able to lower this value and persist the observed general state.
    find_pipeline_impl(ShaderType::GXCore,general,[=]{return gxcore::create_pipeline(general);},PipelinePriority::Background,UINT32_MAX);
    if(general.msaaSamples!=1) {
      general.msaaSamples=1;
      find_pipeline_impl(ShaderType::GXCore,general,[=]{return gxcore::create_pipeline(general);},PipelinePriority::Background,UINT32_MAX);
    }
  }
}

// Fixed-function tail of the no-padding v20 retail recipe, in named fields.
struct CommonRasterState {
  uint32_t depthFunc,cullMode,blendMode,blendFacSrc,blendFacDst,blendOp,dstAlpha;
  uint32_t polygonOffsetBits,polygonOffsetScaleBits,polygonOffsetClampBits;
  bool depthCompare,depthUpdate,alphaUpdate,colorUpdate;
};
#include "common_pipeline_states.inc"

static void prepare_common_general_states() {
  gx::PipelineConfig initial{};
  initial.msaaSamples=std::max(1u,webgpu::g_graphicsConfig.msaaSamples);
  initial.cullMode=GX_CULL_BACK;initial.depthFunc=GX_LEQUAL;
  initial.depthCompare=initial.depthUpdate=true;
  initial.colorUpdate=initial.alphaUpdate=true;
  initial.blendFacSrc=GX_BL_ONE;initial.blendFacDst=GX_BL_ZERO;
  initial.dstAlpha=UINT32_MAX;
  prepare_retail_general(initial);
  for(const auto& state:common_raster_states) {
    auto config=initial;
    config.depthFunc=static_cast<GXCompare>(state.depthFunc);
    config.cullMode=static_cast<GXCullMode>(state.cullMode);
    config.blendMode=static_cast<GXBlendMode>(state.blendMode);
    config.blendFacSrc=static_cast<GXBlendFactor>(state.blendFacSrc);
    config.blendFacDst=static_cast<GXBlendFactor>(state.blendFacDst);
    config.blendOp=static_cast<GXLogicOp>(state.blendOp);config.dstAlpha=state.dstAlpha;
    config.polygonOffsetBits=state.polygonOffsetBits;
    config.polygonOffsetScaleBits=state.polygonOffsetScaleBits;
    config.polygonOffsetClampBits=state.polygonOffsetClampBits;
    config.depthCompare=state.depthCompare;config.depthUpdate=state.depthUpdate;
    config.alphaUpdate=state.alphaUpdate;config.colorUpdate=state.colorUpdate;
    prepare_retail_general(config);
  }
  Log.info("Common graphics states prepared: {} guest raster states, main samples={}, offscreen samples=1",
      common_raster_states.size(),initial.msaaSamples);
}
