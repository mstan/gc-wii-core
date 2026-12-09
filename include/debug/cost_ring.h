/* SPDX-License-Identifier: MIT */
#ifndef GCN_DEBUG_COST_RING_H
#define GCN_DEBUG_COST_RING_H

#include "common/types.h"
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

#define GCN_COST_RING_CAPACITY 16384u
#define GCN_COST_THREAD_CAPACITY 16u
#ifndef GCN_COST_RING_ENABLED
#define GCN_COST_RING_ENABLED 1
#endif

typedef enum {
    GCN_COST_HOST,
    GCN_COST_DISPATCH,
    GCN_COST_GUEST,
    GCN_COST_INVALIDATE,
    GCN_COST_FIFO,
    GCN_COST_TIME,
    GCN_COST_VIDEO,
    GCN_COST_DSP,
    GCN_COST_AI,
    GCN_COST_DI,
    GCN_COST_IOS,
    GCN_COST_IPC,
    GCN_COST_GRAPHICS,
    GCN_COST_BUCKET_COUNT
} GcnCostBucket;

typedef struct {
    u32 thread;
    u64 cycles;
} GcnCostThread;

/* Measured coarse partitions cover the complete simulation-thread interval.
 * Execution includes demand-driven device observations inside native code.
 * The finer sampled buckets below are a separate, non-additive breakdown. */
typedef enum {
    GCN_COST_OWNER_HOST,GCN_COST_OWNER_EXECUTION,GCN_COST_OWNER_DEVICES,
    GCN_COST_OWNER_GRAPHICS,GCN_COST_OWNER_COUNT
} GcnCostOwner;

/* Reasons a certified host-renderer exclusion cannot be used for a field. */
typedef enum {
    GCN_COST_RENDERER_GUEST=1u,GCN_COST_RENDERER_IOS=2u,
    GCN_COST_RENDERER_PACING=4u,GCN_COST_RENDERER_FIELD=8u,
    GCN_COST_RENDERER_NONLOCAL=16u,GCN_COST_RENDERER_PAIRING=32u,
    GCN_COST_RENDERER_OVERFLOW=64u,GCN_COST_RENDERER_RESET=128u
} GcnCostRendererInvalid;

typedef struct {
    u64 field,guest_cycles,wall_ns,turns,sampled_turns;
    u64 sampled_ns[GCN_COST_BUCKET_COUNT];
    u64 measured_ns[GCN_COST_OWNER_COUNT];
    GcnCostThread threads[GCN_COST_THREAD_CAPACITY];
    u64 no_thread_cycles,other_thread_cycles,idle_skipped_cycles;
    u32 thread_count;
    /* Annotations are independent of the raw timing partitions above. A VI
     * callback announces the period starting at its boundary; period_ns is
     * the previous announcement and is known only for one complete interval. */
    u64 period_ns,next_period_ns,period_sum_ns,pacing_wait_ns,work_ns;
    u64 field_span,vi_boundaries,output_publication,output_publication_delta;
    u32 unknown_periods;
    bool period_known,field_span_known,aggregated,wait_clamped,counter_reset;
    bool output_publication_known,output_delta_known,output_publication_reset;
    /* This is a subset of EXECUTION, never an extra raw owner partition. */
    u64 non_input_renderer_execution_ns;
    u64 renderer_scope_begin_calls,renderer_scope_end_calls,renderer_scope_matched_ends;
    u32 renderer_scope_max_depth,renderer_scope_open_depth;
    u32 renderer_scope_errors,renderer_scope_invalid_reasons;
    bool renderer_scope_valid;
} GcnCostField;

/* Frequent scopes are sampled once per 257 turns. Recorded nanoseconds are
 * raw exclusive sample totals, with both denominators retained per field.
 * Readers must report the sampling estimate and its residual against wall
 * time. No rescaling to force agreement with wall time occurs here. */
extern bool gcn_cost_sampling;
unsigned gcn_cost_boundary(unsigned bucket);

static inline unsigned gcn_cost_enter(GcnCostBucket bucket) {
#if GCN_COST_RING_ENABLED
    return gcn_cost_sampling ? gcn_cost_boundary((unsigned)bucket) : GCN_COST_HOST;
#else
    (void)bucket;
    return GCN_COST_HOST;
#endif
}

static inline void gcn_cost_leave(unsigned previous) {
#if GCN_COST_RING_ENABLED
    if(gcn_cost_sampling)gcn_cost_boundary(previous);
#else
    (void)previous;
#endif
}

/* A compiled-OFF provider keeps every exported operation clock-free and
 * inert even before init; JSON explicitly reports disabled with no fields. */
void gcn_cost_init(u64 guest_cycles);
void gcn_cost_begin_turn(u64 guest_cycles,u32 current_thread);
void gcn_cost_end_turn(u64 guest_cycles);
void gcn_cost_owner_boundary(GcnCostOwner);
/* Account thread changes inside an event-owner turn without adding clocks. */
void gcn_cost_thread_boundary(u64 guest_cycles,u32 current_thread);
void gcn_cost_note_idle(u64 skipped_cycles);
/* These annotations read no clock. Consumers must compile out any additional
 * wait-clock reads when GCN_COST_RING_ENABLED is false. Waits stay in the raw
 * owner/sample totals. Publication means a copy generation, not pixel change. */
void gcn_cost_note_pacing_wait_ns(u64 elapsed_ns);
void gcn_cost_note_vi_boundary(u64 next_period_ns);
void gcn_cost_note_output_publication(u64 serial);
/* Only a consumer-certified synchronous non-input body may enter this scope.
 * Nested scopes count their union once. A clean matching outer return commits
 * EXECUTION-only time; contamination makes the whole field exclusion invalid.
 * Tokens remain distinct across init. Zero is the disabled/uninitialized token.
 * Actual guest/IOS entry must report invalidation even on unsampled turns. */
u64 gcn_cost_renderer_scope_begin(void);
void gcn_cost_renderer_scope_end(u64 token,bool normal_return);
void gcn_cost_renderer_scope_invalidate(u32 reasons);
void gcn_cost_finish_field(u64 field,u64 guest_cycles);
void gcn_cost_write_json(FILE*,u32 limit);

#ifdef __cplusplus
}
#endif
#endif
