/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_NATIVE_RENDER_PATH_H
#define GCNLLR_NATIVE_RENDER_PATH_H
/* Session renderer path and host render profile of the native GX service.
 *
 * The retail renderer draws a material either with its specialized pipeline
 * or with the general fallback. The two rasterize different bytes, which GPU
 * copies, EFB peeks and copy materialization publish into guest memory. The
 * specialized pipeline compiles asynchronously, so without a session the
 * choice follows host compile progress. A session (record/replay) owns the
 * choice through this hook. */
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

#define GCNLLR_RENDER_PATH_ABI 2u

/* GcnllrRenderPathDraw.requested / .drawn */
#define GCNLLR_RENDER_PATH_SPECIALIZED 1u
#define GCNLLR_RENDER_PATH_GENERAL 2u
/* A general-only material the general path did not draw. */
#define GCNLLR_RENDER_PATH_SKIPPED 3u

/* One retail draw that reached pipeline selection. The hook sees every such
 * draw, in guest command-stream order: the set depends on guest state and
 * this build only, never on host capabilities or compile progress. */
typedef struct GcnllrRenderPathDraw {
    /* The specialized pipeline (the pipeline cache's identity of its config,
     * which includes the host sample count); 0 when specialized is 0. */
    uint64_t pipeline;
    /* GcnFallbackReason (hitch_ring.h). At decide: why the general path cannot
     * draw this material here (GCN_FALLBACK_READY: it can). At drawn: why the
     * general path did not draw it after being requested, else unchanged. */
    uint32_t refusal;
    /* The refusal follows from a host capability (render profile), not from
     * guest state: another host may draw this material on the general path. */
    uint8_t host_refusal;
    /* The material has a specialized recipe. */
    uint8_t specialized;
    /* The specialized pipeline had compiled when decide was called. */
    uint8_t ready;
    /* decide's answer applies only when this is 1: specialized and the
     * general path can draw it (refusal == GCN_FALLBACK_READY). */
    uint8_t choice;
    /* drawn only: the path decided (GCNLLR_RENDER_PATH_SPECIALIZED/GENERAL). */
    uint8_t requested;
    /* drawn only: the path that actually drew (or SKIPPED). */
    uint8_t drawn;
    uint8_t reserved[2];
} GcnllrRenderPathDraw;

typedef struct GcnllrRenderPathHook {
    uint32_t abi;  /* GCNLLR_RENDER_PATH_ABI */
    uint32_t size; /* sizeof(GcnllrRenderPathHook) */
    /* Called on the FIFO translation thread before the draw is recorded.
     * Nonzero selects the specialized pipeline (compiled first, blocking, when
     * not ready); zero selects the general path. Ignored unless draw->choice. */
    int (*decide)(void* user, const GcnllrRenderPathDraw* draw);
    /* Optional. Called for the same draw once its path is final, before the
     * draw is recorded, with requested/drawn filled. */
    void (*drawn)(void* user, const GcnllrRenderPathDraw* draw);
    void* user;
} GcnllrRenderPathHook;

/* Machine (FIFO owner) thread only; never from inside decide/drawn or another
 * renderer callback (it completes queued FIFO work first). Installs a
 * copy of *hook, or clears with NULL. First completes every FIFO command
 * submitted before the call, so the change takes effect at that guest
 * command-stream position. When it returns, no call to the previous hook is
 * running or will run: its user data may be released.
 * Returns how this renderer chooses pipelines: 1 the retail general fallback
 * may draw while a specialized pipeline compiles, so the hook decides it;
 * 2 every pipeline is created blocking, so no choice depends on host timing;
 * 0 another renderer mode whose choices this hook does not own; -1 refused
 * (re-entrant call, or an invalid hook). */
int gcnllr_native_gx_set_render_path(const GcnllrRenderPathHook* hook);

/* Every pipeline compiled now. Returns the total; writes min(total, capacity)
 * pipeline identities, comparable with GcnllrRenderPathDraw.pipeline. */
uint32_t gcnllr_native_gx_ready_pipelines(uint64_t* out, uint32_t capacity);

/* Host properties that change which path can draw a material or the bytes a
 * GPU copy produces. Settled when the renderer starts; a session records the
 * profile once and compares it before replay. */
#define GCNLLR_GX_CAP_DUAL_SOURCE_BLENDING 1u
#define GCNLLR_GX_CAP_BC_TEXTURES 2u
#define GCNLLR_GX_CAP_ASTC_TEXTURES 4u
#define GCNLLR_GX_CAP_TEXTURE_SWIZZLE 8u
#define GCNLLR_GX_CAP_CORE_FEATURES 16u
#define GCNLLR_GX_CAP_DEVICE_LOCK 32u
#define GCNLLR_GX_RENDER_PROFILE_ABI 1u
typedef struct GcnllrNativeGxRenderProfile {
    uint32_t abi;            /* GCNLLR_GX_RENDER_PROFILE_ABI */
    uint32_t size;           /* sizeof(GcnllrNativeGxRenderProfile) */
    uint32_t capabilities;   /* GCNLLR_GX_CAP_* */
    uint32_t msaa_samples;   /* main render target sample count (pipeline identities include it) */
    uint32_t internal_scale; /* EFB raster scale at the call */
    uint32_t texture_anisotropy;
    uint32_t depth_format;   /* WebGPU texture format of the EFB depth buffer */
    uint32_t ubershader;     /* general-shader ubershader mode of the pipeline cache */
    uint32_t backend;        /* WebGPU backend type */
    uint32_t vendor_id, device_id;
    uint32_t render_path;    /* the mode gcnllr_native_gx_set_render_path returns */
} GcnllrNativeGxRenderProfile;
/* Machine thread. Returns 1 and fills *out after the renderer started, else 0. */
int gcnllr_native_gx_render_profile(GcnllrNativeGxRenderProfile* out);

/* Information only: the GPU and driver, one line without a newline. Returns 1
 * after the renderer started, else 0 with an empty string. Any thread. */
int gcnllr_native_gx_adapter_identity(char* out, uint32_t size);

#ifdef __cplusplus
}
#endif
#endif
