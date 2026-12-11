# SPDX-License-Identifier: MIT
# Cache ownership belongs to the renderer; every caller gets the same ABI
# identity even when a bundled manifest omits a pipeline type.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/recipe_abi.json")
file(READ "${CMAKE_CURRENT_LIST_DIR}/recipe_abi.json" _recipe_abi)
string(JSON _recipe_endian GET "${_recipe_abi}" endianness)
string(JSON _recipe_types LENGTH "${_recipe_abi}" types)
if(NOT _recipe_endian STREQUAL "little" OR NOT _recipe_types EQUAL 4)
  message(FATAL_ERROR "Renderer recipe ABI metadata must describe the four little-endian recipe types")
endif()
set(_recipe_assertions "")
foreach(_type RANGE 0 3)
  string(JSON _id GET "${_recipe_abi}" types ${_type} type)
  string(JSON _version GET "${_recipe_abi}" types ${_type} config_version)
  string(JSON _size GET "${_recipe_abi}" types ${_type} config_size)
  if(NOT _id EQUAL _type)
    message(FATAL_ERROR "Renderer recipe ABI types must be ordered by their enum ID")
  endif()
  string(APPEND _recipe_assertions "static_assert(recipe_abis()[${_type}].version == ${_version} && recipe_abis()[${_type}].size == ${_size}, \"recipe_abi.json differs from compiled renderer\");\n")
endforeach()
gcnllr_draw_packet_replace(_gcnllr_pipeline
  "static std::string pipeline_cache_seed_path() {"
  "#include \"${CMAKE_CURRENT_LIST_DIR}/recipe_cache.inc\"\n${_recipe_assertions}\nstatic std::string pipeline_cache_seed_path() {\n  const auto* seed = SDL_getenv(\"GCNLLR_PIPELINE_CACHE_SEED\");\n  if (seed && *seed) return seed;")
gcnllr_draw_packet_replace(_gcnllr_pipeline
  "static sqlite3* open_pipeline_cache_seed_db(const std::string& path) {"
  "static sqlite3* open_pipeline_cache_seed_db(const std::string& path, bool local) {")
gcnllr_draw_packet_replace(_gcnllr_pipeline
  "const auto ret = sqlite3_open_v2(path.c_str(), &seedDb, SQLITE_OPEN_READONLY | SQLITE_OPEN_PRIVATECACHE, SdlVfsName);"
  "const auto ret = local ? gcnllr::open_shader_cache(path.c_str(), &seedDb, SQLITE_OPEN_READONLY) :\n      sqlite3_open_v2(path.c_str(), &seedDb, SQLITE_OPEN_READONLY | SQLITE_OPEN_PRIVATECACHE, SdlVfsName);")
gcnllr_draw_packet_replace(_gcnllr_pipeline
  "static void seed_pipeline_cache() {"
  "static void seed_pipeline_cache(const std::string& seedPath, bool local) {")
gcnllr_draw_packet_replace(_gcnllr_pipeline
  "  const auto seedPath = pipeline_cache_seed_path();\n  sqlite3* seedDb = open_pipeline_cache_seed_db(seedPath);"
  "  sqlite3* seedDb = open_pipeline_cache_seed_db(seedPath, local);")
gcnllr_draw_packet_replace(_gcnllr_pipeline
  "          firstFrameUsedValue < 0 || firstFrameUsedValue > std::numeric_limits<uint32_t>::max()) {"
  "          firstFrameUsedValue < 0 || firstFrameUsedValue > std::numeric_limits<uint32_t>::max() ||\n          !compatible_recipe(typeValue, configVersionValue, configBlobSize, configBlob)) {")
gcnllr_draw_packet_replace(_gcnllr_pipeline
  "std::filesystem::path{reinterpret_cast<const char8_t*>(g_config.cachePath)} / \"pipeline_cache.db\""
  "recipe_cache_directory() / \"pipeline_cache.db\"")
gcnllr_draw_packet_replace(_gcnllr_pipeline
  "  seed_pipeline_cache();"
  "  inherit_recipe_cache();\n  if (!g_pipelineCacheBroken) seed_pipeline_cache(pipeline_cache_seed_path(), false);")
# Importing an unchanged recipe must not rewrite its database page each launch.
gcnllr_draw_packet_replace(_gcnllr_pipeline
  "first_frame_used = MIN(pipeline_cache.first_frame_used, excluded.first_frame_used)\","
  "first_frame_used = MIN(pipeline_cache.first_frame_used, excluded.first_frame_used) \"\n      \"WHERE pipeline_cache.first_frame_used > excluded.first_frame_used \"\n      \"OR pipeline_cache.config != excluded.config\",")

# Known work is preparation, before the machine begins retiring fields. A seed
# queued behind gameplay is not a first-use guarantee. Keep the synchronous
# WebGPU path functional too; its normal per-frame budget is irrelevant here.
gcnllr_draw_packet_replace(_gcnllr_pipeline
  "  if (!g_pipelineCacheBroken) {\n    start_pipeline_cache_writer();\n  }\n}"
  [=[  if (!g_pipelineCacheBroken) {
    start_pipeline_cache_writer();
  }
  if (g_hasPipelineThread) {
    std::unique_lock lock{g_pipelineMutex};
    g_pipelineReadyCv.wait(lock, [] { return g_pendingPipelines.empty() || g_pipelineThreadEnd; });
  } else {
    for (;;) {
      {
        std::lock_guard lock{g_pipelineMutex};
        if (g_pendingPipelines.empty()) break;
      }
      g_pipelinesPerFrame = 0;
      pipeline_worker();
    }
  }
  if (loadedCount) {
    const auto elapsed = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - g_cacheLoadStart).count();
    Log.info("Graphics preparation ready: {} recipes, {:.0f} ms", loadedCount, elapsed);
  }
}]=])
