// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
#define ZORN_CENSUS_MAX_THREADS 32u
typedef struct ZornThreadCensus26 {
    uint32_t present, active, total, sampled, runnable, waiting, portReceive, other, truncated;
    uint64_t waitHints;
} ZornThreadCensus26;
#ifdef __cplusplus
extern "C" {
#endif
void zorn26_posterboard_thread_census(int32_t pid, ZornThreadCensus26 *out);
#ifdef __cplusplus
}
#endif
static inline void zorn26_census_add(ZornThreadCensus26 *out, int waiting, int runnable,
                                    uint32_t hint, int portReceive) {
    ++out->sampled;
    if (waiting) {
        ++out->waiting;
        if (portReceive) ++out->portReceive;
        if (hint < 64) out->waitHints |= UINT64_C(1) << hint;
    } else if (runnable) ++out->runnable;
    else ++out->other;
}
