# SPDX-License-Identifier: MIT
string(PREPEND _gcnllr_pipeline "#include \"${CMAKE_CURRENT_LIST_DIR}/hitch_sink.hpp\"\n")
gcnllr_draw_packet_replace(_gcnllr_pipeline "  int8_t uberShader = -1;"
  "  int8_t uberShader = -1;\n  uint64_t hitchQueued = gcnllr::hitch::now();\n  uint32_t hitchType{}, hitchPriority{};")
gcnllr_draw_packet_replace(_gcnllr_pipeline
  "          .uberShader = ubershader_of(config),"
  "          .uberShader = ubershader_of(config),\n          .hitchType = static_cast<uint32_t>(type),\n          .hitchPriority = static_cast<uint32_t>(priority),")
gcnllr_draw_packet_replace(_gcnllr_pipeline
  "    auto result = pending.create();"
  [=[    const auto compileBegin = gcnllr::hitch::now();
    const auto detail = pending.hitchType | (pending.hitchPriority << 8);
    gcnllr::hitch::emit(GCN_HITCH_COMPILE_QUEUE,detail,pending.hash,pending.hitchQueued,compileBegin);
    auto result = gcnllr::hitch::compile(pending.hitchType,pending.hitchPriority,pending.hash,pending.create);]=])
gcnllr_draw_packet_replace(_gcnllr_pipeline ".pipeline = cb(),"
  ".pipeline = gcnllr::hitch::compile(static_cast<uint32_t>(type),static_cast<uint32_t>(priority),hash,cb),")
gcnllr_draw_packet_replace(_gcnllr_pipeline ".pipeline = pending->create(),"
  ".pipeline = gcnllr::hitch::compile(static_cast<uint32_t>(type),static_cast<uint32_t>(priority),hash,pending->create),")
gcnllr_draw_packet_replace(_gcnllr_pipeline "    webgpu::cache_prune();"
  "    gcnllr::hitch::Span prune(GCN_HITCH_CACHE_PRUNE);\n    webgpu::cache_prune();")
