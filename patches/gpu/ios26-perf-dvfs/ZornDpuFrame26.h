// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

namespace ZornDpuFrame26 {
// Necessary layout constraints only. They do not establish exclusive
// ownership, readiness, or the absence of aliases through another mapping.
template<class Surface>
bool eligible(Surface *s, const int32_t *src, const int32_t *dst, uint32_t w, uint32_t h)
{
    if (!s || !src || !dst || !s->kbase || !s->kpixels || !s->memory || s->client ||
        !w || !h || w > 0xffff / 4 || h > 0xffff) return false;
    const auto &i = s->info;
    const auto full = [&](const int32_t *r) {
        return !r[0] && !r[1] && r[2] == int32_t(w) && r[3] == int32_t(h);
    };
    return i.pixelFormat == 0x42475241u && i.bytesPerElement == 4 && !i.planeCount &&
        i.elementWidth == 1 && i.elementHeight == 1 && !i.prohibitUseCount &&
        !i.protectionOptions && !s->shared()->tiled && i.width == w && i.height == h &&
        i.bytesPerRow >= w * 4 && i.bytesPerRow <= 0xffff && !(i.bytesPerRow & 3u) &&
        !(i.offset & 3u) && uint64_t(i.offset) + uint64_t(i.bytesPerRow) * h <= i.allocSize &&
        full(src) && full(dst);
}

// Snapshot only non-black point counts, never export locations or pixels.
inline int lit(const void *base, uint32_t stride, uint32_t w, uint32_t h, uint64_t available)
{
    if (!base || (uintptr_t(base) & 3u) || !w || !h || w > 0xffff / 4 || h > 0xffff ||
        stride < w * 4 || stride > 0xffff || (stride & 3u) || uint64_t(stride) * h > available)
        return -1;
    auto *pixels = static_cast<const volatile uint32_t *>(base);
    int n = 0;
    for (unsigned y = 0; y < 8; ++y)
        for (unsigned x = 0; x < 8; ++x) {
            const uint32_t index = ((2*y+1)*h/16) * (stride/4) + (2*x+1)*w/16;
            n += (pixels[index] & 0xffffffu) != 0;
        }
    return n;
}
} // namespace ZornDpuFrame26
