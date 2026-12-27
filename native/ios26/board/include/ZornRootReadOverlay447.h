// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace ZornRootReadOverlay447 {
constexpr size_t BlockBytes = 4096; // UFS logical block, independent of XNU page size.

template<size_t Count>
class Pages {
public:
    const uint32_t blocks[Count];
    const uint8_t content[Count][2][BlockBytes]; // on-disk preimage, RAM replacement

    constexpr bool within(uint64_t windowBlocks) const
    {
        for (size_t i = 0; i < Count; ++i)
            if (blocks[i] >= windowBlocks || (i && blocks[i - 1] >= blocks[i])) return false;
        return true;
    }

    template<class Read>
    bool verify(Read read, uint8_t *scratch) const
    {
        for (size_t i = 0; i < Count; ++i) {
            if (!read(blocks[i], scratch) || !matches(i, scratch)) return false;
        }
        return true;
    }

    const uint8_t *select(uint64_t block, const uint8_t *original) const
    {
        size_t low = 0, high = Count;
        while (low < high) {
            const size_t mid = low + (high - low) / 2;
            if (blocks[mid] < block) low = mid + 1;
            else high = mid;
        }
        if (low == Count || blocks[low] != block) return original;
        return matches(low, original) ? content[low][1] : nullptr;
    }

private:
    bool matches(size_t index, const uint8_t *original) const
    {
        return __builtin_memcmp(content[index][0], original, BlockBytes) == 0;
    }
};

template<>
class Pages<0> {
public:
    constexpr bool within(uint64_t) const { return true; }

    template<class Read>
    bool verify(Read, uint8_t *) const { return true; }

    const uint8_t *select(uint64_t, const uint8_t *original) const { return original; }
};
}
