# SPDX-License-Identifier: MIT
# Compose AFTER adapt_window/adapt_retail, retaining all existing adaptations.
if(GCNLLR_RENDER_PIPELINE STREQUAL "retail" AND GCNLLR_GPU_FRAME_PACKETS)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_LIST_DIR}/total_fallback.py"
    "${CMAKE_CURRENT_LIST_DIR}/total_fallback.hpp"
    "${CMAKE_CURRENT_LIST_DIR}/total_fallback_pipeline.inc"
    "${CMAKE_CURRENT_LIST_DIR}/retail_fallback.inc"
    "${CMAKE_CURRENT_LIST_DIR}/retail_fallback_api.hpp")
  set(_total_dir "${CMAKE_BINARY_DIR}/gcnllr-services/adapted")
  # This one generated header is used by the three composed gfx consumers and
  # native callers. No donor source or header is patched in place.
  foreach(_kind IN ITEMS header core uber draw)
    if(_kind STREQUAL "header")
      set(_input "${GXRUNTIME_DIR}/graphics/aurora/lib/gfx/gxcore_draw.hpp")
      set(_output "${_total_dir}/gxcore_draw.hpp")
    elseif(_kind STREQUAL "core")
      set(_input "${_gcnllr_core_path}")
      set(_output "${_gcnllr_core_path}")
    elseif(_kind STREQUAL "draw")
      set(_input "${_gcnllr_draw_path}")
      set(_output "${_gcnllr_draw_path}")
    else()
      set(_input "${GXRUNTIME_DIR}/graphics/gxcore/src/gxcore_uber.cpp")
      set(_output "${_total_dir}/total_gxcore_uber.cpp")
    endif()
    execute_process(COMMAND "${GCNLLR_PYTHON_EXECUTABLE}" -B
      "${CMAKE_CURRENT_LIST_DIR}/total_fallback.py" --kind "${_kind}"
      --source "${_input}" --output "${_output}" --root "${CMAKE_CURRENT_LIST_DIR}"
      COMMAND_ERROR_IS_FATAL ANY)
  endforeach()
  get_target_property(_total_sources gxruntime_gxcore SOURCES)
  list(FIND _total_sources src/gxcore_uber.cpp _total_uber_index)
  if(_total_uber_index EQUAL -1)
    message(FATAL_ERROR "Pinned GXCore general shader source differs")
  endif()
  list(REMOVE_ITEM _total_sources src/gxcore_uber.cpp)
  list(APPEND _total_sources "${_total_dir}/total_gxcore_uber.cpp")
  set_property(TARGET gxruntime_gxcore PROPERTY SOURCES "${_total_sources}")
  foreach(_target IN ITEMS aurora_gx gcnllr-native-gx)
    target_include_directories(${_target} BEFORE PRIVATE "${_total_dir}")
  endforeach()
endif()
