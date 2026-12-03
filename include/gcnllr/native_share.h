/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>
#include <stdio.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Guest CPU owner-thread counter; dispatches can retire multiple opcodes. */
extern uint64_t gcn_native_retired_instructions;
static inline void gcn_native_note_instruction(void) {++gcn_native_retired_instructions;}
#ifdef __cplusplus
}
#endif

/* One line per guest processor. Replaced processors have no guest instruction
 * stream: label that basis explicitly instead of inventing retired opcodes. */
static inline void gcn_native_share_report(const char* processor,uint64_t native,
                                          uint64_t interpreted,int replaced) {
    const double total=(double)native+(double)interpreted;
    const double share=total ? 100.0*(double)native/total : (replaced ? 100.0 : 0.0);
    fprintf(stderr,"[native-share] processor=%s native=%.4f%% interpreted=%.4f%% native_instructions=%llu interpreted_instructions=%llu basis=%s\n",
        processor,share,total ? 100.0-share : 0.0,(unsigned long long)native,
        (unsigned long long)interpreted,replaced ? "native-replacement-no-guest-stream" : total ? "guest-instructions" : "inactive");
}
