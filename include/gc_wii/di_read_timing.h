/* SPDX-License-Identifier: MIT */
#ifndef GC_WII_DI_READ_TIMING_H
#define GC_WII_DI_READ_TIMING_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* Caller-owned guest-clock and optical read-buffer state. The same policy is
 * used by the maintained device floor and native disc consumers. No host I/O
 * or host-clock wait occurs here. Preserve this state in current-build saves. */
typedef struct GcnDiReadTiming {
    uint32_t core_clock;
    uint64_t now_cycles;
    uint64_t read_buffer_start_offset;
    uint64_t read_buffer_end_offset;
    uint64_t read_buffer_start_time;
    uint64_t read_buffer_end_time;
} GcnDiReadTiming;

/* Return a relative guest-cycle completion delay and update read-ahead state.
 * A zero clock or empty read is invalid and returns zero without mutation. */
uint64_t gcn_di_read_delay(GcnDiReadTiming* timing, uint64_t offset, uint32_t length);

#ifdef __cplusplus
}
#endif
#endif
