// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// Published by the existing 500 ms hang checker under the scheduler lock.
// A newer generation proves that a different critical section ran between
// two watchdog probes. This snapshot is never used to retire a buffer.
struct PadA750Progress {
    uint64_t fences;
    uint32_t sequence;
    void publish(uint32_t issued, uint32_t retired) {
        __atomic_store_n(&fences,(uint64_t(issued)<<32)|retired,__ATOMIC_RELAXED);
        __atomic_add_fetch(&sequence,1u,__ATOMIC_RELEASE);
    }
    bool read(uint32_t &last, uint32_t &issued, uint32_t &retired) const {
        const uint32_t current=__atomic_load_n(&sequence,__ATOMIC_ACQUIRE);
        if (current==last) return false;
        const uint64_t pair=__atomic_load_n(&fences,__ATOMIC_RELAXED);
        last=current;
        issued=uint32_t(pair>>32);
        retired=uint32_t(pair);
        return true;
    }
    static unsigned lockSamples(unsigned old, bool busy, bool fresh) {
        if (!busy) return 0;
        return fresh ? 1 : old+1;
    }
};
