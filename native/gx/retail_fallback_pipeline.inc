// SPDX-License-Identifier: MIT
// Same translation unit as the pipeline-cache owner. Keep unsupported material
// semantics on the exact blocking path; they must never become missing draws.
namespace aurora::gx {
namespace {
struct ShaderEncounterReport {
  absl::flat_hash_set<gfx::PipelineRef> seen;
  uint64_t general = 0, stalled = 0, blocked = 0, maximum = 0;
  ~ShaderEncounterReport() {
    if (!seen.empty())
      std::fprintf(stderr,
          "[shader-preparation] unique_encounters=%zu general=%llu stalled_over_2ms=%llu blocked_ns=%llu max_blocked_ns=%llu\n",
          seen.size(), (unsigned long long)general, (unsigned long long)stalled,
          (unsigned long long)blocked, (unsigned long long)maximum);
  }
};
thread_local ShaderEncounterReport encounter_report;
}
RetailShaderEncounter::RetailShaderEncounter(const PipelineConfig& config) {
  static const bool profile = std::getenv("GCNLLR_GX_PROFILE") != nullptr;
  if (profile) {
    first = encounter_report.seen.insert(xxh3_hash(config, static_cast<HashType>(gfx::ShaderType::GX))).second;
    blocked_before = gfx::gcnllr_pipeline_blocked_ns;
  }
}
RetailShaderEncounter::~RetailShaderEncounter() {
  if (!first) return;
  const auto blocked = gfx::gcnllr_pipeline_blocked_ns - blocked_before;
  encounter_report.general += general;
  encounter_report.stalled += blocked >= 2000000u;
  encounter_report.blocked += blocked;
  encounter_report.maximum = std::max(encounter_report.maximum, blocked);
}

bool retail_general_supported(const PipelineConfig& config) {
  const auto& shader = config.shaderConfig;
  if (shader.lineMode || config.cullMode == GX_CULL_ALL || config.blendMode == GX_BM_LOGIC ||
      config.dstAlpha != UINT32_MAX || config.polygonOffsetBits ||
      config.polygonOffsetScaleBits || config.polygonOffsetClampBits)
    return false;
  for (u32 i = 0; i < MaxTexCoord; ++i) {
    const auto& generator = shader.tcgs[i];
    if (generator.normalize ||
        (generator.postMtx != GX_PTIDENTITY &&
         shader.attrs[GX_VA_TEX0MTXIDX + i].attrType != GX_NONE))
      return false;
    if (generator.src == GX_TG_NRM && shader.attrs[GX_VA_NRM].attrType == GX_NONE)
      return false;
    if (generator.type >= GX_TG_BUMP0 && generator.type <= GX_TG_BUMP7 &&
        shader.attrs[GX_VA_NRM].cnt != 9)
      return false;
  }
  // The existing canonical vertex layout uses these slots for N/B/T.
  for (u32 i = GX_VA_TEX5; i <= GX_VA_TEX7; ++i)
    if (shader.attrs[i].attrType != GX_NONE)
      return false;
  if (shader.attrs[GX_VA_NRM].attrType == GX_NONE)
    for (const auto& channel : shader.colorChannels)
      if (channel.lightingEnabled) return false;
  return true;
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
  return gfx::find_pipeline_impl(gfx::ShaderType::GX, config,
      [config] { return create_pipeline(config); },
      fallback ? gfx::PipelinePriority::Normal : gfx::PipelinePriority::Blocking,
      std::nullopt, fallback ? &queued : nullptr);
}
}
