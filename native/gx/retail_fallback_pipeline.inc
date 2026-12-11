// SPDX-License-Identifier: MIT
// Same translation unit as the pipeline-cache owner. The general material key
// is per draw; only normalized raster state and module variants key pipelines.
namespace aurora::gx {
uint32_t retail_general_reason(const PipelineConfig& config) {
  const auto& shader = config.shaderConfig;
  if(config.dstAlpha!=UINT32_MAX && config.alphaUpdate && !webgpu::g_dualSourceBlendingSupported)
    return GCN_FALLBACK_DST_ALPHA;
  // Match the exact renderer's supported logic-op mapping. Other logic ops
  // are also unsupported by that renderer and stay a named residual class.
  if(config.blendMode==GX_BM_LOGIC && config.blendOp!=GX_LO_CLEAR &&
      config.blendOp!=GX_LO_COPY && config.blendOp!=GX_LO_NOOP)return GCN_FALLBACK_LOGIC;
  // Expanded lines carry their partner position in the extra UV slots. Until
  // a storage-input variant exists, never overwrite real UV5/6 on such a line.
  if(shader.lineMode==1 || shader.lineMode==2)
    for(u32 i=GX_VA_TEX5;i<=GX_VA_TEX6;++i)
      if(shader.attrs[i].attrType!=GX_NONE)return GCN_FALLBACK_HIGH_UV;
  return GCN_FALLBACK_READY;
}
bool retail_general_supported(const PipelineConfig& config) {
  return retail_general_reason(config)==GCN_FALLBACK_READY;
}

gfx::gxcore::PipelineConfig retail_general_config(const PipelineConfig& config) {
  gfx::gxcore::PipelineConfig general{};
  auto& key = general.key;
  general.depthOnly = 2;
  general.vertexLayout=1;
  general.msaaSamples = config.msaaSamples;
  key.cull_mode = config.cullMode == GX_CULL_FRONT ? 2 : config.cullMode == GX_CULL_BACK ? 1 : 0;
  key.depth_test = config.depthCompare;
  key.depth_func = config.depthFunc;
  key.depth_update = config.depthUpdate;
  key.blend_enable = config.blendMode == GX_BM_BLEND || config.blendMode == GX_BM_SUBTRACT;
  key.blend_subtract = config.blendMode == GX_BM_SUBTRACT;
  key.src_factor = config.blendFacSrc;
  key.dst_factor = config.blendFacDst;
  key.src_factor_alpha = config.blendFacSrc == 2 ? 6 : config.blendFacSrc == 3 ? 7 : config.blendFacSrc;
  key.dst_factor_alpha = config.blendFacDst == 2 ? 4 : config.blendFacDst == 3 ? 5 : config.blendFacDst;
  key.color_update = config.colorUpdate;
  key.alpha_update = config.alphaUpdate;
  key.shader.use_dst_alpha=config.dstAlpha!=UINT32_MAX && config.alphaUpdate;
  general.polygonOffsetBits=config.polygonOffsetBits;
  general.polygonOffsetScaleBits=config.polygonOffsetScaleBits;
  general.polygonOffsetClampBits=config.polygonOffsetClampBits;
  if(config.blendMode==GX_BM_LOGIC) {
    key.blend_enable=true;
    key.src_factor=config.blendOp==GX_LO_COPY ? 1u : 0u;
    key.dst_factor=config.blendOp==GX_LO_NOOP ? 1u : 0u;
    key.src_factor_alpha=key.src_factor;key.dst_factor_alpha=key.dst_factor;
  }
  if(!key.depth_test){key.depth_func=7;key.depth_update=0;}
  if(!key.blend_enable){key.src_factor=key.src_factor_alpha=1;key.dst_factor=key.dst_factor_alpha=0;}
  if(key.blend_subtract){key.src_factor=key.dst_factor=key.src_factor_alpha=key.dst_factor_alpha=1;}
  if(!key.color_update){key.src_factor=1;key.dst_factor=0;}
  if(!key.alpha_update || key.shader.use_dst_alpha){key.src_factor_alpha=1;key.dst_factor_alpha=0;}
  if(!key.color_update && !key.alpha_update){key.blend_enable=key.blend_subtract=0;}
  return general;
}

// Only variants a draw can request. Early-Z (with its depth-only prepass) and
// Z-texture variants exist only while the depth emulation is enabled.
std::vector<gfx::gxcore::PipelineConfig> retail_general_preparation_variants(const PipelineConfig& config) {
  auto plain=retail_general_config(config);
  if constexpr (!retail_general_depth_emulation) {
    return {plain};
  } else {
    auto early=plain;early.key.early_depth_test=1;
    auto depth=plain;depth.depthOnly=3;depth.key.shader.use_dst_alpha=0;
    auto ztex=plain;ztex.key.shader.ztex_op=1;
    return {plain,early,depth,ztex};
  }
}

gfx::PipelineRef retail_pipeline_ref(const PipelineConfig& config, bool fallback) {
  struct LastMaterial {
    PipelineConfig config{};
    gfx::PipelineRef pipeline{};
    uint32_t generation{};
    bool valid{},ready{};
  };
  static thread_local LastMaterial last;
  const auto generation=gfx::pipeline_cache_generation();
  if(last.valid && last.generation==generation &&
      std::memcmp(&last.config,&config,sizeof(config))==0) {
    if(last.ready)return last.pipeline;
    last.ready=gfx::pipeline_ready(last.pipeline);
    if(last.ready || fallback)return last.pipeline;
  }
  bool queued = false;
  const auto result=gfx::find_pipeline_impl(gfx::ShaderType::GX, config,
      [config] { return create_pipeline(config); },
      fallback ? gfx::PipelinePriority::Normal : gfx::PipelinePriority::Blocking,
      std::nullopt, fallback ? &queued : nullptr);
  if(queued)gcnllr::hitch::count(GCN_HITCH_ASYNC_QUEUED);
  last={config,result,generation,true,gfx::pipeline_ready(result)};
  return result;
}
}
