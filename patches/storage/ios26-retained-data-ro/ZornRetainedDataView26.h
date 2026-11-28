// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

#include "ZornRetainedData26.h"
#include "PersistOverlay.h"

// Translate logical disk offsets to the existing SHNGDATA overlay or its
// immutable seed. The block device owner serializes callers and owns scratch.
namespace ZornRetainedData26 {
static_assert(BlockBytes == persist::kBlock);

template <class Seed>
struct View {
    const persist::Overlay &overlay;
    const Seed &seed;

    template <class Ops>
    bool read(uint64_t offset, void *destination, unsigned length, Ops &ops,
              uint8_t (&scratch)[BlockBytes]) const
    {
        constexpr uint64_t bytes = LogicalBlocks * BlockBytes;
        if (!overlay.active || !overlay.readOnly || !overlay.bitmap ||
            overlay.pages != LogicalBlocks || offset > bytes || length > bytes - offset ||
            (length && !destination))
            return false;

        auto *out = static_cast<uint8_t *>(destination);
        while (length) {
            const uint64_t index = offset / BlockBytes;
            const unsigned within = offset % BlockBytes;
            const unsigned available = BlockBytes - within;
            const unsigned count = length < available ? length : available;

            if (overlay.has(index)) {
                auto *page = within == 0 && count == BlockBytes ? out : scratch;
                if (!ops.read(persist::pageBlock(LogicalBlocks, index), 1, page))
                    return false;
                if (page == scratch)
                    memcpy(out, page + within, count);
            } else if (const auto *page = seed.find(index)) {
                memcpy(out, page + within, count);
            } else {
                memset(out, 0, count);
            }

            offset += count;
            out += count;
            length -= count;
        }
        return true;
    }
};
}
