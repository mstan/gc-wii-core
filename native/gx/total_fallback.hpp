// SPDX-License-Identifier: MIT
#pragma once
#include <gxruntime/gxcore/shader.hpp>
#include <array>
#include <cstdint>
#include <string>

namespace gcnllr::fallback {
// The retail fallback keeps all eight UVs independent of N/B/T. Two additional
// attributes pack UV5/6 and UV7, reaching WebGPU's portable 16-attribute limit.
inline constexpr uint32_t vertex_floats = gxruntime::gxcore::kVertexFloats + 6;
inline constexpr uint32_t vertex_bytes = vertex_floats * sizeof(float);
inline thread_local bool vertex_mode{};
struct VertexMode {
  bool previous=vertex_mode;
  VertexMode(){vertex_mode=true;}
  ~VertexMode(){vertex_mode=previous;}
};
inline uint32_t decoded_vertex_floats() {
  return vertex_mode ? vertex_floats : gxruntime::gxcore::kVertexFloats;
}
struct VertexConstants {
  gxruntime::gxcore::VertexShaderConstants base;
  float post_matrices[24][4]{};
  // width in logical pixels, tex offset, render width/height.
  float line[4]{};
  // logical width/height, reserved; line mode/mask travel in pixel.extra.
  float viewport[4]{};
};
static_assert(sizeof(VertexConstants)==sizeof(gxruntime::gxcore::VertexShaderConstants)+26u*16u);
}
namespace gxruntime::gxcore {
std::string generate_total_fallback_wgsl(bool dual_source, bool writes_depth, bool depth_only);
}
