# SPDX-License-Identifier: MIT
# Compose the maintained SQLite persistence codec with a bounded decoded layer
# and batched writer. Keep Dawn's driver/backend key and the existing DB schema.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/device_blob_cache.inc")
string(FIND "${_gcnllr_device_cache}" "size_t load_from_cache(" _load)
string(FIND "${_gcnllr_device_cache}" "void store_to_cache(" _store)
string(FIND "${_gcnllr_device_cache}" "void cache_prune() {" _prune)
if(_load LESS 0 OR _store LESS _load OR _prune LESS _store)
  message(FATAL_ERROR "Pinned device blob cache boundaries differ")
endif()
string(SUBSTRING "${_gcnllr_device_cache}" 0 ${_load} _prefix)
math(EXPR _store_size "${_prune}-${_store}")
string(SUBSTRING "${_gcnllr_device_cache}" ${_store} ${_store_size} _persist)
string(SUBSTRING "${_gcnllr_device_cache}" ${_prune} -1 _tail)
string(REPLACE "void store_to_cache(" "static bool persist_device_blob(" _persist "${_persist}")
string(REPLACE "  std::lock_guard lock(cache_mutex);\n" "" _persist "${_persist}")
gcnllr_draw_packet_replace(_persist [=[  sqlite::Transaction tx(db, Log, true);
  if (!tx) {
    Log.error("Failed to open store transaction");
    return;
  }
]=] "")
string(REPLACE "  tx.commit();\n" "" _persist "${_persist}")
string(REPLACE "    return;" "    return false;" _persist "${_persist}")
gcnllr_draw_packet_replace(_persist "  const void* storedValue = value;"
  "  struct Reset {~Reset(){sqlite3_reset(store_stmt);sqlite3_clear_bindings(store_stmt);}} reset;\n  const void* storedValue = value;")
gcnllr_draw_packet_replace(_persist "  cache_keys_used.push_back(keyHash);"
  "  cache_keys_used.push_back(keyHash);\n  return true;")
string(REPLACE "void cache_prune() {" "static void prune_device_blobs() {" _tail "${_tail}")
string(REPLACE "void cache_shutdown() {" "static void shutdown_device_blobs() {" _tail "${_tail}")
file(READ "${CMAKE_CURRENT_LIST_DIR}/device_blob_cache.inc" _layer)
gcnllr_draw_packet_replace(_tail "} // namespace aurora::webgpu"
  "${_layer}\n} // namespace aurora::webgpu")
set(_gcnllr_device_cache "${_prefix}${_persist}${_tail}")
string(PREPEND _gcnllr_device_cache "#include <algorithm>\n#include <condition_variable>\n#include <deque>\n#include <memory>\n#include <thread>\n#include <unordered_map>\n#include \"${CMAKE_CURRENT_LIST_DIR}/hitch_sink.hpp\"\n")
target_include_directories(aurora_core PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../../include")
