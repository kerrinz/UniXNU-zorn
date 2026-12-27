// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace ZornHfsImage26 {
// Actual independently verified offline artifact a8fc04fc...b79d64b.
// These HFS allocation units are not the CPU page size or a device window.
static constexpr uint64_t Bytes = 34359738368ULL;
static constexpr uint32_t Blocks = 8388608;
static constexpr size_t HeaderExtent = 1136;
// Exact existing binder admission, shared with the uninstalled root hook.
// These are integer representability checks, never a window/ownership grant.
static inline bool window(int index, uint64_t start, uint64_t bytes) {
    constexpr int SourceMdevSlots = 16;
    const uint64_t first = start >> 12, blocks = bytes >> 12;
    return !(index < 0 || index >= SourceMdevSlots || (start & 4095) ||
        bytes != Bytes || first > 0xffffffffULL ||
        !blocks || blocks - 1 > 0xffffffffULL - first);
}
static inline uint32_t be32(const uint8_t *p) {
    return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}
static inline bool header(const uint8_t *page, size_t size) {
    if (!page || size < HeaderExtent) return false;
    const uint8_t volume[] = {0x8e,0xdb,0xf1,0xe3,0x97,0x3f,0x22,0x3d};
    if (page[1024] != 'H' || page[1025] != 'X' || page[1026] || page[1027] != 5 ||
        be32(page + 1064) != 4096 || be32(page + 1068) != Blocks) return false;
    for (unsigned i = 0; i < sizeof(volume); ++i)
        if (page[1128 + i] != volume[i]) return false;
    return true;
}
// Header identity is not whole-image authentication: the original empty base
// has this volume ID too. Actual installed-image provenance remains a separate
// owner prerequisite, never inferred from this predicate or a CPU descriptor.
}
