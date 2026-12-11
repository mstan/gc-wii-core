// SPDX-License-Identifier: MIT
// Included in aurora::gfx::gxcore after the donor's binding-layout helpers.
// Modules/layout have process lifetime; fixed-function states share them.
struct TotalPipelineObjects {
  std::mutex mutex;
  wgpu::Device owner;
  std::array<wgpu::ShaderModule,16> modules;
  std::array<wgpu::PipelineLayout,2> layouts;
};
static TotalPipelineObjects total_pipeline_objects;

static wgpu::VertexAttribute total_attribute(wgpu::VertexFormat format,uint64_t offset,uint32_t location) {
  wgpu::VertexAttribute attribute{};
  attribute.format=format;attribute.offset=offset;attribute.shaderLocation=location;
  return attribute;
}

static wgpu::BlendComponent total_blend(wgpu::BlendOperation operation,wgpu::BlendFactor source,wgpu::BlendFactor destination) {
  wgpu::BlendComponent component{};
  component.operation=operation;component.srcFactor=source;component.dstFactor=destination;
  return component;
}

static void release_total_pipelines() {
  auto& cache=total_pipeline_objects;
  std::lock_guard lock{cache.mutex};
  cache.modules={};cache.layouts={};cache.owner={};
}

static wgpu::RenderPipeline create_total_pipeline(const PipelineConfig& config) {
  const auto& key=config.key;
  const bool depth=config.depthOnly==3u;
  const bool dual=!depth && key.shader.use_dst_alpha!=0;
  const bool ztex=!depth && key.shader.ztex_op!=0;
  CHECK(!dual || webgpu::g_dualSourceBlendingSupported,
        "GX destination alpha requires WebGPU dual-source blending");
  wgpu::ShaderModule module;
  wgpu::PipelineLayout layout;
  {
    auto& cache=total_pipeline_objects;
    std::lock_guard lock{cache.mutex};
    if(cache.owner.Get()!=g_device.Get()) {
      cache.modules={};cache.layouts={};cache.owner=g_device;
    }
    const uint32_t variant=(config.vertexLayout<<3u) | (depth ? 4u : uint32_t(dual) | (uint32_t(ztex)<<1u));
    if(!cache.modules[variant]) {
      const auto code=gxc::generate_total_fallback_wgsl(dual,ztex,depth);
      wgpu::ShaderSourceWGSL source{};source.code=code.c_str();
      wgpu::ShaderModuleDescriptor descriptor{};
      descriptor.nextInChain=&source;descriptor.label="Total GX fallback shader";
      cache.modules[variant]=g_device.CreateShaderModule(&descriptor);
    }
    if(!cache.layouts[config.vertexLayout]) {
      const std::array layouts{g_staticBindGroupLayout,g_uniformBindGroupLayout,
                              g_uniformBindGroupLayout,texture_bind_group_layout(0xffu)};
      wgpu::PipelineLayoutDescriptor descriptor{};
      descriptor.label="Total GX fallback layout";
      descriptor.bindGroupLayoutCount=layouts.size();descriptor.bindGroupLayouts=layouts.data();
      cache.layouts[config.vertexLayout]=g_device.CreatePipelineLayout(&descriptor);
    }
    module=cache.modules[variant];layout=cache.layouts[config.vertexLayout];
  }
  const std::array<wgpu::VertexAttribute,16> attributes{{
    total_attribute(wgpu::VertexFormat::Float32x3,gxc::kVertexPosOffset,0),
    total_attribute(wgpu::VertexFormat::Uint32,gxc::kVertexPosMtxOffset,1),
    total_attribute(wgpu::VertexFormat::Float32x4,gxc::kVertexColor0Offset,2),
    total_attribute(wgpu::VertexFormat::Float32x4,gxc::kVertexColor1Offset,3),
    total_attribute(wgpu::VertexFormat::Float32x2,gxc::kVertexUvOffset,4),
    total_attribute(wgpu::VertexFormat::Float32x2,gxc::kVertexUvOffset+8,5),
    total_attribute(wgpu::VertexFormat::Float32x2,gxc::kVertexUvOffset+16,6),
    total_attribute(wgpu::VertexFormat::Float32x2,gxc::kVertexUvOffset+24,7),
    total_attribute(wgpu::VertexFormat::Float32x3,gxc::kVertexNormalOffset,8),
    total_attribute(wgpu::VertexFormat::Uint32,gxc::kVertexTexMtxIdxOffset,9),
    total_attribute(wgpu::VertexFormat::Float32x3,gxc::kVertexBinormalOffset,10),
    total_attribute(wgpu::VertexFormat::Float32x3,gxc::kVertexTangentOffset,11),
    total_attribute(wgpu::VertexFormat::Float32x2,gxc::kVertexUvOffset+32,12),
    total_attribute(wgpu::VertexFormat::Uint32,gxc::kVertexTexMtxIdxHiOffset,13),
    total_attribute(wgpu::VertexFormat::Float32x4,gxc::kVertexStrideBytes,14),
    total_attribute(wgpu::VertexFormat::Float32x2,gxc::kVertexStrideBytes+16,15),
  }};
  wgpu::VertexBufferLayout vertices{};
  vertices.arrayStride=gcnllr::fallback::vertex_bytes;vertices.stepMode=wgpu::VertexStepMode::Vertex;
  vertices.attributeCount=attributes.size();vertices.attributes=attributes.data();
  const bool emulate=!depth && key.early_depth_test!=0;
  const float bias=-std::bit_cast<float>(config.polygonOffsetBits);
  wgpu::DepthStencilState ds{};
  ds.format=g_graphicsConfig.depthFormat;
  ds.depthWriteEnabled=key.depth_test && key.depth_update && !emulate;
  ds.depthCompare=emulate ? wgpu::CompareFunction::Equal : key.depth_test ?
      to_compare(static_cast<gxc::CompareMode>(key.depth_func)) : wgpu::CompareFunction::Always;
  ds.depthBias=gcnllr::round_away_from_zero<int32_t>(bias);
  ds.depthBiasSlopeScale=-std::bit_cast<float>(config.polygonOffsetScaleBits);
  ds.depthBiasClamp=webgpu::g_hasCoreFeatures ? std::bit_cast<float>(config.polygonOffsetClampBits) : 0.f;
  wgpu::BlendState blend{};
  if(key.blend_subtract) {
    blend.color=total_blend(wgpu::BlendOperation::ReverseSubtract,wgpu::BlendFactor::One,wgpu::BlendFactor::One);
    blend.alpha=blend.color;
  } else {
    blend.color=total_blend(wgpu::BlendOperation::Add,
        to_blend_factor_src(static_cast<gxc::SrcBlendFactor>(key.src_factor),dual),
        to_blend_factor_dst(static_cast<gxc::DstBlendFactor>(key.dst_factor),dual));
    blend.alpha=total_blend(wgpu::BlendOperation::Add,
        to_blend_factor_src(static_cast<gxc::SrcBlendFactor>(key.src_factor_alpha),dual),
        to_blend_factor_dst(static_cast<gxc::DstBlendFactor>(key.dst_factor_alpha),dual));
  }
  if(dual)blend.alpha=total_blend(wgpu::BlendOperation::Add,wgpu::BlendFactor::One,wgpu::BlendFactor::Zero);
  wgpu::ColorTargetState target{};
  target.format=g_graphicsConfig.surfaceConfiguration.format;
  if(!depth && (key.blend_enable || dual))target.blend=&blend;
  target.writeMask=wgpu::ColorWriteMask::None;
  if(!depth && key.color_update)target.writeMask|=wgpu::ColorWriteMask::Red|wgpu::ColorWriteMask::Green|wgpu::ColorWriteMask::Blue;
  if(!depth && key.alpha_update)target.writeMask|=wgpu::ColorWriteMask::Alpha;
  wgpu::FragmentState fragment{};
  fragment.module=module;fragment.entryPoint="fs_main";fragment.targetCount=1;fragment.targets=&target;
  wgpu::RenderPipelineDescriptor descriptor{};
  descriptor.label="Total GX fallback pipeline";descriptor.layout=layout;
  descriptor.vertex.module=module;descriptor.vertex.entryPoint="vs_main";
  descriptor.vertex.bufferCount=1;descriptor.vertex.buffers=&vertices;
  descriptor.primitive.topology=wgpu::PrimitiveTopology::TriangleList;
  descriptor.primitive.frontFace=wgpu::FrontFace::CW;
  descriptor.primitive.cullMode=key.cull_mode==1u ? wgpu::CullMode::Back :
      key.cull_mode==2u ? wgpu::CullMode::Front : wgpu::CullMode::None;
  descriptor.depthStencil=&ds;descriptor.multisample.count=config.msaaSamples;
  descriptor.fragment=&fragment;
  return g_device.CreateRenderPipeline(&descriptor);
}
