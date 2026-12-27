// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
// First-call observation only; no IOSurface ABI or hardware operations.
struct ZornSurfaceInitObservation26 {
    uint64_t state = 0, sizes = 0;
    bool claim() {
        uint64_t empty = 0;
        return __atomic_compare_exchange_n(&state,&empty,1ULL<<32,false,
                                          __ATOMIC_RELAXED,__ATOMIC_RELAXED);
    }
    void finish(uint32_t status,uint32_t input,uint32_t output) {
        __atomic_store_n(&sizes,(uint64_t(input)<<32)|output,__ATOMIC_RELAXED);
        __atomic_store_n(&state,(2ULL<<32)|status,__ATOMIC_RELEASE);
    }
    uint64_t read(uint64_t *lengths) const {
        const auto actual=__atomic_load_n(&state,__ATOMIC_ACQUIRE);
        *lengths=(actual>>32)==2 ? __atomic_load_n(&sizes,__ATOMIC_RELAXED) : 0;
        return actual;
    }
};
