# SPDX-License-Identifier: MIT
string(PREPEND _gcnllr_pipeline "#include \"${CMAKE_CURRENT_LIST_DIR}/compile_queue.hpp\"\n#include \"${CMAKE_CURRENT_LIST_DIR}/compile_priority.hpp\"\n#include <stdexcept>\n")
gcnllr_draw_packet_replace(_gcnllr_pipeline "static std::atomic_bool g_pipelineThreadEnd = false;"
  "static std::atomic_bool g_pipelineThreadEnd = false;\nstatic std::atomic_bool g_pipelinePreparation{true},g_pipelineCompileFailed{false},g_devicePruneRequested{false};")
gcnllr_draw_packet_replace(_gcnllr_pipeline "static std::deque<PendingPipeline> g_pipelineQueue;"
  "static std::deque<PendingPipeline> g_pipelineQueue;\nstatic std::deque<PendingPipeline> g_urgentPipelineQueue;")
set(_touch [=[static PendingPipeline* touch_pending_pipeline(PipelineRef hash, PipelinePriority priority) {]=])
string(FIND "${_gcnllr_pipeline}" "${_touch}" _begin)
string(FIND "${_gcnllr_pipeline}" "// The ubershader's two shaders" _end)
if(_begin LESS 0 OR _end LESS _begin)
  message(FATAL_ERROR "Pinned compile promotion boundary differs")
endif()
string(SUBSTRING "${_gcnllr_pipeline}" 0 ${_begin} _prefix)
string(SUBSTRING "${_gcnllr_pipeline}" ${_end} -1 _tail)
set(_gcnllr_pipeline "${_prefix}static PendingPipeline* touch_pending_pipeline(PipelineRef hash, PipelinePriority priority) {\n  return gcnllr::compile_queue::promote(g_urgentPipelineQueue,g_pipelineQueue,g_backgroundPipelineQueue,hash,static_cast<uint32_t>(priority));\n}\n\n${_tail}")
gcnllr_draw_packet_replace(_gcnllr_pipeline "static bool next_pipeline_ready() {"
  "static bool next_pipeline_ready(bool urgentOnly=false) {")
gcnllr_draw_packet_replace(_gcnllr_pipeline
  "  return std::any_of(g_pipelineQueue.begin(), g_pipelineQueue.end(), takeable) ||\n         std::any_of(g_backgroundPipelineQueue.begin(), g_backgroundPipelineQueue.end(), takeable);"
  "  return std::any_of(g_urgentPipelineQueue.begin(),g_urgentPipelineQueue.end(),takeable) || (!urgentOnly &&\n      (std::any_of(g_pipelineQueue.begin(),g_pipelineQueue.end(),takeable) ||\n       std::any_of(g_backgroundPipelineQueue.begin(),g_backgroundPipelineQueue.end(),takeable)));")
gcnllr_draw_packet_replace(_gcnllr_pipeline "static PendingPipeline take_next_pipeline() {"
  "static PendingPipeline take_next_pipeline(bool urgentOnly=false) {")
gcnllr_draw_packet_replace(_gcnllr_pipeline "for (auto* queue : {&g_pipelineQueue, &g_backgroundPipelineQueue}) {"
  "for (auto* queue : {&g_urgentPipelineQueue,&g_pipelineQueue,&g_backgroundPipelineQueue}) {\n      if(urgentOnly && queue!=&g_urgentPipelineQueue)break;")
gcnllr_draw_packet_replace(_gcnllr_pipeline "      case PipelinePriority::Blocking:\n        g_pipelineQueue.emplace_front(std::move(pending));"
  "      case PipelinePriority::Blocking:\n        g_urgentPipelineQueue.emplace_front(std::move(pending));")
gcnllr_draw_packet_replace(_gcnllr_pipeline "static std::optional<PendingPipeline> take_pending_pipeline(PipelineRef hash) {"
  "static std::optional<PendingPipeline> take_pending_pipeline(PipelineRef hash) {\n  auto urgent=find_pending_pipeline(g_urgentPipelineQueue,hash);\n  if(urgent!=g_urgentPipelineQueue.end()){auto result=std::move(*urgent);g_urgentPipelineQueue.erase(urgent);g_pendingPipelines.erase(hash);return result;}")
# Wake game-thread waiters before scheduling optional maintenance.
gcnllr_draw_packet_replace(_gcnllr_pipeline [=[  if (queued && --queuedPipelines == 0 && g_gpuCachePrunePending.exchange(false, std::memory_order_acq_rel)) {
    // Prune GPU cache entries after fully loading the pipeline cache.
    gcnllr::hitch::Span prune(GCN_HITCH_CACHE_PRUNE);
    webgpu::cache_prune();
  }
  g_pipelineReadyCv.notify_all();]=]
  [=[  const bool prune=queued && --queuedPipelines==0 && g_gpuCachePrunePending.exchange(false,std::memory_order_acq_rel);
  g_pipelineReadyCv.notify_all();
  if(prune){{std::lock_guard lock{g_pipelineCacheWriterMutex};g_devicePruneRequested=true;}g_pipelineCacheWriterCv.notify_one();}]=])
gcnllr_draw_packet_replace(_gcnllr_pipeline "[] { return g_pipelineCacheWriterStop || !g_pipelineCacheWriteQueue.empty(); }"
  "[] { return g_pipelineCacheWriterStop || g_devicePruneRequested.load() || !g_pipelineCacheWriteQueue.empty(); }")
gcnllr_draw_packet_replace(_gcnllr_pipeline "if (g_pipelineCacheWriterStop && g_pipelineCacheWriteQueue.empty()) {"
  "if (g_pipelineCacheWriterStop && !g_devicePruneRequested.load() && g_pipelineCacheWriteQueue.empty()) {")
gcnllr_draw_packet_replace(_gcnllr_pipeline "    bool writeFailed = false;\n    {\n      sqlite::Transaction tx(g_pipelineCacheDb, Log, true);"
  "    if(g_devicePruneRequested.exchange(false))webgpu::cache_prune();\n    if(batch.empty())continue;\n    bool writeFailed = false;\n    {\n      sqlite::Transaction tx(g_pipelineCacheDb, Log, true);")
gcnllr_draw_packet_replace(_gcnllr_pipeline "static void pipeline_worker() {"
  "static void pipeline_worker(bool urgentOnly=false) {")
# Priority follows the item taken: a draw waiting on it, or preparation, runs
# at normal priority; other work during play runs below normal.
gcnllr_draw_packet_replace(_gcnllr_pipeline
  "    const auto compileBegin = gcnllr::hitch::now();\n    const auto detail = pending.hitchType | (pending.hitchPriority << 8);"
  "    gcnllr::compile_thread_priority(g_pipelinePreparation.load(),pending.hitchPriority>=2u);\n    const auto compileBegin = gcnllr::hitch::now();\n    const auto detail = pending.hitchType | (pending.hitchPriority << 8);")
# A queued item must wake a worker whose predicate accepts it.
gcnllr_draw_packet_replace(_gcnllr_pipeline "  if (notifyWorker) {\n    g_pipelineQueueCv.notify_one();\n  }"
  "  if (notifyWorker) {\n    gcnllr::compile_queue::wake_workers(g_pipelineQueueCv);\n  }")
gcnllr_draw_packet_replace(_gcnllr_pipeline "g_pipelineQueueCv.wait(lock, [] { return next_pipeline_ready() || g_pipelineThreadEnd; });"
  "g_pipelineQueueCv.wait(lock, [urgentOnly] { return next_pipeline_ready(urgentOnly && !g_pipelinePreparation.load()) || g_pipelineThreadEnd; });")
gcnllr_draw_packet_replace(_gcnllr_pipeline "pending = take_next_pipeline();"
  "pending = take_next_pipeline(urgentOnly && !g_pipelinePreparation.load());")
gcnllr_draw_packet_replace(_gcnllr_pipeline
  "    auto result = gcnllr::hitch::compile(pending.hitchType,pending.hitchPriority,pending.hash,pending.create);"
  [=[    wgpu::RenderPipeline result;
    try {
      result=gcnllr::hitch::compile(pending.hitchType,pending.hitchPriority,pending.hash,pending.create);
      if(!result)throw std::runtime_error("Driver returned an empty pipeline");
    } catch(const std::exception& error) {
      {std::lock_guard lock{g_pipelineMutex};g_pendingPipelines.erase(pending.hash);g_pipelineCompileFailed=true;g_pipelineThreadEnd=true;}
      Log.error("Pipeline creation failed key={:x}: {}",pending.hash,error.what());
      g_pipelineReadyCv.notify_all();g_pipelineQueueCv.notify_all();return;
    } catch(...) {
      {std::lock_guard lock{g_pipelineMutex};g_pendingPipelines.erase(pending.hash);g_pipelineCompileFailed=true;g_pipelineThreadEnd=true;}
      Log.error("Pipeline creation failed key={:x}",pending.hash);
      g_pipelineReadyCv.notify_all();g_pipelineQueueCv.notify_all();return;
    }]=])
gcnllr_draw_packet_replace(_gcnllr_pipeline "  ZoneScoped;\n\n  // GXRuntime recomp patch"
  "  ZoneScoped;\n  if(g_pipelineCompileFailed)throw std::runtime_error(\"Graphics pipeline creation failed\");\n\n  // GXRuntime recomp patch")
gcnllr_draw_packet_replace(_gcnllr_pipeline "    const auto waitEnd = gcnllr::hitch::now();"
  "    if(g_pipelineCompileFailed)throw std::runtime_error(\"Graphics pipeline creation failed\");\n    const auto waitEnd = gcnllr::hitch::now();")
gcnllr_draw_packet_replace(_gcnllr_pipeline "      threads = std::clamp<size_t>(std::thread::hardware_concurrency() / 4, 1, 4);"
  "      threads = std::max<size_t>(1,std::thread::hardware_concurrency()>2 ? std::thread::hardware_concurrency()-2 : 1);")
# Compiler workers have a fixed automatic policy, rather than an inherited
# environment strategy. One startup worker is reserved for draw-time urgency.
set(_override [=[      if (const char* env = std::getenv("AURORA_PIPELINE_THREADS")) {
        const long n = std::strtol(env, nullptr, 10);
        if (n >= 1) {
          threads = static_cast<size_t>(std::min(n, 16L));
        }
      }
]=])
gcnllr_draw_packet_replace(_gcnllr_pipeline "${_override}" "")
gcnllr_draw_packet_replace(_gcnllr_pipeline [=[    for (size_t i = 0; i < threads; ++i) {
      g_pipelineThreads.emplace_back(pipeline_worker);
    }]=]
  [=[    const bool reserved=threads>1;
    for(size_t i=0;i<threads-(reserved?1:0);++i)g_pipelineThreads.emplace_back(pipeline_worker,false);
    if(reserved)g_pipelineThreads.emplace_back(pipeline_worker,true);]=])
# Any throw before preparation completes (a failed compile, allocation) joins
# the started workers and resets the cache rather than leaking them.
gcnllr_draw_packet_replace(_gcnllr_pipeline "  g_pipelineThreadEnd = false;"
  "  g_pipelineThreadEnd = false;\n  g_pipelinePreparation=true;g_pipelineCompileFailed=false;g_devicePruneRequested=false;\n  struct PreparationGuard {\n    bool armed=true;\n    ~PreparationGuard(){if(armed){g_pipelinePreparation=false;try{shutdown_pipeline_cache();}catch(...){}}}\n  } preparationGuard;")
gcnllr_draw_packet_replace(_gcnllr_pipeline "  g_pipelineQueue.clear();"
  "  g_pipelineQueue.clear();g_urgentPipelineQueue.clear();")
gcnllr_draw_packet_replace(_gcnllr_pipeline "  if (loadedCount) {\n    const auto elapsed"
  "  if(g_pipelineCompileFailed)throw std::runtime_error(\"Graphics preparation failed\");\n  g_pipelinePreparation=false;\n  preparationGuard.armed=false;\n  if (loadedCount) {\n    const auto elapsed")
gcnllr_draw_packet_replace(_gcnllr_pipeline "if (g_pendingPipelines.empty()) break;"
  "if (g_pendingPipelines.empty() || g_pipelineCompileFailed || g_pipelineThreadEnd) break;")
