// SPDX-License-Identifier: MIT
// Same translation unit as the pipeline-cache owner. Keep unsupported material
// semantics on the exact blocking path; they must never become missing draws.
namespace aurora::gx {
uint32_t retail_general_reason(const PipelineConfig& config) {
  const auto& shader = config.shaderConfig;
  if(shader.lineMode)return GCN_FALLBACK_LINE;
  if(config.cullMode==GX_CULL_ALL)return GCN_FALLBACK_CULL_ALL;
  if(config.blendMode==GX_BM_LOGIC)return GCN_FALLBACK_LOGIC;
  if(config.dstAlpha!=UINT32_MAX)return GCN_FALLBACK_DST_ALPHA;
  if(config.polygonOffsetBits || config.polygonOffsetScaleBits || config.polygonOffsetClampBits)
    return GCN_FALLBACK_POLYGON_OFFSET;
  for (u32 i = 0; i < MaxTexCoord; ++i) {
    const auto& generator = shader.tcgs[i];
    if(generator.normalize)return GCN_FALLBACK_NORMALIZE;
    if(generator.postMtx!=GX_PTIDENTITY && shader.attrs[GX_VA_TEX0MTXIDX+i].attrType!=GX_NONE)
      return GCN_FALLBACK_POST_MATRIX_INDEX;
    if (generator.src == GX_TG_NRM && shader.attrs[GX_VA_NRM].attrType == GX_NONE)
      return GCN_FALLBACK_NORMAL_TEXGEN;
    if (generator.type >= GX_TG_BUMP0 && generator.type <= GX_TG_BUMP7 &&
        shader.attrs[GX_VA_NRM].cnt != 9)
      return GCN_FALLBACK_BUMP_NORMAL;
  }
  // The existing canonical vertex layout uses these slots for N/B/T.
  for (u32 i = GX_VA_TEX5; i <= GX_VA_TEX7; ++i)
    if (shader.attrs[i].attrType != GX_NONE)
      return GCN_FALLBACK_HIGH_UV;
  if (shader.attrs[GX_VA_NRM].attrType == GX_NONE)
    for (const auto& channel : shader.colorChannels)
      if (channel.lightingEnabled)return GCN_FALLBACK_LIGHTING_NORMAL;
  return GCN_FALLBACK_READY;
}
bool retail_general_supported(const PipelineConfig& config) {
  return retail_general_reason(config)==GCN_FALLBACK_READY;
}

gfx::gxcore::PipelineConfig retail_general_config(const PipelineConfig& config) {
  gfx::gxcore::PipelineConfig general{};
  auto& key = general.key;
  general.depthOnly = 2;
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
  return general;
}

gfx::PipelineRef retail_pipeline_ref(const PipelineConfig& config, bool fallback) {
  bool queued = false;
  const auto result=gfx::find_pipeline_impl(gfx::ShaderType::GX, config,
      [config] { return create_pipeline(config); },
      fallback ? gfx::PipelinePriority::Normal : gfx::PipelinePriority::Blocking,
      std::nullopt, fallback ? &queued : nullptr);
  if(queued)gcnllr::hitch::count(GCN_HITCH_ASYNC_QUEUED);
  return result;
}
}
