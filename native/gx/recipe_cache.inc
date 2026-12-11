// SPDX-License-Identifier: MIT
// Included in aurora::gfx after its cache state declarations. Compatibility
// follows every recipe type compiled into this runtime, never seed coverage.
struct RecipeAbi {
  uint32_t version;
  size_t size;
};

static constexpr std::array<RecipeAbi, 4> recipe_abis() {
  return {{
      {clear::ClearPipelineConfigVersion, sizeof(clear::PipelineConfig)},
#ifdef GCNLLR_RETAIL_GX_CONFIG_VERSION_OFFSET
      {gx::GXPipelineConfigVersion + GCNLLR_RETAIL_GX_CONFIG_VERSION_OFFSET, sizeof(gx::PipelineConfig)},
#else
      {gx::GXPipelineConfigVersion, sizeof(gx::PipelineConfig)},
#endif
#ifdef AURORA_ENABLE_RMLUI
      {rmlui::RmlPipelineConfigVersion, sizeof(rmlui::PipelineConfig)},
#else
      {},
#endif
#ifdef AURORA_ENABLE_GXCORE
      {gxcore::GXCorePipelineConfigVersion, sizeof(gxcore::PipelineConfig)},
#else
      {},
#endif
  }};
}

static bool compatible_recipe(int type, int version, int size, const void* bytes) {
  constexpr auto abis = recipe_abis();
  if (type < 0 || size < 4 || static_cast<size_t>(type) >= abis.size() || !bytes)
    return false;
  const auto abi = abis[type];
  uint32_t header;
  std::memcpy(&header, bytes, sizeof(header));
  return abi.size == static_cast<size_t>(size) && abi.version == static_cast<uint32_t>(version) &&
         header == abi.version;
}

static std::filesystem::path recipe_cache_root() {
  return std::filesystem::path{reinterpret_cast<const char8_t*>(g_config.cachePath)};
}

static std::filesystem::path recipe_cache_directory() {
  std::string identity = "recipes-v1";
  for (const auto abi : recipe_abis())
    identity += fmt::format("-{}-{}", abi.version, abi.size);
  const auto directory = recipe_cache_root() / identity;
  std::error_code error;
  std::filesystem::create_directories(directory, error);
  if (error)
    Log.warn("Could not create graphics recipe cache: {}", error.message());
  return directory;
}

static void seed_pipeline_cache(const std::string& path, bool local);

// The launcher holds the profile lock. SQLite reads committed rows, including
// any WAL left after a crash; raw copying a database would lose those rows.
// Import once for a new runtime ABI. Older stores are retained for downgrades.
static void inherit_recipe_cache() {
  bool inherited = false;
  auto ret = sqlite::exec(g_pipelineCacheDb,
      "CREATE TABLE IF NOT EXISTS gcnllr_recipe_migration(done INTEGER);"
      "SELECT done FROM gcnllr_recipe_migration WHERE done=1;",
      [&inherited](int, char**, char**) { inherited = true; });
  if (ret != SQLITE_OK || inherited)
    return;
  const auto root = recipe_cache_root();
  const auto current = recipe_cache_directory();
  std::error_code error;
  auto import = [&](const std::filesystem::path& directory) {
    const auto source = directory / "pipeline_cache.db";
    if (std::filesystem::is_regular_file(source, error))
      seed_pipeline_cache(fs_path_to_string(source), true);
    error.clear();
  };
  import(root);
  std::filesystem::directory_iterator entries(root, error), end;
  while (!error && entries != end && !g_pipelineCacheBroken) {
    const auto& entry = *entries;
    const auto name = entry.path().filename().string();
    const bool seed = name.size() == 64 && std::all_of(name.begin(), name.end(), [](char c) {
      return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    });
    if ((seed || name.starts_with("recipes-v1-")) && entry.path() != current &&
        entry.is_directory(error) && !entry.is_symlink(error))
      import(entry.path());
    entries.increment(error);
  }
  if (error)
    Log.warn("Could not read previous graphics recipe stores: {}", error.message());
  if (!g_pipelineCacheBroken && !error)
    sqlite::exec(g_pipelineCacheDb, "INSERT INTO gcnllr_recipe_migration VALUES (1);");
}
