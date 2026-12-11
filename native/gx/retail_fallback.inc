// SPDX-License-Identifier: MIT
// Cold draws only: borrow the existing native vertex/material planner and
// general shader. The retail command owner remains authoritative. Its live
// GPU textures, mapped raster and frame packet remain the draw's owners.
static const u8* machine_fallback_vertices{};
static size_t machine_fallback_vertex_bytes{};
static const u8* machine_fallback_indices{};
static size_t machine_fallback_index_bytes{};
static void (*machine_fallback_prepare)(){};

struct MachineFallbackScope {
  const u8* vertices = machine_fallback_vertices;
  size_t vertex_bytes = machine_fallback_vertex_bytes;
  const u8* indices = machine_fallback_indices;
  size_t index_bytes = machine_fallback_index_bytes;
  void (*prepare)() = machine_fallback_prepare;
  MachineFallbackScope(const u8* v, size_t vb, const u8* i, size_t ib, void (*p)() = nullptr) {
    machine_fallback_vertices = v; machine_fallback_vertex_bytes = vb;
    machine_fallback_indices = i; machine_fallback_index_bytes = ib;
    machine_fallback_prepare = p;
  }
  ~MachineFallbackScope() {
    machine_fallback_vertices = vertices; machine_fallback_vertex_bytes = vertex_bytes;
    machine_fallback_indices = indices; machine_fallback_index_bytes = index_bytes;
    machine_fallback_prepare = prepare;
  }
};

static bool machine_general_draw(const PipelineConfig& config, GXPrimitive primitive,
                                 GXVtxFmt format, u16 count, const ShaderInfo& info,
                                 const std::array<u32, GX_VA_MAX_ATTR>& sizes) {
  namespace ar = gxruntime::aurora_recomp;
  namespace gxc = gxruntime::gxcore;
  if (!machine_fallback_vertices || !machine_fallback_vertex_bytes)
    return gcnllr::hitch::refuse(GCN_FALLBACK_NO_SCOPE);
  // The borrowed general shader currently lacks these operations. A prepared
  // exact pipeline still serves them; unknown ones block instead of changing
  // depth or losing their first frame.
  const auto& bp = g_gxState.bpRegCache;
  if(bp[0xf5]&3u)return gcnllr::hitch::refuse(GCN_FALLBACK_Z_TEXTURE);
  if(g_gxState.zCompLocBeforeTex && bool(g_gxState.alphaCompare))
    return gcnllr::hitch::refuse(GCN_FALLBACK_EARLY_DEPTH);

  gxc::GxCoreState state;
  for (u32 reg = 0; reg < 256; ++reg)
    if (machine_bp_valid[reg])
      state.apply({ar::RenderStateKind::BpReg, reg, bp[reg]});
  // TEV colors and konst colors alias BP addresses. Snapshot both live banks,
  // rather than mistaking the last write at an address for both values.
  auto colors = [&](const auto& bank, u32 type) {
    for (u32 reg = 0; reg < 4; ++reg) {
      const auto* value = reinterpret_cast<const float*>(&bank[reg]);
      auto component = [&](u32 i) { return u32(std::lround(value[i] * 255.f)) & 2047u; };
      state.apply({ar::RenderStateKind::BpReg, 0xe0u + reg * 2u,
                   type | component(0) | (component(3) << 12)});
      state.apply({ar::RenderStateKind::BpReg, 0xe1u + reg * 2u,
                   type | component(2) | (component(1) << 12)});
    }
  };
  colors(g_gxState.colorRegs, 0);
  colors(g_gxState.kcolors, 1u << 23);
  state.apply({ar::RenderStateKind::CpVcd, 0, machine_cp[0x50]});
  state.apply({ar::RenderStateKind::CpVcd, 1, machine_cp[0x60]});
  for (u32 group = 0; group < 3; ++group)
    state.apply({ar::RenderStateKind::CpVat, u32(format),
                 machine_cp[0x70 + group * 0x10 + format], group});

  static thread_local ar::ConsumedDraw draw;
  draw = {};
  // Decode every vertex, then retain the retail owner's exact topology below.
  // Its batch can contain several strips/fans; treating it as one new triangle
  // list would invent edges and discard trailing vertices.
  draw.primitive = GX_POINTS;
  draw.vtx_fmt = format;
  draw.vertex_count = count;
  draw.vertex_size = config.shaderConfig.vtxStride;
  draw.vertex_payload.assign(machine_fallback_vertices,
                             machine_fallback_vertices + machine_fallback_vertex_bytes);
  // The borrowed planner gates texture sampling on resolved texture metadata.
  // These textures are already resident in the retail GPU owner; retain their
  // dimensions/format without decoding or uploading another copy of the image.
  for (u32 i = 0; i < MaxTextures; ++i) {
    if (!(info.sampledTextures[i] || info.sampledIndTextures[i]) || !g_gxState.textures[i])
      continue;
    const auto& loaded = g_gxState.loadedTextures[i];
    auto& texture = draw.textures[i];
    texture.valid = texture.resolved = true;
    texture.slot = i;
    texture.width = loaded.width();
    texture.height = loaded.height();
    texture.format = loaded.format();
    if (!draw.texture.valid)
      draw.texture = texture;
  }
  draw.transform_flags = ar::kDrawTransformProjectionValid;
  draw.current_pn_matrix = g_gxState.currentPnMtx;
  draw.position_matrix_valid_mask = (1u << MaxPnMtx) - 1u;
  for (u32 i = 0; i < MaxPnMtx; ++i) {
    std::memcpy(draw.position_matrices[i], &g_gxState.pnMtx[i].pos, 48);
    const auto* normal = reinterpret_cast<const float*>(&g_gxState.pnMtx[i].nrm);
    for (u32 row = 0; row < 3; ++row)
      for (u32 col = 0; col < 3; ++col)
        draw.normal_matrices[i][row * 3 + col] = normal[row * 4 + col];
    draw.normal_matrix_word_mask[i] = 511;
  }
  for (u32 i = 0; i < MaxTexMtx; ++i) {
    std::memcpy(draw.tex_matrices[i], &g_gxState.texMtxs[i], 48);
    draw.tex_matrix_word_mask[i] = 4095;
  }
  draw.tex_matrices[10][0] = draw.tex_matrices[10][5] = draw.tex_matrices[10][10] = 1.f;
  draw.tex_matrix_word_mask[10] = 4095; // XF row60: GX_IDENTITY.
  auto packed_color = [](const auto& color) {
    const auto* value = reinterpret_cast<const float*>(&color);
    u32 packed = 0;
    for (u32 i = 0; i < 4; ++i)
      packed = (packed << 8) | u32(std::clamp(std::lround(value[i] * 255.f), 0l, 255l));
    return packed;
  };
  for (u32 i = 0; i < 8; ++i) {
    const auto& light = g_gxState.lights[i];
    auto* words = draw.light_words[i];
    words[3] = packed_color(light.color);
    std::memcpy(words + 4, &light.cosAtt, 12);
    std::memcpy(words + 7, &light.distAtt, 12);
    std::memcpy(words + 10, &light.pos, 12);
    std::memcpy(words + 13, &light.dir, 12);
    draw.light_word_mask[i] = 65535;
  }
  for (u32 i = 0; i < 9; ++i)
    draw.chan_regs[i] = g_gxState.xfRegCache[9 + i];
  draw.chan_reg_mask = 511;
  draw.xf_reg_mask = 3;
  draw.xf_regs[0] = g_gxState.currentPnMtx * 3u;
  for (u32 i = 0; i < g_gxState.numTexGens; ++i) {
    const auto& tg = g_gxState.tcgs[i];
    const u32 matrix = tg.mtx;
    draw.xf_regs[i < 4 ? 0 : 1] |= matrix << (i < 4 ? 6 + i * 6 : (i - 4) * 6);
    const u32 type = tg.type == GX_TG_SRTG ? (tg.src == GX_TG_COLOR0 ? 2 : 3) :
                     tg.type >= GX_TG_BUMP0 && tg.type <= GX_TG_BUMP7 ? 1 : 0;
    const u32 row = tg.src == GX_TG_BINRM ? 3 : tg.src == GX_TG_TANGENT ? 4 : tg.src <= GX_TG_NRM ? tg.src :
                    tg.src >= GX_TG_TEX0 && tg.src <= GX_TG_TEX7 ? 5 + tg.src - GX_TG_TEX0 : 2;
    draw.xf_regs[0x28 + i] = (tg.type == GX_TG_MTX3x4 ? 2u : 0u) |
        ((tg.src <= GX_TG_TANGENT ? 1u : 0u) << 2) | (type << 4) | (row << 7) |
        (tg.embossSrc << 12) | (type == 1 ? (tg.type - GX_TG_BUMP0) << 15 : 0);
    draw.xf_reg_mask |= 1ull << (0x28 + i);
    if (tg.postMtx != GX_PTIDENTITY) {
      draw.post_tex_mask |= 1u << i;
      std::memcpy(draw.post_tex_rows[i], &g_gxState.ptTexMtxs[(tg.postMtx - GX_PTTEXMTX0) / 3], 48);
    }
  }
  draw.xf_regs[0x27] = g_gxState.numTexGens;
  draw.xf_reg_mask |= 1ull << 0x27;
  for (u32 attr = GX_VA_POS; attr <= GX_VA_TEX7; ++attr) {
    const auto& mapping = config.shaderConfig.attrs[attr];
    if (mapping.attrType < GX_INDEX8)
      continue;
    const auto& array = g_gxState.arrays[attr];
    if(array.le)return gcnllr::hitch::refuse(GCN_FALLBACK_ARRAY_ENDIAN);
    if(!array.data)return gcnllr::hitch::refuse(GCN_FALLBACK_ARRAY_MISSING);
    auto& input = draw.arrays[draw.array_input_count++];
    input.attr = attr - GX_VA_POS;
    input.stride = mapping.stride;
    input.span_size = sizes[attr];
    input.indexed = input.resolved = true;
    input.host_data = array.data;
    input.host_available = std::min(array.size, sizes[attr]);
    input.vertex_offset = mapping.offset;
    input.index_size = mapping.attrType == GX_INDEX8 ? 1 : 2;
  }

  static thread_local gxc::DrawPlan plan;
  gxc::GapCounters gaps;
  state.build_draw_plan_into(draw, gaps, nullptr, plan);
  if(!plan.ok || plan.indices.empty())return gcnllr::hitch::refuse(GCN_FALLBACK_PLAN);
  if(plan.constants_unresolved)return gcnllr::hitch::refuse(GCN_FALLBACK_CONSTANTS);
  if(gaps.unsupported_texgen)return gcnllr::hitch::refuse(GCN_FALLBACK_TEXGEN);
  if (!machine_fallback_indices || machine_fallback_index_bytes % sizeof(u16))
    return gcnllr::hitch::refuse(GCN_FALLBACK_INDICES);
  plan.indices.resize(machine_fallback_index_bytes / sizeof(u16));
  std::memcpy(plan.indices.data(), machine_fallback_indices, machine_fallback_index_bytes);
  // Use the authoritative retail projection after all camera/UI/raster
  // transforms, rather than rebuilding a second camera from six parameters.
  std::memcpy(plan.constants.projection, &g_gxState.proj, 64);
  auto general = retail_general_config(config);
  // The draw planner also diagnoses depth forms absent from the general shader.
  if (plan.pipeline.shader.ztex_op || gfx::gxcore::needs_early_depth_emulation(plan.pipeline))
    return gcnllr::hitch::refuse(GCN_FALLBACK_DEPTH_FORM);
  const auto pipeline = gfx::gxcore::resident_pipeline_ref(general);
  const auto vertex_bytes = plan.vertices.size() * sizeof(float);
  const auto index_bytes = plan.indices.size() * sizeof(u16);
  if (!gfx::staging_has_capacity(vertex_bytes, index_bytes,
                                 sizeof(plan.constants), sizeof(gxc::UberPixelConstants)))
    return gcnllr::hitch::refuse(GCN_FALLBACK_CAPACITY);
  gxc::UberPixelConstants pixel{};
  pixel.psc = plan.pixel_constants;
  for (u32 i = 0; i < MaxTextures; ++i) {
    pixel.psc.texdims[i][0] = g_gxState.loadedTextures[i].width();
    pixel.psc.texdims[i][1] = g_gxState.loadedTextures[i].height();
  }
  std::memcpy(pixel.key, &plan.pipeline.shader, sizeof(plan.pipeline.shader));
  pixel.extra[0] = 1; // Preserve the retail texmap numbers, including single-map draws.
  auto general_info = info;
  // The general module declares all eight texture slots even for an untextured
  // material. The retail helper normally omits that group when none are used;
  // keep a complete group here so the general pipeline never sees an unbound
  // required slot. Unused slots are supplied by its existing empty texture.
  if (!general_info.sampledTextures.any() && !general_info.sampledIndTextures.any())
    general_info.sampledTextures.set(0);
  const auto groups = build_bind_groups(general_info);
  gfx::push_draw_command(gfx::gxcore::DrawData{
      .pipeline = pipeline,
      .vertRange = gfx::push_verts_strided(reinterpret_cast<const u8*>(plan.vertices.data()), vertex_bytes, gxc::kVertexStrideBytes),
      .idxRange = gfx::push_indices(reinterpret_cast<const u8*>(plan.indices.data()), index_bytes, 4),
      .uniformRange = gfx::push_uniform(reinterpret_cast<const u8*>(&plan.constants), sizeof(plan.constants)),
      .pixelUniformRange = gfx::push_uniform(reinterpret_cast<const u8*>(&pixel), sizeof(pixel)),
      .indexCount = u32(plan.indices.size()),
      .textureBindGroup = groups.textureBindGroup,
      .tev = true,
  });
  gfx::note_ubershader_draw();
  gcnllr::hitch::count(GCN_HITCH_FALLBACK_DRAW);
  static bool reported = false;
  if (!reported) { Log.info("General shader fallback active"); reported = true; }
  return true;
}
