# SPDX-License-Identifier: MIT
# Gameplay Diagnostics renderer path hook (render_path.hpp), defined in the
# pipeline cache's translation unit so the usable set reads its own table.
string(PREPEND _gcnllr_pipeline "#include \"${CMAKE_CURRENT_LIST_DIR}/render_path.hpp\"\n")
string(APPEND _gcnllr_pipeline [=[
namespace gcnllr::render_path {
Hook hook{};
std::vector<uint64_t> ready_pipelines() {
  std::lock_guard guard{aurora::gfx::g_pipelineMutex};
  std::vector<uint64_t> refs;
  refs.reserve(aurora::gfx::g_pipelines.size());
  for (const auto& entry : aurora::gfx::g_pipelines)
    refs.push_back(static_cast<uint64_t>(entry.first));
  return refs;
}
}
]=])
