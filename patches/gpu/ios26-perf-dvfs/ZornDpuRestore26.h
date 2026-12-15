// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "ZornDpuFrame26.h"
#include "ZornDpuLatch26.h"

// The writer holds the displayed allocation until the subsequent transfer.
// These checks verify the route and backing, not CPU/GPU write exclusion.
namespace ZornDpuRestore26 {
template<class Port>
bool stable(Port &port, ZornDpuLatch26::Target target)
{
    ZornDpuLatch26::Sample s{};
    return port.sample(s) && !s.fault && !s.pending && s.matches(target);
}

template<class Slot, class Surface>
bool bound(const Slot &slot, Surface *s, ZornDpuLatch26::Target target,
           uint32_t w, uint32_t h, uint32_t page, uint32_t capacity)
{
    if (!s || !w || !h || w > 0xffff/4 || h > 0xffff ||
        s != slot.surface || !slot.mem || s->memory != slot.mem || s->sid != slot.sid ||
        !s->kbase || uintptr_t(s->kpixels) < uintptr_t(s->kbase) ||
        uintptr_t(s->kpixels) - uintptr_t(s->kbase) != page) return false;
    const int32_t rect[]{0, 0, int32_t(w), int32_t(h)};
    if (!ZornDpuFrame26::eligible(s, rect, rect, w, h) ||
        target.stride != s->info.bytesPerRow) return false;
    const uint64_t offset = uint64_t(page) + s->info.offset;
    const uint64_t bytes = ((offset & 4095) + uint64_t(target.stride)*h + 4095) & ~4095ULL;
    return slot.mapStart == (offset & ~4095ULL) && slot.mapBytes == bytes &&
        bytes <= capacity && slot.mapStart + bytes <= slot.mem->getLength() &&
        uint64_t(slot.iova) + (offset & 4095) == target.address;
}

// Only on direct -> logical transitions. Restore first, then let the ordinary
// compositor apply its damage. Copy no row padding, including the odd tail.
template<class Port, class Translate, class Copy, class Barrier>
bool restore(Port &port, ZornDpuLatch26::Target shown, const uint8_t *src, uint8_t *dst,
             uint32_t back, uint32_t stride, uint32_t w, uint32_t h, uint32_t page,
             Translate translate, Copy copy, Barrier barrier)
{
    if (!src || !dst || !page || (page & (page-1)) || !w || !h || w > 0xffff/4 || h > 0xffff ||
        stride < w*4 || shown.stride < w*4 || stride > 0xffff || shown.stride > 0xffff ||
        ((uintptr_t(src) | uintptr_t(dst) | shown.stride | stride) & 3) ||
        ((uintptr_t(dst) | back) & (page-1)) || !stable(port, shown)) return false;
    const uint64_t bytes = uint64_t(stride)*h;
    for (uint64_t off=0; off<bytes; off+=page)
        if (translate(uintptr_t(dst)+off) != uint64_t(back)+off) return false;
    if (translate(uintptr_t(dst)+bytes-1) != uint64_t(back)+bytes-1) return false;
    for (uint32_t y=0; y<h; ++y)
        copy(src + uint64_t(y)*shown.stride, reinterpret_cast<uint32_t *>(dst + uint64_t(y)*stride), w);
    barrier();
    return stable(port, shown);
}
} // namespace ZornDpuRestore26
