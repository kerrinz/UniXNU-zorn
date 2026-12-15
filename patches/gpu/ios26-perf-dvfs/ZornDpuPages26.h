// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// Scratch for a single cold binding, under the presentation writer. Match
// every 4 KiB page in the proposed slot against every resident DPU slot,
// the identity-mapped splash and the table allocation. This cannot detect
// writable aliases in another subsystem or establish producer ownership.
struct ZornDpuPages26 {
    static constexpr uint32_t MaxPages = 8192, Cells = MaxPages * 2;
    static constexpr uint64_t AddressMask = ((1ULL << 36) - 1) & ~4095ULL;
    uint32_t index[Cells];

    // Keys are nonzero page numbers. Never admit on excessive collisions.
    // Full keys, including the high PA bits, are compared after hashing.
    bool distinct(uint64_t pa, bool insert)
    {
        if (!pa || (pa & ~AddressMask)) return false;
        const uint32_t key = uint32_t(pa >> 12);
        uint32_t at = (key * 0x9e3779b9u) >> 18;
        static_assert(Cells == (1u << 14));
        for (unsigned probe = 0; probe < 64; ++probe) {
            if (!index[at]) {
                if (insert) index[at] = key;
                return true;
            }
            if (index[at] == key) return false;
            at = (at + 1) & (Cells - 1);
        }
        return false;
    }

    template<class TablePage>
    bool disjoint(const uint64_t *pages, unsigned count, uint64_t splashStart, uint64_t splashEnd,
                  unsigned tableCount, TablePage tablePage, const uint64_t *leaves,
                  unsigned slots, uint64_t attributes)
    {
        if (!pages || !count || count > MaxPages || !tableCount || !leaves || !slots ||
            !attributes || (attributes & AddressMask) || splashStart >= splashEnd ||
            ((splashStart | splashEnd) & 4095u)) return false;
        for (auto &cell : index) cell = 0;
        for (unsigned i = 0; i < count; ++i)
            if ((pages[i] >= splashStart && pages[i] < splashEnd) || !distinct(pages[i], true))
                return false;
        for (unsigned i = 0; i < tableCount; ++i)
            if (!distinct(tablePage(i), false)) return false;
        for (unsigned slot = 0; slot < slots; ++slot) {
            const auto *row = leaves + uint64_t(slot) * MaxPages;
            for (unsigned i = 0; i < MaxPages; ++i) {
                const uint64_t pte = row[i];
                if (!pte) continue;
                if ((pte & ~AddressMask) != attributes || !distinct(pte & AddressMask, false))
                    return false;
            }
        }
        return true;
    }
};
