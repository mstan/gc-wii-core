# SPDX-License-Identifier: MIT
"""Strict composition of the pinned general planner/shader; donor stays read-only."""
from pathlib import Path
import argparse


def once(text, old, new):
    if text.count(old) != 1:
        raise ValueError('Total fallback anchor differs: ' + old[:100])
    return text.replace(old, new, 1)


def header(text, root):
    for required in ('const ResidentGeometry* resident = nullptr;',
                     'PipelineRef resident_pipeline_ref(const PipelineConfig& config);'):
        if text.count(required) != 1:
            raise ValueError('Total fallback requires the composed resident draw header: ' + required)
    text = once(text, 'constexpr uint32_t GXCorePipelineConfigVersion = 13;',
                'constexpr uint32_t GXCorePipelineConfigVersion = 14;')
    text = once(text, '  bool tev = false;', '  bool totalFallback = false;\n  bool tev = false;')
    return once(text, '  uint32_t depthOnly = 0;', '''  uint32_t depthOnly = 0;
  // General and exact pipelines share explicit fixed-function raster state.
  uint32_t polygonOffsetBits = 0;
  uint32_t polygonOffsetScaleBits = 0;
  uint32_t polygonOffsetClampBits = 0;
  uint32_t vertexLayout = 0; // 0 canonical SDK, 1 total retail fallback.''')


def core(text, root):
    text = '#include "' + (root / 'total_fallback.hpp').as_posix() + '"\n' + text
    text = once(text, 'static bool raw_tex_hi_in_nbt(const WalkLayout& walk) {',
                'static bool raw_tex_hi_in_nbt(const WalkLayout& walk) {\n  if (gcnllr::fallback::vertex_mode) return false;')
    text = once(text, 'walk.uv_mask & (key.raw_tex_hi_in_nbt != 0u ? 0xFFu : (1u << kMaxRawTexCoords) - 1u)',
                'walk.uv_mask & (gcnllr::fallback::vertex_mode || key.raw_tex_hi_in_nbt != 0u ? 0xFFu : (1u << kMaxRawTexCoords) - 1u)')
    if text.count('kVertexFloats') != 3:
        raise ValueError('Pinned decoded-vertex stride uses changed')
    text = text.replace('kVertexFloats', 'gcnllr::fallback::decoded_vertex_floats()')
    text = once(text, '        } else if (tex_hi_in_nbt && entry.out_slot < 8u) {', '''        } else if (gcnllr::fallback::vertex_mode && entry.out_slot < 8u) {
          dst = out_vertex + kVertexFloats + 2u * (entry.out_slot - kMaxRawTexCoords);
        } else if (tex_hi_in_nbt && entry.out_slot < 8u) {''')
    text = once(text, '          ++counters.texgen_source_binormal;',
                '          ++counters.texgen_source_binormal;\n          if (gcnllr::fallback::vertex_mode) unsupported_source = false;')
    return text


def uber(text, root):
    first = text.index('constexpr const char* kBody = R"WGSL(') + len('constexpr const char* kBody = R"WGSL(')
    last = text.index(')WGSL";', first)
    body = text[first:last]
    body = once(body, '    normalmatrices: array<vec4f, 32>,', '''    normalmatrices: array<vec4f, 32>,
    post_matrices: array<vec4f, 24>,
    line: vec4f,
    viewport: vec4f,''')
    body = once(body, '    @location(13) texmtxidx_hi: u32,', '''    @location(13) texmtxidx_hi: u32,
    @location(14) rawtex56: vec4f,
    @location(15) rawtex7: vec2f,''')
    body = once(body, '        default: { return in.rawtex4; }', '''        case 4u: { return in.rawtex4; }
        case 5u: { return in.rawtex56.xy; }
        case 6u: { return in.rawtex56.zw; }
        default: { return in.rawtex7; }''')
    body = once(body, 'posidx = i32(in.posmtx);', 'posidx = i32(in.posmtx & 63u);')
    body = once(body, '    o.pos = clip;', '''    let line_mode = psc.extra.y;
    let corner = (in.posmtx >> 6u) & 3u;
    if (line_mode != 0u) {
        let scale = vsc.line.zw / max(vsc.viewport.xy, vec2f(1.0));
        let width = vsc.line.x * min(scale.x, scale.y);
        var offset: vec2f;
        if (line_mode == 3u) {
            offset = vec2f(select(-1.0, 1.0, (corner & 1u) != 0u), select(-1.0, 1.0, corner >= 2u)) * width * 0.5;
        } else {
            let partner_idx = bitcast<u32>(in.rawtex56.w) & 63u;
            let pp = vec4f(in.rawtex56.xyz, 1.0);
            let pv = vec4f(dot(vsc.transformmatrices[partner_idx], pp), dot(vsc.transformmatrices[partner_idx+1u], pp),
                           dot(vsc.transformmatrices[partner_idx+2u], pp), 1.0);
            let pc = vec4f(dot(vsc.projection[0], pv), dot(vsc.projection[1], pv), dot(vsc.projection[2], pv), dot(vsc.projection[3], pv));
            var delta = (pc.xy / pc.w - clip.xy / clip.w) * vsc.line.zw * 0.5;
            if (corner >= 2u) { delta = -delta; }
            var dir = vec2f(1.0, 0.0);
            if (dot(delta, delta) > 1e-10) { dir = normalize(delta); }
            offset = vec2f(-dir.y, dir.x) * width * 0.5 * select(-1.0, 1.0, (corner & 1u) != 0u);
        }
        clip = vec4f(clip.xy + offset * 2.0 / vsc.line.zw * clip.w, clip.zw);
    }
    o.pos = clip;''')
    body = once(body, '    let needs_normal_bank = has_posidx && (lit || has_emboss);',
                '    let needs_normal_bank = has_posidx;')
    # Match the specialized shader's absent-normal input and guarded normalize.
    body = once(body, '    var normal_in = vsc.cached_normal.xyz;', '    var normal_in = vec3f(1.0, 0.0, 0.0);')
    body = once(body, '    var vc0 = vec4f(1.0);\n    if (hc0) { vc0 = in.rawcolor0; } else if (hc1) { vc0 = in.rawcolor1; }\n    var vc1 = vec4f(1.0);\n    if (hc0 && hc1) { vc1 = in.rawcolor1; }',
                '    var vc0 = vec4f(0.0);\n    if (hc0) { vc0 = in.rawcolor0; }\n    var vc1 = vec4f(0.0);\n    if (hc1) { vc1 = in.rawcolor1; }')
    body = body.replace('_normal = normalize(vec3f(', '_normal = vec3f(')
    if body.count('normal_in)));') != 2:
        raise ValueError('Pinned normal transform ending differs')
    body = body.replace('normal_in)));', 'normal_in));')
    body = once(body, '    if (lit0) { o.color0 =',
                '    if (dot(_normal,_normal)>1e-10) { _normal=normalize(_normal); }\n    if (lit0) { o.color0 =')
    # Colour-source texgens read the lit channel (o.color0/1), as the
    # specialized shader's texgen_color/cc outputs do; keep the donor's form.
    for channel in ('0', '1'):
        if body.count('uvs[i] = vec3f(o.color' + channel + '.x, o.color' + channel + '.y, 1.0);') != 1:
            raise ValueError('Pinned colour-source texgen differs: COLOR' + channel)
    body = once(body, '        } else if (row == 1u) {\n            if (has_normal) { coord = vec4f(in.rawnormal, 1.0); }', '''        } else if (row == 1u) {
            coord = vec4f(normal_in, 1.0);
        } else if (row == 3u) {
            coord = vec4f(binormal_in, 1.0);
        } else if (row == 4u) {
            coord = vec4f(tangent_in, 1.0);''')
    body = body.replace('row < 5u + MAX_RAWTEX', 'row < 13u')
    a = body.index('        } else if (row >= 5u + MAX_RAWTEX')
    b = body.index('\n        }\n        if (kb(tg + TG_inputform)', a)
    body = body[:a] + body[b:]
    # A post transform must follow normalization, including indexed matrices.
    body = once(body, '            if (uv.z == 0.0) { uv = vec3f(clamp(uv.xy * 0.5, vec2f(-1.0), vec2f(1.0)), uv.z); }', '''            let flags = kb(tg + TG_flags);
            if ((flags & 1u) != 0u) { uv = normalize(uv); }
            if ((flags & 2u) != 0u) {
                let c = vec4f(uv, 1.0);
                uv = vec3f(dot(c, vsc.post_matrices[3u*i]), dot(c, vsc.post_matrices[3u*i+1u]), dot(c, vsc.post_matrices[3u*i+2u]));
            }
            if (!proj) { uv.z = 1.0; }''')
    # SRTG also observes normalize/post in the specialized shader.
    body = once(body, '    }\n    o.uv0 = uvs[0];', '''        if (ty == 2u || ty == 3u) {
            var uv = uvs[i];
            let flags = kb(tg + TG_flags);
            if ((flags & 1u) != 0u) { uv = normalize(uv); }
            if ((flags & 2u) != 0u) {
                let c = vec4f(uv, 1.0);
                uv = vec3f(dot(c, vsc.post_matrices[3u*i]), dot(c, vsc.post_matrices[3u*i+1u]), dot(c, vsc.post_matrices[3u*i+2u]));
            }
            uvs[i] = vec3f(uv.xy, 1.0);
        }
        if (((psc.extra.z >> i) & 1u) != 0u) {
            if (line_mode == 3u && (corner & 1u) != 0u) { uvs[i].x += vsc.line.y; }
            if ((line_mode == 3u && corner >= 2u) || (line_mode != 0u && line_mode != 3u && (corner & 1u) != 0u)) { uvs[i].y += vsc.line.y; }
        }
    }
    o.uv0 = uvs[0];''')
    # Fragment-private last texture sample is exactly the Z-texture source.
    body = once(body, 'fn tev(in: VertexOut) -> vec4i {',
                'var<private> total_ztex_sample: vec4i;\nfn tev(in: VertexOut) -> vec4i {')
    body = once(body, '    return prev;\n}\n\n// emit_fog', '    total_ztex_sample = rawtextemp;\n    return prev;\n}\n\n// emit_fog')
    body = body.replace('uv.xy / max(uv.z, 1e-6)', 'uv.xy / uv.z')
    body = body.replace('in.uv0.xy / max(in.uv0.z, 1e-6)', 'in.uv0.xy / in.uv0.z')
    # Match the specialized shader where that is a contained change: it has
    # no numColorChans zeroing, no fog range adjustment, and blends fog as a
    # float mix (the framebuffer then quantizes).
    body = once(body, '    let nchans = kb(K_num_color_chans);\n'
                '    if (nchans == 0u) { o.color0 = vec4f(0.0); }\n'
                '    if (nchans <= 1u) { o.color1 = vec4f(0.0); }\n', '')
    range_begin = '    if (kb(K_fog_range) != 0u) {'
    range_end = '    var fogv = clamp(ze - psc.fogf.y, 0.0, 1.0);'
    if body.count(range_begin) != 1 or body.count(range_end) != 1:
        raise ValueError('Pinned fog range adjustment differs')
    a = body.index(range_begin)
    b = body.index(range_end, a)
    body = body[:a] + body[b:]
    body = once(body, '    let ifog = i32(round(fogv * 256.0));\n'
                '    return vec4i((prev.rgb * (256 - ifog) + psc.fogcolor.rgb * ifog) >> vec3u(8u), prev.a);',
                '    return vec4i(vec3i(round(mix(vec3f(prev.rgb), vec3f(psc.fogcolor.rgb), fogv))), prev.a);')
    extension = '\nnamespace {\nconstexpr const char* kTotalBody = R"TOTAL(' + body + ')TOTAL";\n}\n'
    extension += '''
std::string generate_total_fallback_wgsl(bool dual_source, bool writes_depth, bool depth_only) {
  std::string out;
  if (dual_source) out += "enable dual_source_blending;\\n";
  emit_key_layout(out);
  define(out, "TG_flags", offsetof(TexGenKey, pad0));
  define(out, "K_ztex_op", offsetof(ShaderKey, ztex_op));
  define(out, "K_ztex_type", offsetof(ShaderKey, ztex_type));
  out += kTotalBody;
  if (depth_only) {
    out += "@fragment fn fs_main(in: VertexOut) -> @location(0) vec4f { return vec4f(0.0); }\\n";
    return out;
  }
  out += "struct TotalFragmentOut { @location(0) ";
  if (dual_source) out += "@blend_src(0) ";
  out += "color: vec4f,";
  if (dual_source) out += "@location(0) @blend_src(1) blend: vec4f,";
  if (writes_depth) out += "@builtin(frag_depth) depth: f32,";
  out += "};\\n@fragment fn fs_main(in: VertexOut) -> TotalFragmentOut { let c = shade(in); var o: TotalFragmentOut; o.color=c;";
  if (dual_source) out += "o.color=vec4f(c.rgb,f32(kb(K_dst_alpha))/255.0);o.blend=vec4f(0.0,0.0,0.0,c.a);";
  if (writes_depth) out += R"DEPTH(
    let t=total_ztex_sample;
    var z=t.r*65536+t.g*256+t.b;
    let ty=kb(K_ztex_type);
    if(ty==0u){z=t.a;} else if(ty==1u){z=t.r+t.a*256;}
    z+=psc.zbias.w;
    if(kb(K_ztex_op)==1u){z+=i32((1.0-in.pos.z)*16777216.0);}
    o.depth=1.0-f32(z&0xFFFFFF)/16777216.0;
  )DEPTH";
  out += "return o;}\\n";
  return out;
}
'''
    return once(text, '} // namespace gxruntime::gxcore', extension + '\n} // namespace gxruntime::gxcore')


def draw(text, root):
    text = ('#include "' + (root / 'total_fallback.hpp').as_posix() + '"\n#include "' +
            (root / 'depth_bias.hpp').as_posix() + '"\n#include <bit>\n#include <cmath>\n' + text)
    text = once(text, 'wgpu::RenderPipeline create_pipeline(const PipelineConfig& config) {',
                '#include "' + (root / 'total_fallback_pipeline.inc').as_posix() + '''"
wgpu::RenderPipeline create_pipeline(const PipelineConfig& config) {
  if (config.vertexLayout == 1u && (config.depthOnly == 2u || config.depthOnly == 3u)) return create_total_pipeline(config);''')
    start = text.index('void render(const DrawData& data,')
    end = text.index('\nvoid note_frame_presented()', start)
    render = text[start:end]
    render = once(render, '  const uint32_t firstIndex =',
                  '  const uint32_t totalStride = data.totalFallback ? gcnllr::fallback::vertex_bytes : gxc::kVertexStrideBytes;\n  const uint32_t firstIndex =')
    render = render.replace('gxc::kVertexStrideBytes', 'totalStride')
    render = render.replace(': totalStride;', ': gxc::kVertexStrideBytes;', 1)
    # The general layout declares all four groups, its depth-only variant too:
    # bind the texture group before the prepass draws. Rebinding the colour
    # pipeline below clears the tracked group, so the TEV path binds it again.
    render = once(render, '  if (data.depthPipeline != 0) {\n    draw(false);', '''  if (data.depthPipeline != 0) {
    if (data.totalFallback && data.textureBindGroup != 0) {
      const auto& group = find_bind_group(data.textureBindGroup);
      if (group.Get() != g_pass.group3) {
        pass.SetBindGroup(3, group);
        g_pass.group3 = group.Get();
      }
    }
    draw(data.totalFallback);''')
    text = text[:start] + render + text[end:]
    return once(text, 'void shutdown() {', 'void shutdown() {\n  release_total_pipelines();')


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--kind', choices=('header', 'core', 'uber', 'draw'), required=True)
    p.add_argument('--source', type=Path, required=True)
    p.add_argument('--output', type=Path, required=True)
    p.add_argument('--root', type=Path, required=True)
    a = p.parse_args()
    a.output.parent.mkdir(parents=True, exist_ok=True)
    a.output.write_text(globals()[a.kind](a.source.read_text(encoding='utf-8'), a.root), encoding='utf-8', newline='\n')
