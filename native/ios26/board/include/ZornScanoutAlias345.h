// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

#include "ZornScanoutHandoff345.h"
#include <IOKit/IOMemoryDescriptor.h>
#include <kern/task.h>
#include <mach/vm_param.h>
#include <machine/machine_routines.h>
#include <pexpert/device_tree.h>

extern unsigned long gPhysBase, gPhysSize;
extern "C" uint64_t kvtophys(vm_offset_t);

namespace ZornScanoutAlias345 {

// A caller requesting the writer alias must have excluded the back buffer
// from every live fetch before calling this function and through its first store.
// The caller owns a returned alias and retains it until final scanout retirement.
inline void observe(uint32_t (&out)[Words], IOMemoryMap **writer = nullptr,
                    uint32_t *observedCacheOption = nullptr)
{
    if (writer && *writer) return;
    out[Status] = ZornScanoutPropertyMissing;
    DTEntry chosen;
    const void *data = nullptr;
    unsigned size = 0;
    if (SecureDTLookupEntry(nullptr, "/chosen", &chosen) != kSuccess ||
        SecureDTGetProperty(chosen, ZORN_SCANOUT_PROPERTY, &data, &size) != kSuccess) return;

    enum ZornScanoutFirmwareStatus witness = ZornScanoutNoWitness;
    out[Status] = ZornScanoutPropertyInvalid;
    if (!zorn_scanout_decode(data, size, &witness)) return;
    out[FirmwareStatus] = witness;
    out[Status] = ZornScanoutFirmwareDenied;
    if (witness != ZornScanoutReserved) return;

    out[Status] = ZornScanoutKernelGeometryMismatch;
    if (PAGE_SIZE != 16384 || !zorn_scanout_matches_window(gPhysBase, gPhysSize)) return;

    out[PageBytes] = PAGE_SIZE;
    out[PhysicalBase] = ZORN_SCANOUT_BACK;
    out[Extent] = ZORN_SCANOUT_BYTES;
    out[Status] = ZornScanoutDescriptorFailed;
    auto *descriptor = IOMemoryDescriptor::withPhysicalAddress(ZORN_SCANOUT_BACK, ZORN_SCANOUT_BYTES,
                                                                (writer ? kIODirectionInOut : kIODirectionIn) | kIOMemoryMapperNone);
    if (!descriptor) return;
    IOByteCount contiguous = 0;
    if (descriptor->getLength() != ZORN_SCANOUT_BYTES ||
        descriptor->getPhysicalSegment(0, &contiguous, kIOMemoryMapperNone) != ZORN_SCANOUT_BACK ||
        contiguous < ZORN_SCANOUT_BYTES) {
        descriptor->release();
        return;
    }
    out[Status] = ZornScanoutMappingFailed;
    // Both verification and writer aliases request the same uncached,
    // write-combining option for these EFI-reserved RAM pages. MMIO mappings
    // elsewhere keep their existing attributes.
    constexpr auto cache = kIOMapWriteCombineCache;
    auto *map = descriptor->createMappingInTask(kernel_task, 0,
        kIOMapAnywhere | cache | (writer ? 0 : kIOMapReadOnly), 0, ZORN_SCANOUT_BYTES);
    if (map) {
        out[Status] = ZornScanoutWrongAlias;
        const auto attributes = map->getMapOptions() & kIOMapCacheMask;
        if (observedCacheOption) *observedCacheOption = uint32_t(attributes);
        const auto start = map->getVirtualAddress();
        if (attributes == cache && start && !(start & (PAGE_SIZE - 1)) && map->getLength() == ZORN_SCANOUT_BYTES &&
            start <= UINTPTR_MAX - ZORN_SCANOUT_BYTES) {
            for (size_t off = 0; off < ZORN_SCANOUT_BYTES; off += PAGE_SIZE) {
                if (kvtophys(start + off) != ZORN_SCANOUT_BACK + off) break;
                ++out[VerifiedPages];
            }
            if (out[VerifiedPages] == ZORN_SCANOUT_BYTES / PAGE_SIZE &&
                kvtophys(start + ZORN_SCANOUT_BYTES - 1) == ZORN_SCANOUT_BACK + ZORN_SCANOUT_BYTES - 1)
                out[Status] = ZornScanoutAliasVerified;
        }
        if (writer && out[Status] == ZornScanoutAliasVerified) *writer = map;
        else map->release();
    }
    descriptor->release();
}
} // namespace ZornScanoutAlias345
