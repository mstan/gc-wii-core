# SPDX-License-Identifier: MIT
# Portable recipes describe guest state, not the current device's sample count.
gcnllr_draw_packet_replace(_gcnllr_pipeline
  "  PipelineCacheWrite write{\n      .type = type,\n      .hash = hash,\n      .configVersion = config.version,"
  "  auto portable = config;\n  if constexpr (requires { portable.msaaSamples; }) portable.msaaSamples = 1;\n  PipelineCacheWrite write{\n      .type = type,\n      .hash = xxh3_hash(portable,static_cast<HashType>(type)),\n      .configVersion = portable.version,")
gcnllr_draw_packet_replace(_gcnllr_pipeline
  "  std::memcpy(write.config.data(), &config, sizeof(config));"
  "  std::memcpy(write.config.data(), &portable, sizeof(portable));")

# This boundary precedes the loader but follows find_pipeline_impl.
if(GCNLLR_RENDER_PIPELINE STREQUAL "retail" AND GCNLLR_GPU_FRAME_PACKETS)
  gcnllr_draw_packet_replace(_gcnllr_pipeline
    "template <typename PipelineConfig, typename CreateFn>\nstatic size_t load_pipeline_cache_entries"
    "#include \"${CMAKE_CURRENT_LIST_DIR}/general_preparation.inc\"\n\ntemplate <typename PipelineConfig, typename CreateFn>\nstatic size_t load_pipeline_cache_entries")
endif()

# GXCore has its sample count after the key. Use the named member, never a
# byte offset shared accidentally with Clear/GX. Keep both the main render
# target and the single-sample offscreen path ready before gameplay starts.
gcnllr_draw_packet_replace(_gcnllr_pipeline
  "    find_pipeline_impl(type, config, [=] { return create(config); }, PipelinePriority::Background, firstFrameUsed);"
  [=[    if constexpr (requires { config.msaaSamples; }) {
      config.msaaSamples=std::max(1u,webgpu::g_graphicsConfig.msaaSamples);
      find_pipeline_impl(type,config,[=]{return create(config);},PipelinePriority::Background,firstFrameUsed);
      if(config.msaaSamples!=1) {
        auto offscreen=config;offscreen.msaaSamples=1;
        find_pipeline_impl(type,offscreen,[=]{return create(offscreen);},PipelinePriority::Background,firstFrameUsed);
      }
    } else {
      find_pipeline_impl(type,config,[=]{return create(config);},PipelinePriority::Background,firstFrameUsed);
    }]=])

# SDK canonical uber selection remains its own policy. Learned retail general
# states are always restored, subject to the actual device's capabilities.
gcnllr_draw_packet_replace(_gcnllr_pipeline
  "      if (ubershader_mode() == 0 && ubershader_of(config) >= 0)"
  "      const bool retailGeneral=[&]{if constexpr(requires{config.vertexLayout;})return config.vertexLayout==1;else return false;}();\n      if (ubershader_mode() == 0 && !retailGeneral && ubershader_of(config) >= 0)")
gcnllr_draw_packet_replace(_gcnllr_pipeline
  "      // An ubershader pipeline a draw asked for in an earlier run: its shader"
  "      if(config.key.shader.use_dst_alpha && !webgpu::g_dualSourceBlendingSupported)continue;\n      // An ubershader pipeline a draw asked for in an earlier run: its shader")

if(GCNLLR_RENDER_PIPELINE STREQUAL "retail" AND GCNLLR_GPU_FRAME_PACKETS)
  set(_old_general [=[      if (gx::retail_general_supported(config)) {
        const auto general = gx::retail_general_config(config);
        find_pipeline_impl(ShaderType::GXCore, general,
            [general] { return gxcore::create_pipeline(general); },
            PipelinePriority::Background, 0u);
      }]=])
  gcnllr_draw_packet_replace(_gcnllr_pipeline "${_old_general}"
    "      prepare_retail_general(config);")
  set(_old_initial [=[  gx::PipelineConfig initial{};
  initial.msaaSamples = webgpu::g_graphicsConfig.msaaSamples;
  initial.cullMode = GX_CULL_BACK;
  initial.depthFunc = GX_LEQUAL;
  initial.depthCompare = initial.depthUpdate = true;
  initial.colorUpdate = initial.alphaUpdate = true;
  initial.dstAlpha = UINT32_MAX;
  const auto general = gx::retail_general_config(initial);
  find_pipeline_impl(ShaderType::GXCore, general,
      [general] { return gxcore::create_pipeline(general); },
      PipelinePriority::Background, 0u);]=])
  gcnllr_draw_packet_replace(_gcnllr_pipeline "${_old_initial}"
    "  prepare_common_general_states();")
endif()
