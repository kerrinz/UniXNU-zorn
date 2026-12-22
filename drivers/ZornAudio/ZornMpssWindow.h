// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "HoujiFirmwareWrite26.h"

namespace ZornMpss {
// Bound kernel virtual address use while loading the 244 MiB PIL region.
// The caller owns the mapping and releases the last window on every exit.
struct CopyWindow {
    static constexpr uint64_t span = 4u << 20;
    uint64_t start = 0;
    volatile uint8_t *va = nullptr;

    template<class Map>
    int write(uint64_t capacity, uint64_t offset, const uint8_t *source,
              size_t bytes, bool zero, Map remap) {
        if (offset > capacity || bytes > capacity-offset || (!zero && bytes && !source))
            return -7;
        while (bytes) {
            const uint64_t next = offset & ~(span-1);
            const uint64_t size = capacity-next < span ? capacity-next : span;
            if (!va || next != start) {
                va = remap(next, size);
                if (!va) return -12;
                start = next;
            }
            const uint64_t local = offset-start;
            const size_t n = bytes < size-local ? bytes : size-local;
            if (!hjfw26_write(va,size,local,source,n,zero)) return -7;
            if (!zero) source += n;
            offset += n;
            bytes -= n;
        }
        return 0;
    }
};
}
