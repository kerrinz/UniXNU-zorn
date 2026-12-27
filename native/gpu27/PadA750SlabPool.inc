/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/*
 * OPD2404 Coherent 2 MiB / 64 KiB GPU Slab Pool (PadA750SlabPool.inc)
 *
 * Reserves up to 2 GiB (1024 x 2 MiB) of 2 MiB-aligned physically contiguous
 * wired DRAM slabs at early boot (out of 14.3 GiB RAM) so coherent GPU BOs
 * >= 64 KiB are backed by naturally aligned 2 MiB and 64 KiB physical runs.
 * Paired with ArmSmmu4KLive L2 2 MiB block descriptors and L3 64 KiB
 * CONTIGUOUS (bit 52) PTEs, this reduces QSMMU-500 TLB pressure by 16x-512x
 * and eliminates the 16,384-PTE (64 MiB) SMMU TLB thrashing cliff.
 */
#include "NativeAdrenoPool.h"
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <string.h>

extern "C" {
boolean_t PE_parse_boot_argn(const char *, void *, int);
vm_offset_t phystokv(uint64_t pa);
extern volatile uint32_t native_adreno_io_coherent;
extern volatile uint32_t native_adreno_owned_coherent;

volatile uint32_t native_adreno_pool_state[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1u, 0};
volatile uint32_t native_adreno_pool_fallbacks[8] = {};
volatile uint64_t native_adreno_pool_zero[4] = {};
volatile uint32_t native_adreno_pool_views[5] = {};

/* Diagnostic telemetry exposed via CaihongGpuMemory:
 * [0] slabsTotal, [1] slabsFree2M, [2] slabsSplit, [3] chunks64kFree,
 * [4] allocsServed, [5] runs2M, [6] runs64K, [7] fallbacks */
volatile uint32_t pad_slab_pool_stats[8] = {};
}

namespace {

constexpr uint32_t kMaxSlabs = 1792u;           /* 3584 MiB max (out of 14.3 GiB RAM) */
constexpr uint64_t kSlabBytes = UINT64_C(2) << 20;
constexpr uint64_t kSlabMask = kSlabBytes - 1u;
constexpr uint64_t kChunkBytes = UINT64_C(64) << 10;
constexpr uint64_t kChunkMask = kChunkBytes - 1u;
constexpr uint32_t kChunksPerSlab = 32u;        /* 2 MiB / 64 KiB */
constexpr uint64_t kCpuPageMask = UINT64_C(16384) - 1u;
constexpr uint64_t kPhysLimit36 = UINT64_C(1) << 36;
constexpr uint64_t kPhysMask2M = (kPhysLimit36 - 1u) & ~kSlabMask;
constexpr size_t kMaxAllocBytes = size_t(512) << 20;

enum SlabState : uint8_t {
    kSlabFree2M = 0,
    kSlabWhole2M = 1,
    kSlabSplit64K = 2,
};

struct Slab {
    uint64_t phys;
    IOBufferMemoryDescriptor *desc;
    uint32_t used_mask; /* bit i = 1 means 64 KiB chunk i is allocated */
    int32_t split_pos;  /* index in gSplitList, or -1 */
    SlabState state;
};

Slab gSlabs[kMaxSlabs];
uint32_t gSlabCount = 0;
uint32_t gFree2MStack[kMaxSlabs];
uint32_t gFree2MTop = 0;
uint32_t gSplitList[kMaxSlabs];
uint32_t gSplitCount = 0;
uint32_t gFree64kChunks = 0;
uint64_t gMinPhys = UINT64_MAX;
uint64_t gMaxPhysEnd = 0;
uint64_t gAliveBytes = 0;
uint64_t gLowestFreeKiB = UINT64_MAX;
IOLock *gSlabLock = nullptr;

inline void noteFallback(unsigned why)
{
    __atomic_fetch_add(&native_adreno_pool_fallbacks[why & 7u], 1u, __ATOMIC_RELAXED);
}

inline size_t grantBytes(size_t capacity)
{
    return sizeof(NativeAdrenoPoolGrant) + (capacity - 1u) * sizeof(NativeAdrenoPoolRun);
}

inline NativeAdrenoPoolGrant *newGrant(size_t capacity)
{
    if (!capacity || capacity > UINT32_MAX) return nullptr;
    auto *g = static_cast<NativeAdrenoPoolGrant *>(IOMallocZero(grantBytes(capacity)));
    if (g) g->capacity = static_cast<uint32_t>(capacity);
    return g;
}

inline void updateStatsLocked()
{
    const uint64_t freeKiB = uint64_t(gFree2MTop) * 2048u + uint64_t(gFree64kChunks) * 64u;
    if (freeKiB < gLowestFreeKiB) gLowestFreeKiB = freeKiB;
    native_adreno_pool_state[2] = static_cast<uint32_t>(freeKiB);
    native_adreno_pool_state[3] = static_cast<uint32_t>(gLowestFreeKiB);
    native_adreno_pool_state[5] = static_cast<uint32_t>(gAliveBytes >> 10);
    pad_slab_pool_stats[1] = gFree2MTop;
    pad_slab_pool_stats[2] = gSplitCount;
    pad_slab_pool_stats[3] = gFree64kChunks;
}

/* Binary search sorted gSlabs[] for slab containing phys. Returns index or UINT32_MAX. */
inline uint32_t findSlabIndex(uint64_t phys, uint32_t count)
{
    uint32_t lo = 0, hi = count;
    while (lo < hi) {
        const uint32_t mid = lo + ((hi - lo) >> 1);
        const uint64_t base = gSlabs[mid].phys;
        if (phys < base) {
            hi = mid;
        } else if (phys >= base + kSlabBytes) {
            lo = mid + 1u;
        } else {
            return mid;
        }
    }
    return UINT32_MAX;
}

inline void removeSplitLocked(uint32_t slabIdx)
{
    const int32_t pos = gSlabs[slabIdx].split_pos;
    if (pos < 0 || static_cast<uint32_t>(pos) >= gSplitCount) return;
    const uint32_t last = gSplitList[--gSplitCount];
    if (static_cast<uint32_t>(pos) < gSplitCount) {
        gSplitList[pos] = last;
        gSlabs[last].split_pos = pos;
    }
    gSlabs[slabIdx].split_pos = -1;
}

void releaseRunsLocked(const NativeAdrenoPoolRun *runs, uint32_t count)
{
    const uint32_t total = gSlabCount;
    for (uint32_t i = 0; i < count; ++i) {
        const uint64_t phys = runs[i].physical;
        const uint64_t len = runs[i].bytes;
        const uint32_t idx = findSlabIndex(phys, total);
        if (idx == UINT32_MAX) continue;
        Slab &s = gSlabs[idx];
        if (len == kSlabBytes && s.state == kSlabWhole2M) {
            s.state = kSlabFree2M;
            gFree2MStack[gFree2MTop++] = idx;
        } else if (s.state == kSlabSplit64K) {
            const uint32_t bit = static_cast<uint32_t>((phys - s.phys) >> 16);
            if (bit < kChunksPerSlab && (s.used_mask & (1u << bit))) {
                s.used_mask &= ~(1u << bit);
                ++gFree64kChunks;
                if (s.used_mask == 0u) {
                    removeSplitLocked(idx);
                    gFree64kChunks -= kChunksPerSlab;
                    s.state = kSlabFree2M;
                    gFree2MStack[gFree2MTop++] = idx;
                }
            }
        }
    }
}

} /* namespace */

extern "C" void padInitA750SlabPool(void)
{
    if (__atomic_load_n(&gSlabCount, __ATOMIC_ACQUIRE) != 0u) return;
    uint32_t wantSlabs = kMaxSlabs;
    PE_parse_boot_argn("gpu-slab-pool", &wantSlabs, sizeof(wantSlabs));
    if (wantSlabs == 0u) {
        native_adreno_pool_state[10] = 0u;
        return;
    }
    if (wantSlabs > kMaxSlabs) wantSlabs = kMaxSlabs;
    if (!gSlabLock) gSlabLock = IOLockAlloc();
    if (!gSlabLock) return;

    uint32_t count = 0;
    for (uint32_t i = 0; i < wantSlabs; ++i) {
        IOBufferMemoryDescriptor *desc = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
            nullptr,
            static_cast<IOOptionBits>(kIODirectionInOut) |
            static_cast<IOOptionBits>(kIOMemoryMapperNone) |
            static_cast<IOOptionBits>(kIOMemoryPhysicallyContiguous),
            kSlabBytes, kPhysMask2M);
        if (!desc) break;
        if (desc->prepare() != kIOReturnSuccess) {
            desc->release();
            break;
        }
        IOByteCount segLen = 0;
        const addr64_t phys = desc->getPhysicalSegment(0, &segLen, kIOMemoryMapperNone);
        if (!phys || (phys & kSlabMask) != 0u || segLen < kSlabBytes ||
            phys > kPhysLimit36 - kSlabBytes) {
            desc->complete();
            desc->release();
            break;
        }
        gSlabs[count++] = {phys, desc, 0u, -1, kSlabFree2M};
    }

    if (count == 0u) {
        IOLog("OPD2404 A750 slab pool: 0 slabs reserved\n");
        return;
    }

    /* Sort slabs ascending by physical address for O(log N) lookup. */
    for (uint32_t i = 1; i < count; ++i) {
        const Slab key = gSlabs[i];
        uint32_t j = i;
        while (j > 0 && gSlabs[j - 1].phys > key.phys) {
            gSlabs[j] = gSlabs[j - 1];
            --j;
        }
        gSlabs[j] = key;
    }

    gMinPhys = gSlabs[0].phys;
    gMaxPhysEnd = gSlabs[count - 1].phys + kSlabBytes;
    for (uint32_t i = 0; i < count; ++i) {
        gFree2MStack[i] = i;
    }
    gFree2MTop = count;
    gSplitCount = 0;
    gFree64kChunks = 0;
    gLowestFreeKiB = uint64_t(count) * 2048u;

    native_adreno_pool_state[0] = count;
    native_adreno_pool_state[1] = count * 2048u;
    native_adreno_pool_state[2] = count * 2048u;
    native_adreno_pool_state[3] = count * 2048u;
    pad_slab_pool_stats[0] = count;
    pad_slab_pool_stats[1] = count;
    pad_slab_pool_stats[2] = 0;
    pad_slab_pool_stats[3] = 0;

    __atomic_store_n(&gSlabCount, count, __ATOMIC_RELEASE);
    IOLog("OPD2404 A750 slab pool: reserved %u x 2 MiB (%u MiB) phys 0x%llx..0x%llx\n",
          count, count * 2u,
          static_cast<unsigned long long>(gMinPhys),
          static_cast<unsigned long long>(gMaxPhysEnd));
}

extern "C" IOReturn native_adreno_pool_add(uint64_t, uint64_t)
{
    __atomic_fetch_add(&native_adreno_pool_state[11], 1u, __ATOMIC_RELAXED);
    return kIOReturnUnsupported;
}

bool NativeAdrenoPoolUsable()
{
    return __atomic_load_n(&gSlabCount, __ATOMIC_ACQUIRE) != 0u &&
           native_adreno_pool_state[10] != 0u;
}

IOReturn NativeAdrenoPoolAllocate(size_t bytes, uint64_t limit, bool write_combined,
                                  NativeAdrenoPoolGrant **out)
{
    if (!out) return kIOReturnBadArgument;
    *out = nullptr;
    if (!bytes || (bytes & 4095u)) return kIOReturnBadArgument;
    if (!NativeAdrenoPoolUsable()) {
        noteFallback(NativeAdrenoPoolNoRange);
        return kIOReturnUnsupported;
    }
    /* OPD2404 slab pool serves IO-coherent owned BOs >= 64 KiB on 16 KiB boundaries. */
    if (write_combined || !native_adreno_owned_coherent || !native_adreno_io_coherent) {
        noteFallback(NativeAdrenoPoolKind);
        return kIOReturnUnsupported;
    }
    if (bytes < kChunkBytes || (bytes & kCpuPageMask) != 0u || bytes > kMaxAllocBytes) {
        noteFallback(NativeAdrenoPoolTooLarge);
        return kIOReturnUnsupported;
    }
    if (gMaxPhysEnd > limit) {
        noteFallback(NativeAdrenoPoolLimit);
        return kIOReturnUnsupported;
    }

    const size_t n2m = bytes / kSlabBytes;
    const size_t rem = bytes % kSlabBytes;
    const size_t n64k = rem / kChunkBytes;
    const size_t tail = rem % kChunkBytes;
    const size_t need64k = n64k + (tail ? 1u : 0u);
    const size_t totalRuns = n2m + need64k;

    NativeAdrenoPoolGrant *grant = newGrant(totalRuns);
    if (!grant) {
        noteFallback(NativeAdrenoPoolNoMetadata);
        __atomic_fetch_add(&pad_slab_pool_stats[7], 1u, __ATOMIC_RELAXED);
        return kIOReturnNoMemory;
    }

    bool ok = false;
    IOLockLock(gSlabLock);
    const size_t extra64k = need64k > gFree64kChunks ? (need64k - gFree64kChunks) : 0u;
    const size_t needSplitSlabs = (extra64k + kChunksPerSlab - 1u) / kChunksPerSlab;
    if (gFree2MTop >= n2m + needSplitSlabs) {
        /* 1. Pop whole 2 MiB slabs first (2 MiB aligned -> L2 block descriptors). */
        for (size_t i = 0; i < n2m; ++i) {
            const uint32_t idx = gFree2MStack[--gFree2MTop];
            Slab &s = gSlabs[idx];
            s.state = kSlabWhole2M;
            grant->runs[grant->count++] = {
                s.phys, kSlabBytes, reinterpret_cast<void *>(s.phys), 0u
            };
        }
        /* 2. Allocate 64 KiB chunks (64 KiB aligned -> L3 CONTIGUOUS bit 52). */
        for (size_t i = 0; i < need64k; ++i) {
            uint32_t targetIdx = UINT32_MAX;
            for (uint32_t si = 0; si < gSplitCount; ++si) {
                const uint32_t idx = gSplitList[si];
                if (gSlabs[idx].used_mask != 0xffffffffu) {
                    targetIdx = idx;
                    break;
                }
            }
            if (targetIdx == UINT32_MAX) {
                targetIdx = gFree2MStack[--gFree2MTop];
                Slab &ns = gSlabs[targetIdx];
                ns.state = kSlabSplit64K;
                ns.used_mask = 0u;
                ns.split_pos = static_cast<int32_t>(gSplitCount);
                gSplitList[gSplitCount++] = targetIdx;
                gFree64kChunks += kChunksPerSlab;
            }
            Slab &s = gSlabs[targetIdx];
            const uint32_t bit = static_cast<uint32_t>(__builtin_ctz(~s.used_mask));
            s.used_mask |= (1u << bit);
            --gFree64kChunks;
            const uint64_t chunkPhys = s.phys + uint64_t(bit) * kChunkBytes;
            const uint64_t runLen = (i == need64k - 1u && tail != 0u) ? tail : kChunkBytes;
            grant->runs[grant->count++] = {
                chunkPhys, runLen, reinterpret_cast<void *>(chunkPhys), 0u
            };
        }
        gAliveBytes += bytes;
        native_adreno_pool_state[4] = native_adreno_pool_state[4] + 1u;
        native_adreno_pool_state[6] = native_adreno_pool_state[6] + 1u;
        pad_slab_pool_stats[4] = pad_slab_pool_stats[4] + 1u;
        pad_slab_pool_stats[5] = pad_slab_pool_stats[5] + static_cast<uint32_t>(n2m);
        pad_slab_pool_stats[6] = pad_slab_pool_stats[6] + static_cast<uint32_t>(need64k);
        updateStatsLocked();
        ok = true;
    }
    IOLockUnlock(gSlabLock);

    if (!ok) {
        IOFree(grant, grantBytes(grant->capacity));
        noteFallback(NativeAdrenoPoolExhausted);
        __atomic_fetch_add(&pad_slab_pool_stats[7], 1u, __ATOMIC_RELAXED);
        return kIOReturnNoResources;
    }

    /* Zero-fill outside the lock through XNU's cacheable physical map (IO-coherent with GPU). */
    const uint64_t began = mach_absolute_time();
    for (uint32_t i = 0; i < grant->count; ++i) {
        const uint64_t phys = grant->runs[i].physical;
        const size_t len = static_cast<size_t>(grant->runs[i].bytes);
        bzero(reinterpret_cast<void *>(phystokv(phys)), len);
    }
    __asm__ volatile("dsb ish" ::: "memory");
    const uint64_t ticks = mach_absolute_time() - began;
    __atomic_fetch_add(&native_adreno_pool_zero[0], ticks, __ATOMIC_RELAXED);
    __atomic_fetch_add(&native_adreno_pool_zero[1], bytes >> 10, __ATOMIC_RELAXED);

    grant->references = 1u;
    grant->bytes = bytes;
    *out = grant;
    return kIOReturnSuccess;
}

void NativeAdrenoPoolRetain(NativeAdrenoPoolGrant *grant)
{
    if (grant) __atomic_fetch_add(&grant->references, 1u, __ATOMIC_RELAXED);
}

void NativeAdrenoPoolRelease(NativeAdrenoPoolGrant *grant)
{
    if (!grant || __atomic_sub_fetch(&grant->references, 1u, __ATOMIC_ACQ_REL) != 0u) return;
    const size_t bytes = grant->bytes;
    const bool untracked = __atomic_load_n(&grant->untracked, __ATOMIC_RELAXED) != 0u;
    const bool retired = __atomic_load_n(&grant->retired, __ATOMIC_RELAXED) != 0u;
    const bool viewed = __atomic_load_n(&grant->viewed, __ATOMIC_RELAXED) != 0u;

    IOLockLock(gSlabLock);
    gAliveBytes = bytes < gAliveBytes ? (gAliveBytes - bytes) : 0u;
    if (native_adreno_pool_state[4]) native_adreno_pool_state[4] = native_adreno_pool_state[4] - 1u;
    if (retired || untracked) {
        native_adreno_pool_state[8] = native_adreno_pool_state[8] + 1u;
        native_adreno_pool_state[9] = native_adreno_pool_state[9] + static_cast<uint32_t>(bytes >> 10);
    } else {
        releaseRunsLocked(grant->runs, grant->count);
        native_adreno_pool_state[7] = native_adreno_pool_state[7] + 1u;
        if (viewed) native_adreno_pool_views[3] = native_adreno_pool_views[3] + 1u;
    }
    updateStatsLocked();
    IOLockUnlock(gSlabLock);

    IOFree(grant, grantBytes(grant->capacity));
}

void NativeAdrenoPoolNoteView(NativeAdrenoPoolGrant *grant, bool tracked)
{
    if (!grant) return;
    __atomic_store_n(&grant->viewed, static_cast<uint8_t>(1u), __ATOMIC_RELAXED);
    if (!tracked) __atomic_store_n(&grant->untracked, static_cast<uint8_t>(1u), __ATOMIC_RELAXED);
    __atomic_fetch_add(&native_adreno_pool_views[tracked ? 0 : 1], 1u, __ATOMIC_RELAXED);
}

extern "C" void NativeAdrenoPoolViewClosed(void *grant)
{
    __atomic_fetch_add(&native_adreno_pool_views[2], 1u, __ATOMIC_RELAXED);
    NativeAdrenoPoolRelease(static_cast<NativeAdrenoPoolGrant *>(grant));
}

void NativeAdrenoPoolRetire(NativeAdrenoPoolGrant *grant)
{
    if (grant) __atomic_store_n(&grant->retired, static_cast<uint8_t>(1u), __ATOMIC_RELAXED);
}

bool NativeAdrenoPoolContains(uint64_t physical, uint64_t bytes)
{
    const uint32_t count = __atomic_load_n(&gSlabCount, __ATOMIC_ACQUIRE);
    if (!count || !bytes) return false;
    if (physical >= gMaxPhysEnd || physical + bytes <= gMinPhys) return false;
    /* Check first slab whose end > physical. */
    uint32_t lo = 0, hi = count;
    while (lo < hi) {
        const uint32_t mid = lo + ((hi - lo) >> 1);
        if (gSlabs[mid].phys + kSlabBytes <= physical) {
            lo = mid + 1u;
        } else {
            hi = mid;
        }
    }
    return lo < count && gSlabs[lo].phys < physical + bytes;
}
