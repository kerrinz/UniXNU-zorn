// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <kern/clock.h>
#include <kern/sched_prim.h>
#include <pexpert/pexpert.h>
#include <stdint.h>
#include <string.h>
#include "ZornDpuLatch26.h"
#include "ZornDpuFrame26.h"
#include "ZornDpuPages26.h"
#include "ZornDpuRestore26.h"
#include "ZornDpuHandoff26.h"
#ifdef ZORN_SCAN_LEASE
#include "ZornScanLease26.h"
extern "C" bool zorn26_scan_hold(MiniIOSurface *);
extern "C" void zorn26_scan_drop(MiniIOSurface *);
extern "C" void zorn26_arm_dpu_settle(void);
extern "C" void zorn26_note_swap_promoted(void);
#endif

static inline void copyLogicalRow481(const uint8_t *, uint32_t *, uint32_t);

extern "C" {
volatile uint32_t zorn_dpu_smmu_state = 0;
volatile uint32_t zorn_dpu_zc_stats[8] = {};
volatile uint64_t zorn_dpu_last_te_abs = 0;
void zorn26_surface_kernel_use(MiniIOSurface *s, int delta);
}

namespace ZornDpuSmmu26 {

inline constexpr uint64_t kAppsSmmuBase = 0x15000000ULL;
inline constexpr size_t kAppsSmmuSize = 0xd0000u;
inline constexpr uint64_t kMdpBase = 0x0ae00000ULL;
inline constexpr size_t kMdpSize = 0x20000u;

inline constexpr uint32_t kDpuSlot = 3u;
inline constexpr uint32_t kDpuBank = 3u;
inline constexpr uint32_t kDpuExpectedSmr = 0x80021c00u;
inline constexpr uint32_t kDpuFaults = 0x7eu;

inline constexpr uint32_t kDpuWindow = 0x10000000u;
inline constexpr uint32_t kDpuSlots = 6u;
inline constexpr uint32_t kDpuSlotBytes = 32u << 20;
inline constexpr uint32_t kDpuSlotPages = kDpuSlotBytes >> 12;
inline constexpr uint32_t kDpuSlotTables = kDpuSlotBytes >> 21;

inline constexpr uint32_t kSplashStart = 0xfc400000u;
inline constexpr uint32_t kSplashEnd = 0xfef00000u;
inline constexpr uint32_t kLargeBlock = 1u << 21;
inline constexpr uint32_t kSplashAligned = kSplashStart & ~(kLargeBlock - 1u);
inline constexpr uint32_t kSplashBlocks =
    (kSplashEnd - kSplashAligned + kLargeBlock - 1u) / kLargeBlock;
inline constexpr uint32_t kSplashL2 = 2u + kDpuSlots * kDpuSlotTables;
inline constexpr size_t kTablePages = kSplashL2 + 1u + kSplashBlocks;
inline constexpr size_t kTableBytes = kTablePages * 4096u;

inline constexpr uint32_t kVig0Source = 0x5014u;
inline constexpr uint32_t kVig0Stride = 0x5024u;
inline constexpr uint32_t kVig1Source = 0x7014u;
inline constexpr uint32_t kVig1Stride = 0x7024u;
inline constexpr uint32_t kCtlFlush = 0x16018u;
inline constexpr uint32_t kVigFlush = 0x3u;
inline constexpr uint32_t kScanoutBack = 0xfd800000u;
inline constexpr uint32_t kScanoutStride = 1440u * 4u;

inline constexpr uint64_t kLeafAttrs =
    (3ULL << 53) | (1ULL << 10) | (3ULL << 6) | 3ULL;

struct SlotEntry {
    MiniIOSurface *surface = nullptr;
    IOMemoryDescriptor *mem = nullptr;
    uint32_t sid = 0;
    size_t mapStart = 0;
    size_t mapBytes = 0;
    uint32_t iova = 0;
    uint64_t used = 0;
};

static_assert(kDpuSlotPages == ZornDpuPages26::MaxPages);
struct SlotScratch {
    uint64_t pages[kDpuSlotPages];
    ZornDpuPages26 check;
};

struct State {
    bool tried = false;
    bool active = false;
    bool uncertain = false;
    ZornDpuLatch26::Target confirmed{kScanoutBack, kScanoutStride};
    IOMemoryMap *smmuMap = nullptr;
    IOMemoryMap *mdpMap = nullptr;
    IOBufferMemoryDescriptor *tables = nullptr;
    uintptr_t smmuVa = 0;
    uintptr_t cbVa = 0;
    uintptr_t mdpVa = 0;
    uint64_t *l1 = nullptr;
    SlotScratch *scratch = nullptr;
    SlotEntry slots[kDpuSlots];
    uint64_t clock = 0;
    int shownSlot = -1;
    int prevShownSlot = -1;
    MiniIOSurface *shownSurface = nullptr;
    int pendingSlot = -1;
    MiniIOSurface *pendingSurface = nullptr;
    ZornDpuLatch26::Target pendingTarget{};
    uint32_t pendingScan = 0;
};

static State gState;

static inline bool isActive() { return __atomic_load_n(&gState.active, __ATOMIC_ACQUIRE); }

static inline uint32_t rd32(uintptr_t base, uint32_t off)
{
    const uint32_t v = *reinterpret_cast<volatile uint32_t *>(base + off);
    __asm__ volatile("dmb oshld" ::: "memory");
    return v;
}

static inline bool isFlushPending()
{
    return gState.active && gState.mdpVa &&
        ((rd32(gState.mdpVa, kCtlFlush) & kVigFlush) != 0u);
}

static inline void wr32(uintptr_t base, uint32_t off, uint32_t v)
{
    *reinterpret_cast<volatile uint32_t *>(base + off) = v;
    __asm__ volatile("dsb sy" ::: "memory");
}

static inline void cleanRange(const void *ptr, size_t len)
{
    if (!ptr || !len) return;
    const uintptr_t start = reinterpret_cast<uintptr_t>(ptr) & ~uintptr_t(63u);
    const uintptr_t end = reinterpret_cast<uintptr_t>(ptr) + len;
    for (uintptr_t addr = start; addr < end; addr += 64u) {
        __asm__ volatile("dc cvac, %0" : : "r"(addr) : "memory");
    }
    __asm__ volatile("dsb sy" ::: "memory");
}

static bool tlbFlush(uintptr_t cb)
{
    wr32(cb, 0x618u, 0u);
    wr32(cb, 0x7f0u, 0xffffffffu);
    for (unsigned i = 0; i < 10000u; ++i) {
        if ((rd32(cb, 0x7f4u) & 1u) == 0u) return true;
        IODelay(1);
    }
    return (rd32(cb, 0x7f4u) & 1u) == 0u;
}

static void initOnce()
{
    if (gState.tried) return;
    gState.tried = true;

    uint32_t wantZc = 0u;
#ifdef ZORN_SCAN_LEASE
    wantZc = 1;
#elif !defined(ZORN_DPU_OBSERVE_ONLY)
    PE_parse_boot_argn("zorn_dpu_zc", &wantZc, sizeof(wantZc));
#endif
    if (!wantZc) {
        __atomic_store_n(&zorn_dpu_smmu_state, 0xdead0001u, __ATOMIC_RELEASE);
        return;
    }

    uint32_t scan = 0;
    if (!zorn26_dpu_read_scan(scan)) {
        __atomic_store_n(&zorn_dpu_smmu_state, 0xdead0017u, __ATOMIC_RELEASE);
        return;
    }
    auto *smmuDev = IODeviceMemory::withRange(kAppsSmmuBase, kAppsSmmuSize);
    auto *smmuMap = smmuDev ? smmuDev->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
    OSSafeReleaseNULL(smmuDev);
    auto *mdpDev = IODeviceMemory::withRange(kMdpBase, kMdpSize);
    auto *mdpMap = mdpDev ? mdpDev->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
    OSSafeReleaseNULL(mdpDev);
    if (!smmuMap || !mdpMap || !smmuMap->getVirtualAddress() || !mdpMap->getVirtualAddress()) {
        OSSafeReleaseNULL(smmuMap);
        OSSafeReleaseNULL(mdpMap);
        __atomic_store_n(&zorn_dpu_smmu_state, 0xdead0002u, __ATOMIC_RELEASE);
        return;
    }

    const uintptr_t smmu = smmuMap->getVirtualAddress();
    const uintptr_t mdpCheck = mdpMap->getVirtualAddress();
    if (rd32(mdpCheck, 0x0000u) != 0xa0000000u) {
        OSSafeReleaseNULL(smmuMap);
        OSSafeReleaseNULL(mdpMap);
        __atomic_store_n(&zorn_dpu_smmu_state, 0xdead0003u, __ATOMIC_RELEASE);
        return;
    }
    const uint32_t id0 = rd32(smmu, 0x20u);
    const uint32_t id1 = rd32(smmu, 0x24u);
    const uint32_t id2 = rd32(smmu, 0x28u);
    const uint32_t groups = id0 & 0xffu;
    const uint32_t pages = 1u << (((id1 >> 28) & 7u) + 1u);
    const uint32_t banks = id1 & 0xffu;
    const uint32_t outputSize = (id2 >> 4) & 0xfu;

    if (!groups || groups > 128u || (id1 & (1u << 31)) || kDpuBank >= banks ||
        (pages + kDpuBank + 1u) * 4096u > kAppsSmmuSize || outputSize > 5u ||
        !(id2 & (1u << 12)) ||
        rd32(smmu, 0x800u + kDpuSlot * 4u) != kDpuExpectedSmr ||
        rd32(smmu, 0xc00u + kDpuSlot * 4u) != kDpuBank ||
        !(rd32(smmu, 0x1800u + kDpuBank * 4u) & 1u)) {
        OSSafeReleaseNULL(smmuMap);
        OSSafeReleaseNULL(mdpMap);
        __atomic_store_n(&zorn_dpu_smmu_state, 0xdead0010u, __ATOMIC_RELEASE);
        return;
    }

    const uintptr_t cb = smmu + (pages + kDpuBank) * 4096u;
    const uint32_t oldSctlr = rd32(cb, 0x00u);
    if (oldSctlr != 0xe0u || (rd32(cb, 0x58u) & kDpuFaults)) {
        OSSafeReleaseNULL(smmuMap);
        OSSafeReleaseNULL(mdpMap);
        __atomic_store_n(&zorn_dpu_smmu_state, 0xdead0011u, __ATOMIC_RELEASE);
        return;
    }

    for (unsigned idx = 0; idx < groups; ++idx) {
        if (idx == kDpuSlot) continue;
        const uint32_t smr = rd32(smmu, 0x800u + idx * 4u);
        if (!(smr & (1u << 31))) continue;
        const uint32_t route = rd32(smmu, 0xc00u + idx * 4u);
        const uint32_t compare = ~(smr >> 16) & 0x7fffu;
        if (((route & 0x300ffu) == kDpuBank) ||
            !((smr ^ 0x1c00u) & compare) ||
            !((smr ^ 0x1c02u) & compare)) {
            OSSafeReleaseNULL(smmuMap);
            OSSafeReleaseNULL(mdpMap);
            __atomic_store_n(&zorn_dpu_smmu_state, 0xdead0012u, __ATOMIC_RELEASE);
            return;
        }
    }

    auto *tables = IOBufferMemoryDescriptor::inTaskWithOptions(
        kernel_task,
        static_cast<IOOptionBits>(kIODirectionInOut) |
            static_cast<IOOptionBits>(kIOMemoryMapperNone),
        kTableBytes, 16384u);
    auto *scratch = static_cast<SlotScratch *>(IOMallocData(sizeof(SlotScratch)));
    if (!tables || !scratch) {
        OSSafeReleaseNULL(tables);
        if (scratch) IOFreeData(scratch, sizeof(SlotScratch));
        OSSafeReleaseNULL(smmuMap);
        OSSafeReleaseNULL(mdpMap);
        __atomic_store_n(&zorn_dpu_smmu_state, 0xdead0013u, __ATOMIC_RELEASE);
        return;
    }

    auto *l1 = static_cast<uint64_t *>(tables->getBytesNoCopy());
    auto pagePa = [&](unsigned pageIdx) -> uint64_t {
        IOByteCount segLen = 0;
        const uint64_t pa = tables->getPhysicalSegment(
            size_t(pageIdx) * 4096u, &segLen, kIOMemoryMapperNone);
        return (segLen >= 4096u && !(pa & 4095ULL) && pa < (1ULL << 36)) ? pa : 0ULL;
    };

    bool valid = (l1 != nullptr);
    for (unsigned idx = 0; valid && idx < kTablePages; ++idx) {
        if (!pagePa(idx)) valid = false;
    }
    if (!valid) {
        OSSafeReleaseNULL(tables);
        IOFreeData(scratch, sizeof(SlotScratch));
        OSSafeReleaseNULL(smmuMap);
        OSSafeReleaseNULL(mdpMap);
        __atomic_store_n(&zorn_dpu_smmu_state, 0xdead0014u, __ATOMIC_RELEASE);
        return;
    }

    bzero(l1, kTableBytes);
    const uint64_t rootPa = pagePa(0);
    l1[kDpuWindow >> 30] = pagePa(1) | 3ULL;
    for (unsigned idx = 0; idx < kDpuSlots * kDpuSlotTables; ++idx) {
        l1[512u + ((kDpuWindow >> 21) & 511u) + idx] = pagePa(2u + idx) | 3ULL;
    }

    l1[kSplashStart >> 30] = pagePa(kSplashL2) | 3ULL;
    uint64_t *splashL2 = l1 + size_t(kSplashL2) * 512u;
    for (unsigned blk = 0; blk < kSplashBlocks; ++blk) {
        const unsigned tblIdx = kSplashL2 + 1u + blk;
        splashL2[((kSplashAligned >> 21) & 511u) + blk] = pagePa(tblIdx) | 3ULL;
        for (unsigned pte = 0; pte < 512u; ++pte) {
            const uint64_t phys = uint64_t(kSplashAligned) +
                uint64_t(blk) * kLargeBlock + uint64_t(pte) * 4096u;
            if (phys >= kSplashStart && phys < kSplashEnd) {
                l1[size_t(tblIdx) * 512u + pte] = phys | kLeafAttrs;
            }
        }
    }

    cleanRange(l1, kTableBytes);

    // Keep the root and its mappings from the first register change.
    // A failed readback or TLBSYNC cannot prove the new root is unused.
    gState.smmuMap = smmuMap;
    gState.mdpMap = mdpMap;
    gState.tables = tables;
    gState.smmuVa = smmu;
    gState.cbVa = cb;
    gState.mdpVa = mdpMap->getVirtualAddress();
    gState.l1 = l1;
    gState.scratch = scratch;
    wr32(cb, 0x10u, outputSize | (7u << 15));
    wr32(cb, 0x20u, uint32_t(rootPa));
    wr32(cb, 0x24u, uint32_t(rootPa >> 32));
    wr32(cb, 0x30u, 32u | (1u << 23));
    wr32(cb, 0x38u, 0x44u);

    if (rd32(cb, 0x20u) != uint32_t(rootPa) ||
        rd32(cb, 0x24u) != uint32_t(rootPa >> 32) ||
        rd32(cb, 0x30u) != (32u | (1u << 23)) ||
        !tlbFlush(cb)) {
        gState.uncertain = true;
        __atomic_store_n(&zorn_dpu_smmu_state, 0xdead0015u, __ATOMIC_RELEASE);
        return;
    }

    wr32(cb, 0x00u, 0x61u);
    __asm__ volatile("dsb sy\n\tisb" ::: "memory");
    const uint32_t newSctlr = rd32(cb, 0x00u);
    const uint32_t fsr = rd32(cb, 0x58u);
    if ((newSctlr & 0x61u) != 0x61u || (fsr & kDpuFaults)) {
        __atomic_store_n(&zorn_dpu_zc_stats[5], fsr, __ATOMIC_RELAXED);
        gState.uncertain = true;
        __atomic_store_n(&zorn_dpu_smmu_state, 0xdead0016u, __ATOMIC_RELEASE);
        return;
    }

    __atomic_store_n(&gState.active, true, __ATOMIC_RELEASE);
    __atomic_store_n(&zorn_dpu_smmu_state, 0x80000000u | kDpuBank, __ATOMIC_RELEASE);
}

static bool writeSlotPages(unsigned slot, const uint64_t *pages, unsigned count)
{
    if (!gState.active || !gState.l1 || slot >= kDpuSlots || count > kDpuSlotPages) return false;
    uint64_t *l3 = gState.l1 + size_t(2u + slot * kDpuSlotTables) * 512u;
    for (unsigned idx = 0; idx < count; ++idx) {
        const uint64_t pa = pages[idx];
        if (!pa || (pa & 4095ULL) || pa >= (1ULL << 36)) return false;
        l3[idx] = pa | kLeafAttrs;
    }
    for (unsigned idx = count; idx < kDpuSlotPages; ++idx) {
        l3[idx] = 0ULL;
    }
    cleanRange(l3, size_t(kDpuSlotTables) * 4096u);
    if (tlbFlush(gState.cbVa)) return true;
    gState.uncertain = true;
    __atomic_store_n(&gState.active, false, __ATOMIC_RELEASE);
    __atomic_store_n(&zorn_dpu_smmu_state, 0xdead0200u, __ATOMIC_RELEASE);
    return false;
}

static void programMdp(uint32_t iova, uint32_t stride)
{
    const uintptr_t mdp = gState.mdpVa;
    *reinterpret_cast<volatile uint32_t *>(mdp + kVig0Source) = iova;
    *reinterpret_cast<volatile uint32_t *>(mdp + kVig1Source) = iova;
    *reinterpret_cast<volatile uint32_t *>(mdp + kVig0Stride) = stride & 0xffffu;
    *reinterpret_cast<volatile uint32_t *>(mdp + kVig1Stride) = stride & 0xffffu;
    __asm__ volatile("dsb sy" ::: "memory");
    *reinterpret_cast<volatile uint32_t *>(mdp + kCtlFlush) = kVigFlush;
    __asm__ volatile("dsb sy" ::: "memory");
    __atomic_store_n(&zorn_dpu_zc_stats[6], iova, __ATOMIC_RELAXED);
    __atomic_store_n(&zorn_dpu_zc_stats[7], stride, __ATOMIC_RELAXED);
}

static void sleepExactUs(event_t event, uint32_t us)
{
    uint64_t delta = 0;
    nanoseconds_to_absolutetime(uint64_t(us) * 1000ULL, &delta);
    assert_wait_deadline_with_leeway(event, THREAD_UNINT,
        TIMEOUT_URGENCY_SYS_CRITICAL, mach_absolute_time() + delta, TIMEOUT_NO_LEEWAY);
    thread_block(THREAD_CONTINUE_NULL);
}

// All accesses run under the ordinary framebuffer writer lock. Borrow
// the same guarded K80 scan reader as the cadence observer, never cache it.
struct LatchPort {
    mutable bool armed = false;
    mutable uint32_t firstScan = 0, lastScan = 0, samples = 0, clears = 0;
    uint64_t nowUs() const { return micros(mach_absolute_time()); }
    void pause() const
    {
        sleepExactUs((event_t)&gState, 150u);
    }
    void program(ZornDpuLatch26::Target t) const { armed = true; programMdp(t.address, t.stride); }
    bool sample(ZornDpuLatch26::Sample &s) const
    {
        if (!zorn26_dpu_read_scan(s.scan)) return false;
        const auto mdp = gState.mdpVa;
        const uint32_t flush = rd32(mdp, kCtlFlush);
        s.pending = (flush & kVigFlush) != 0u;
        s.source0 = rd32(mdp, kVig0Source);
        s.source1 = rd32(mdp, kVig1Source);
        s.stride0 = rd32(mdp, kVig0Stride) & 0xffffu;
        s.stride1 = rd32(mdp, kVig1Stride) & 0xffffu;
        const auto fsr = rd32(gState.cbVa, 0x58u);
        uint32_t stat = fsr;
        if (armed) {
            if (!samples) firstScan = s.scan;
            ++samples;
            lastScan = s.scan;
            if (!s.pending) ++clears;
            stat = ((flush & 0xfu) << 28) |
                ((clears ? 1u : 0u) << 27) |
                (((lastScan - firstScan) & 0x7fu) << 20) |
                ((samples & 0xfu) << 16) | (fsr & 0xffffu);
        }
        __atomic_store_n(&zorn_dpu_zc_stats[5], stat, __ATOMIC_RELAXED);
        s.fault = (fsr & kDpuFaults) != 0;
        return true;
    }
};

static bool shownBound(uint32_t width, uint32_t height)
{
    if (!isActive() || gState.uncertain || unsigned(gState.shownSlot) >= kDpuSlots)
        return false;
    const auto &slot = gState.slots[gState.shownSlot];
    return slot.iova == kDpuWindow + unsigned(gState.shownSlot) * kDpuSlotBytes &&
        ZornDpuRestore26::bound(slot, gState.shownSurface, gState.confirmed, width, height,
                                PAGE_SIZE, kDpuSlotBytes);
}

static void dropShown(MiniIOSurface *surface)
{
#ifdef ZORN_SCAN_LEASE
    zorn26_scan_drop(surface);
#endif
    zorn26_surface_kernel_use(surface, -1);
    MiniIOSurfaceDrop(surface);
}

static void promotePending(bool recordTe)
{
    if (recordTe)
        __atomic_store_n(&zorn_dpu_last_te_abs, mach_absolute_time(), __ATOMIC_RELEASE);
    gState.confirmed = gState.pendingTarget;
    auto *prior = gState.shownSurface;
    gState.prevShownSlot = gState.shownSlot;
    gState.shownSlot = gState.pendingSlot;
    gState.shownSurface = gState.pendingSurface;
    gState.pendingSlot = -1;
    gState.pendingSurface = nullptr;
    gState.pendingTarget = {};
    gState.pendingScan = 0;
#ifdef ZORN_SCAN_LEASE
    __atomic_store_n(&ZornScanLease26::shown, zorn26_bench_generation(gState.shownSurface), __ATOMIC_RELEASE);
    __atomic_store_n(&ZornScanLease26::pending, 0u, __ATOMIC_RELEASE);
    zorn26_note_swap_promoted();
#endif
    if (prior) dropShown(prior);
    thread_wakeup((event_t)&gState);
}

static bool settlePending()
{
    if (gState.uncertain) return false;
    if (gState.pendingSlot < 0) return true;
    LatchPort port;
    bool waited = false;
    const auto status = ZornDpuLatch26::waitLatched(port, gState.pendingTarget, gState.pendingScan, &waited, true);
    if (status == ZornDpuLatch26::Result::Confirmed) {
        promotePending(waited);
        return true;
    }
    gState.uncertain = true;
    __atomic_store_n(&gState.active, false, __ATOMIC_RELEASE);
#ifdef ZORN_SCAN_LEASE
    __atomic_store_n(&ZornScanLease26::shown, UINT32_MAX, __ATOMIC_RELEASE);
    __atomic_store_n(&ZornScanLease26::pending, UINT32_MAX, __ATOMIC_RELEASE);
#endif
    __atomic_fetch_add(&zorn_dpu_zc_stats[3], 1u, __ATOMIC_RELAXED);
    __atomic_store_n(&zorn_dpu_smmu_state, 0xdead0100u | uint32_t(status), __ATOMIC_RELEASE);
    return false;
}

static bool trySettlePending(bool recordTe)
{
    if (!gState.active || gState.uncertain || gState.pendingSlot < 0) return false;
    LatchPort port;
    const auto status = ZornDpuLatch26::probeLatched(port, gState.pendingTarget, gState.pendingScan, true);
    if (status == ZornDpuLatch26::Result::Confirmed) {
        promotePending(recordTe);
        return false;
    }
    return status == ZornDpuLatch26::Result::Pending;
}

static bool seedBack(IOMobileFramebuffer *fb)
{
    if (gState.uncertain) return false;
    if (!settlePending()) return false;
    if (gState.shownSlot < 0)
        return !gState.shownSurface && gState.confirmed.address == kScanoutBack &&
            gState.confirmed.stride == kScanoutStride;
    if (fb && fb == gFramebuffer && fb->fZornPermLogical && fb->fRowBytes == kScanoutStride &&
        fb->fWidth == ZornLogicalScanout480::Width && fb->fHeight == ZornLogicalScanout480::Height &&
        shownBound(fb->fWidth, fb->fHeight) && gState.l1) {
        const auto &slot = gState.slots[gState.shownSlot];
        const auto *leaves = gState.l1 + 1024u + unsigned(gState.shownSlot)*kDpuSlotPages;
        const auto base = uintptr_t(slot.surface->kbase) + slot.mapStart;
        bool same = true;
        for (size_t i=0; i<slot.mapBytes/4096; ++i) {
            const uint64_t pa = kvtophys(base + i*4096);
            if (!pa || (pa & ~ZornDpuPages26::AddressMask) || leaves[i] != (pa | kLeafAttrs)) {
                same = false;
                break;
            }
        }
        LatchPort port;
        if (same && ZornDpuRestore26::restore(port, gState.confirmed, slot.surface->pixels(),
                fb->fZornPermLogicalBase, kScanoutBack, kScanoutStride, fb->fWidth, fb->fHeight,
                PAGE_SIZE, [](uintptr_t va) { return kvtophys(va); }, copyLogicalRow481,
                [] { __asm__ volatile("dsb sy" ::: "memory"); })) return true;
    }
    gState.uncertain = true;
    __atomic_store_n(&gState.active, false, __ATOMIC_RELEASE);
    __atomic_store_n(&zorn_dpu_smmu_state, 0xdead0300u, __ATOMIC_RELEASE);
    return false;
}

static bool pinPending(MiniIOSurface *surface)
{
    auto *held = MiniIOSurfaceCopy(surface->sid);
    if (held != surface) {
        if (held) MiniIOSurfaceDrop(held);
        return false;
    }
#ifdef ZORN_SCAN_LEASE
    if (!zorn26_scan_hold(held)) {
        MiniIOSurfaceDrop(held);
        return false;
    }
    __atomic_store_n(&ZornScanLease26::pending, zorn26_bench_generation(held), __ATOMIC_RELEASE);
#endif
    zorn26_surface_kernel_use(held, 1);
    return true;
}

static bool switchTarget(uint32_t address, uint32_t stride)
{
    LatchPort port;
    const ZornDpuLatch26::Target target{address, stride};
    const auto status = ZornDpuLatch26::transfer(port, gState.confirmed, target);
    if (status == ZornDpuLatch26::Result::Confirmed) {
        gState.confirmed = target;
        return true;
    }
    // No further writes, unmaps or use-count drops after an ambiguous
    // handoff. All prepared slots and both surface uses remain pinned.
    gState.uncertain = true;
    __atomic_store_n(&gState.active, false, __ATOMIC_RELEASE);
    __atomic_fetch_add(&zorn_dpu_zc_stats[3], 1u, __ATOMIC_RELAXED);
    __atomic_store_n(&zorn_dpu_smmu_state, 0xdead0100u | uint32_t(status), __ATOMIC_RELEASE);
    return false;
}

static bool uncertain() { return gState.uncertain; }

static bool revertToBack()
{
    if (gState.uncertain) return false;
    if (!gState.active || gState.shownSlot < 0) return true;
    if (!switchTarget(kScanoutBack, kScanoutStride)) return false;
    if (gState.shownSurface) {
        dropShown(gState.shownSurface);
        gState.shownSurface = nullptr;
    }
    gState.prevShownSlot = gState.shownSlot;
    gState.shownSlot = -1;
#ifdef ZORN_SCAN_LEASE
    __atomic_store_n(&ZornScanLease26::shown, 0u, __ATOMIC_RELEASE);
#endif
    return true;
}

// Close admission before the writer withdraws the borrowed scan reader.
// A lost writer grant cannot authorize another display register write.
static bool finishScan(bool safe)
{
    if (!isActive()) return !uncertain();
    const bool restored = safe && revertToBack();
    __atomic_store_n(&gState.active, false, __ATOMIC_RELEASE);
    if (!restored) gState.uncertain = true;
    return restored;
}

static bool tryPresent(MiniIOSurface *surface, const int32_t *src, const int32_t *dst,
                       uint32_t fbWidth, uint32_t fbHeight, bool gpuCoherent)
{
    initOnce();
    if (!gState.active) {
        __atomic_store_n(&zorn_dpu_zc_stats[4], 1u, __ATOMIC_RELAXED);
        return false;
    }
    if (!settlePending()) return false;
    if (!ZornDpuFrame26::eligible(surface, src, dst, fbWidth, fbHeight) ||
        surface == gState.shownSurface) {
        __atomic_store_n(&zorn_dpu_zc_stats[4], 3u, __ATOMIC_RELAXED);
        return false;
    }
    auto *mem = static_cast<IOMemoryDescriptor *>(surface->memory);
    if (uintptr_t(surface->kpixels) < uintptr_t(surface->kbase) ||
        uintptr_t(surface->kpixels) - uintptr_t(surface->kbase) != PAGE_SIZE) {
        __atomic_store_n(&zorn_dpu_zc_stats[4], 6u, __ATOMIC_RELAXED);
        return false;
    }
    const size_t baseOff = size_t(PAGE_SIZE) + surface->info.offset;
    const size_t pageOff = baseOff & 4095u;
    if (pageOff & 3u) {
        __atomic_store_n(&zorn_dpu_zc_stats[4], 7u, __ATOMIC_RELAXED);
        return false;
    }
    const size_t mapStart = baseOff & ~size_t(4095u);
    const size_t pixelBytes = size_t(surface->info.bytesPerRow) * size_t(surface->info.height);
    const size_t mapBytes = (pageOff + pixelBytes + 4095u) & ~size_t(4095u);
    if (!pixelBytes || mapBytes > kDpuSlotBytes || mapStart + mapBytes > mem->getLength()) {
        __atomic_store_n(&zorn_dpu_zc_stats[4], 8u, __ATOMIC_RELAXED);
        return false;
    }

    ++gState.clock;
    int hit = -1;
    for (unsigned idx = 0; idx < kDpuSlots; ++idx) {
        auto &ent = gState.slots[idx];
        if (ent.surface == surface && ent.mem == mem && ent.sid == surface->sid &&
            ent.mapStart == mapStart && ent.mapBytes == mapBytes) {
            ent.used = gState.clock;
            hit = int(idx);
            break;
        }
    }

    bool newlyBound = false;
    if (hit < 0) {
        int pick = -1;
        for (unsigned idx = 0; idx < kDpuSlots; ++idx) {
            if (int(idx) == gState.shownSlot || int(idx) == gState.prevShownSlot) continue;
            if (pick < 0 || !gState.slots[idx].surface ||
                (gState.slots[pick].surface && gState.slots[idx].used < gState.slots[pick].used)) {
                pick = int(idx);
            }
        }
        if (pick < 0) {
            __atomic_fetch_add(&zorn_dpu_zc_stats[3], 1u, __ATOMIC_RELAXED);
            __atomic_store_n(&zorn_dpu_zc_stats[4], 9u, __ATOMIC_RELAXED);
            return false;
        }
        auto &ent = gState.slots[pick];
        if (ent.surface) {
            if (!writeSlotPages(unsigned(pick), nullptr, 0u)) {
                __atomic_fetch_add(&zorn_dpu_zc_stats[3], 1u, __ATOMIC_RELAXED);
                __atomic_store_n(&zorn_dpu_zc_stats[4], 10u, __ATOMIC_RELAXED);
                return false;
            }
            ent.mem->complete();
            OSSafeReleaseNULL(ent.mem);
            OSSafeReleaseNULL(ent.surface);
            ent.sid = 0;
            ent.mapStart = 0;
            ent.mapBytes = 0;
            ent.iova = 0;
        }

        if (mem->prepare() != kIOReturnSuccess) {
            __atomic_fetch_add(&zorn_dpu_zc_stats[3], 1u, __ATOMIC_RELAXED);
            __atomic_store_n(&zorn_dpu_zc_stats[4], 11u, __ATOMIC_RELAXED);
            return false;
        }

        unsigned pageCount = 0;
        bool ok = true;
        for (size_t off = 0; off < mapBytes && ok;) {
            IOByteCount segLen = 0;
            const addr64_t pa = mem->getPhysicalSegment(mapStart + off, &segLen, kIOMemoryMapperNone);
            if (!pa || (pa & 4095ULL) || !segLen || pa >= (1ULL << 36)) {
                ok = false;
                break;
            }
            const size_t avail = (segLen < mapBytes - off) ? size_t(segLen) : (mapBytes - off);
            if ((avail & 4095u) || avail > (1ULL << 36) - pa) {
                ok = false;
                break;
            }
            for (size_t at = 0; at < avail; at += 4096u) {
                if (pageCount >= kDpuSlotPages) { ok = false; break; }
                gState.scratch->pages[pageCount++] = pa + at;
            }
            off += avail;
        }

        if (!ok || !pageCount || pageCount != mapBytes / 4096u) {
            mem->complete();
            __atomic_fetch_add(&zorn_dpu_zc_stats[3], 1u, __ATOMIC_RELAXED);
            __atomic_store_n(&zorn_dpu_zc_stats[4], 12u, __ATOMIC_RELAXED);
            return false;
        }

        // Every occupied slot was checked at its own installation. Its
        // descriptor remains prepared until its leaves have been removed
        // and TLBSYNC has succeeded. A hit reuses the identical binding.
        const auto tablePage = [](unsigned page) -> uint64_t {
            IOByteCount length = 0;
            const auto pa = gState.tables->getPhysicalSegment(
                size_t(page) * 4096u, &length, kIOMemoryMapperNone);
            return length >= 4096u ? pa : 0;
        };
        if (!gState.scratch->check.disjoint(gState.scratch->pages, pageCount, kSplashStart, kSplashEnd,
                kTablePages, tablePage, gState.l1 + 2u * 512u, kDpuSlots, kLeafAttrs)) {
            mem->complete();
            __atomic_fetch_add(&zorn_dpu_zc_stats[3], 1u, __ATOMIC_RELAXED);
            __atomic_store_n(&zorn_dpu_zc_stats[4], 13u, __ATOMIC_RELAXED);
            return false;
        }
        surface->retain();
        mem->retain();
        ent.surface = surface;
        ent.mem = mem;
        ent.sid = surface->sid;
        ent.mapStart = mapStart;
        ent.mapBytes = mapBytes;
        ent.iova = kDpuWindow + unsigned(pick) * kDpuSlotBytes;
        ent.used = gState.clock;
        // Retain before touching any PTE. A failed translation sync pins
        // this new slot as well as the confirmed and preceding targets.
        if (!writeSlotPages(unsigned(pick), gState.scratch->pages, pageCount)) {
            __atomic_fetch_add(&zorn_dpu_zc_stats[3], 1u, __ATOMIC_RELAXED);
            __atomic_store_n(&zorn_dpu_zc_stats[4], 12u, __ATOMIC_RELAXED);
            gState.uncertain = true;
            __atomic_store_n(&gState.active, false, __ATOMIC_RELEASE);
            return false;
        }
        hit = pick;
        newlyBound = true;
        __atomic_fetch_add(&zorn_dpu_zc_stats[2], 1u, __ATOMIC_RELAXED);
    }

    static uint32_t forceClean = 0u;
    static bool forceCleanRead = false;
    if (!forceCleanRead) {
        forceCleanRead = true;
        PE_parse_boot_argn("zorn_dpu_zc_clean", &forceClean, sizeof(forceClean));
    }
    if (newlyBound || !gpuCoherent || forceClean) {
        cleanRange(surface->pixels(), pixelBytes);
    } else {
        __asm__ volatile("dsb sy" ::: "memory");
    }

    const uint32_t flipIova = gState.slots[hit].iova + uint32_t(pageOff);
    if (!pinPending(surface)) return false;
    LatchPort port;
    uint32_t initialScan = 0;
    const ZornDpuLatch26::Target target{flipIova, uint32_t(surface->info.bytesPerRow)};
    if (ZornDpuLatch26::arm(port, gState.confirmed, target, initialScan) != ZornDpuLatch26::Result::Confirmed) {
        dropShown(surface);
#ifdef ZORN_SCAN_LEASE
        __atomic_store_n(&ZornScanLease26::pending, 0u, __ATOMIC_RELEASE);
#endif
        return false;
    }
    gState.pendingSlot = hit;
    gState.pendingSurface = surface;
    gState.pendingTarget = target;
    gState.pendingScan = initialScan;
    __atomic_fetch_add(&zorn_dpu_zc_stats[0], 1u, __ATOMIC_RELAXED);
#ifdef ZORN_SCAN_LEASE
    zorn26_arm_dpu_settle();
#endif
    return true;
}

} // namespace ZornDpuSmmu26

extern "C" bool zorn26_dpu_is_slot_iova(uint32_t addr)
{
    return addr >= ZornDpuSmmu26::kDpuWindow &&
        addr < ZornDpuSmmu26::kDpuWindow + ZornDpuSmmu26::kDpuSlots * ZornDpuSmmu26::kDpuSlotBytes;
}
