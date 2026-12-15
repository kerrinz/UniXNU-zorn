// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

// Only for an audit of an already validated, sorted list, with no changes.
// Read every volatile slot in order. Reuse descriptor attributes only until
// the end of the current range. Use differences even for the final TTBR1 page.
static ZornSmmuSparse4KStatus zornAuditLeaf26(const volatile uint64_t *table, uint64_t first,
    const ZornSmmuSparse4KRange *ranges, size_t count, size_t cursor, ZornSmmuSparse4KLiveResult *result)
{
    unsigned slot = 0;
    while (slot < 512) {
        const uint64_t va = first + ((uint64_t)slot << 12);
        const ZornSmmuSparse4KRange *range = cursor < count ? &ranges[cursor] : 0;
        uint64_t pages = 512u - slot, want = 0, step = 0;
        if (range) {
            if (va < range->iova) {
                const uint64_t gap = (range->iova - va) >> 12;
                if (gap < pages) pages = gap;
            } else {
                const uint64_t skip = va - range->iova;
                if (skip >= range->bytes) return ZornSmmuSparse4KStateMismatch;
                const uint64_t remaining = (range->bytes - skip) >> 12;
                if (remaining < pages) pages = remaining;
                want = descriptor(range, va);
                step = PAGE;
                ++cursor;
            }
        }
        if (!pages) return ZornSmmuSparse4KStateMismatch;
        const unsigned stop = slot + (unsigned)pages;
        do {
            const uint64_t value = table[slot++];
            ++result->descriptor_reads;
            if (value != want) return ZornSmmuSparse4KStateMismatch;
            want += step;
        } while (slot < stop);
    }
    return ZornSmmuSparse4KSuccess;
}
