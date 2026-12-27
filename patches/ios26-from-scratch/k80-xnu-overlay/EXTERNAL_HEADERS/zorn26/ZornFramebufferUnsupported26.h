// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
struct ZornFramebufferUnsupported26 {
    uint64_t first = 0;
    void observe(bool backboard,uint32_t selector) {
        if (!backboard) return;
        uint64_t empty=0;
        __atomic_compare_exchange_n(&first,&empty,(1ULL<<32)|selector,false,
                                    __ATOMIC_RELAXED,__ATOMIC_RELAXED);
    }
    uint64_t read() const { return __atomic_load_n(&first,__ATOMIC_RELAXED); }
};
