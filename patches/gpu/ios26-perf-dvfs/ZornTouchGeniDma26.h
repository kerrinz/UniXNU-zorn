// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <kern/clock.h>
#include <kern/sched_prim.h>
#include <kern/task.h>
#include <kern/thread.h>
#include <pexpert/pexpert.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "ZornSpiWake26.h"
#include "ZornGicSpiObservation26.h"

extern "C" {
kern_return_t clear_wait(thread_t thread, wait_result_t result);
kern_return_t gic_v3_spi_attach(uint32_t intid, bool edge, void (*handler)(void *context, uint32_t intid), void *context);
processor_t thread_bind(processor_t);
processor_t cpu_to_processor(int cpu);
int ml_get_boot_cpu_number(void);
void gic_v3_spi_mask(uint32_t intid);
void gic_v3_spi_unmask(uint32_t intid);
}

namespace ZornTouchGeniCore {
#include "GeniSpi.c"
} // namespace ZornTouchGeniCore

extern "C" {
// [0]=frames, [1]=totalUs, [2]=retries, [3]=mode(0=gpio,1=geni-poll,2=geni-irq),
// [4]=actualMHz or (failStep<<16)|failCode, [5]=gpioIrqState(1=armed), [6]=gpioIrqCount, [7]=spiIrqCount
volatile uint32_t zorn_touch_perf[8] = {0, 0, 0, 0, 0, 0, 0, 0};
// Attach result (UINT32_MAX when disabled/unattempted), timeouts, re-probes.
volatile uint32_t zorn_touch_spi_diag[6] = {UINT32_MAX, 0, 0};
volatile uint32_t zorn_touch_active_contacts = 0;
uint32_t zorn_touch_epoch = 0;
// Absolute X/Y travel, matched single-finger steps and multi-contact reports.
// No coordinates or contact IDs leave the detector.
uint32_t zorn_touch_motion[4] = {};
}

namespace ZornTouchGeni26 {

static inline void motion(const ZornContacts::Frame &prev, const ZornContacts::Frame &next)
{
    if (next.count > 1) __atomic_fetch_add(&zorn_touch_motion[3], 1u, __ATOMIC_RELAXED);
    if (prev.count != 1 || next.count != 1 || prev.points[0].id != next.points[0].id) return;
    const auto &a = prev.points[0];
    const auto &b = next.points[0];
    __atomic_fetch_add(&zorn_touch_motion[0], uint32_t(a.x > b.x ? a.x - b.x : b.x - a.x), __ATOMIC_RELAXED);
    __atomic_fetch_add(&zorn_touch_motion[1], uint32_t(a.y > b.y ? a.y - b.y : b.y - a.y), __ATOMIC_RELAXED);
    __atomic_fetch_add(&zorn_touch_motion[2], 1u, __ATOMIC_RELAXED);
}

static inline void reportContacts(uint32_t count)
{
    __atomic_store_n(&zorn_touch_active_contacts, count, __ATOMIC_RELAXED);
    const uint32_t epoch = __atomic_load_n(&zorn_touch_epoch, __ATOMIC_RELAXED);
    if ((epoch & 1u) != uint32_t(count != 0))
        __atomic_store_n(&zorn_touch_epoch, epoch + 1u, __ATOMIC_RELEASE);
}

constexpr uint64_t GccBase = 0x00100000ULL;
constexpr uint32_t GccGpll0Mode = 0x00000u;
constexpr uint32_t GccGpll0Vote = 0x52020u;
constexpr uint32_t GccWrap1Vote = 0x52008u;
constexpr uint32_t VoteCore2x = 1u << 18;
constexpr uint32_t VoteCore = 1u << 19;
constexpr uint32_t VoteMAhb = 1u << 20;
constexpr uint32_t VoteSAhb = 1u << 21;
constexpr uint32_t VoteS4 = 1u << 26;
constexpr uint32_t VoteAll = VoteCore2x | VoteCore | VoteMAhb | VoteSAhb | VoteS4;
constexpr uint32_t HaltMAhb = 0x2313cu;
constexpr uint32_t HaltSAhb = 0x23140u;
constexpr uint32_t HaltCore = 0x23144u;
constexpr uint32_t HaltCore2x = 0x23154u;
constexpr uint32_t HaltS4 = 0x183bcu;
constexpr uint32_t S4CmdRcgr = 0x183c8u;
constexpr uint32_t RcgCfg = 0x04u;
constexpr uint32_t RcgM = 0x08u;
constexpr uint32_t RcgN = 0x0cu;
constexpr uint32_t RcgDfsrCmd = 0x14u;
constexpr unsigned DfsLevels = 8u;

constexpr uint64_t QupWrapperBase = 0x00ac0000ULL;
constexpr size_t QupWrapperSize = 0x2000u;
constexpr uint64_t SeBase = 0x00a90000ULL;
constexpr size_t SeSize = 0x4000u;
constexpr uint32_t SeIntid = 32u + 357u;
constexpr uint32_t TlmmSummaryIntid = 32u + 208u;

constexpr uint64_t AppsSmmuBase = 0x15000000ULL;
constexpr size_t AppsSmmuSize = 0xd0000u;
constexpr uint16_t QupSmmuSid = 0xa3u;

constexpr size_t DmaBytes = 4096u;
constexpr uint64_t DmaPhysMask36 = 0xffffff000ULL;
constexpr uint32_t SpiPinCfg = (1u << 2) | (2u << 6) | 1u; // qup1_se4_l0..l3, 6mA, pull-down
constexpr uint32_t DefaultSpiHz = 12000000u;

struct MmioWin {
    IODeviceMemory *dev = nullptr;
    IOMemoryMap *map = nullptr;
    uintptr_t va = 0;

    bool open(uint64_t pa, size_t len) {
        dev = IODeviceMemory::withRange(pa, len);
        if (!dev) return false;
        map = dev->map(kIOMapAnywhere | kIOMapInhibitCache);
        if (!map) { OSSafeReleaseNULL(dev); return false; }
        va = map->getVirtualAddress();
        if (!va) { close(); return false; }
        return true;
    }
    void close() {
        OSSafeReleaseNULL(map);
        OSSafeReleaseNULL(dev);
        va = 0;
    }
    uint32_t rd(uint32_t off) const {
        const uint32_t val = *reinterpret_cast<volatile uint32_t *>(va + off);
        __asm__ volatile("dmb oshld" ::: "memory");
        return val;
    }
    void wr(uint32_t off, uint32_t val) const {
        *reinterpret_cast<volatile uint32_t *>(va + off) = val;
        __asm__ volatile("dsb sy" ::: "memory");
    }
};

struct SpiWaitState : ZornSpiWake26 {
    uint64_t expectedEnd = 0;
    uint64_t deadline = 0;
    uint64_t pollTail = 0;
    unsigned sleepsLeft = 0;
    bool slept = false;
    bool woken = false;
};

static bool gGeniAttempted = false;
static bool gGeniActive = false;
static bool gGeniQualified = false;
static unsigned gConsecutiveErrors = 0;
static uint32_t gSavedGpioCfg[4] = {};
static MmioWin gWrapperWin;
static MmioWin gSeWin;
static IOBufferMemoryDescriptor *gDmaMem = nullptr;
static uint64_t gDmaPhys = 0;
static uint64_t gActualHz = 0;
static ZornTouchGeniCore::geni_spi gSpi{};
static SpiWaitState gSpiWait{};
static volatile uint32_t gSpiIrqSeq = 0;

static volatile uint32_t *gIrqPinRegs = nullptr;
static bool gTouchIrqArmed = false;
static volatile uint32_t gTouchIrqSeq = 0;
static uint32_t gGpioHalfTicks = 2u;

inline uint64_t readCntPct() {
    uint64_t val = 0;
    __asm__ volatile("isb\n\tmrs %0, cntpct_el0" : "=r"(val));
    return val;
}

inline uint64_t readCntFrq() {
    uint64_t hz = 0;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(hz));
    return hz ? hz : 19200000ULL;
}

inline void spinTicks(uint64_t ticks) {
    if (!ticks) return;
    const uint64_t start = readCntPct();
    while ((readCntPct() - start) < ticks) {}
}

inline size_t cacheLineBytes() {
    uint64_t ctr = 0;
    __asm__ volatile("mrs %0, ctr_el0" : "=r"(ctr));
    const size_t bytes = size_t(4u) << ((ctr >> 16) & 0xfu);
    return bytes >= 16u ? bytes : 64u;
}

static void cacheClean(void *, void *virt, size_t len) {
    const size_t step = cacheLineBytes();
    uintptr_t p = reinterpret_cast<uintptr_t>(virt) & ~(step - 1u);
    const uintptr_t end = reinterpret_cast<uintptr_t>(virt) + len;
    __asm__ volatile("dsb ishst" ::: "memory");
    for (; p < end; p += step)
        __asm__ volatile("dc cvac, %0" :: "r"(p) : "memory");
    __asm__ volatile("dsb sy" ::: "memory");
}

static void cacheCleanInval(void *, void *virt, size_t len) {
    const size_t step = cacheLineBytes();
    uintptr_t p = reinterpret_cast<uintptr_t>(virt) & ~(step - 1u);
    const uintptr_t end = reinterpret_cast<uintptr_t>(virt) + len;
    __asm__ volatile("dsb ish" ::: "memory");
    for (; p < end; p += step)
        __asm__ volatile("dc civac, %0" :: "r"(p) : "memory");
    __asm__ volatile("dsb sy" ::: "memory");
}

static void cacheInval(void *, void *virt, size_t len) {
    const size_t step = cacheLineBytes();
    uintptr_t p = reinterpret_cast<uintptr_t>(virt) & ~(step - 1u);
    const uintptr_t end = reinterpret_cast<uintptr_t>(virt) + len;
    __asm__ volatile("dsb sy" ::: "memory");
    for (; p < end; p += step)
        __asm__ volatile("dc civac, %0" :: "r"(p) : "memory");
    __asm__ volatile("dsb sy" ::: "memory");
}

static uint32_t geniIoRd(void *ctx, uint32_t reg) {
    const uint32_t val = *reinterpret_cast<volatile uint32_t *>(reinterpret_cast<uintptr_t>(ctx) + reg);
    __asm__ volatile("dmb oshld" ::: "memory");
    return val;
}

static void geniIoWr(void *ctx, uint32_t reg, uint32_t val) {
    *reinterpret_cast<volatile uint32_t *>(reinterpret_cast<uintptr_t>(ctx) + reg) = val;
    __asm__ volatile("dsb osh" ::: "memory");
}

static void spiEngineIrq(void *, uint32_t) {
    gic_v3_spi_mask(SeIntid);
    __atomic_fetch_add(&zorn_touch_perf[7], 1u, __ATOMIC_RELAXED);
    __atomic_fetch_add(&gSpiIrqSeq, 1u, __ATOMIC_RELEASE);
    thread_wakeup((event_t)&gSpiIrqSeq);
}

static void spiEngineSleep() {
    const uint32_t seen = __atomic_load_n(&gSpiIrqSeq, __ATOMIC_ACQUIRE);
    assert_wait_deadline((event_t)&gSpiIrqSeq, THREAD_UNINT, gSpiWait.deadline);
    gic_v3_spi_unmask(SeIntid);
    wait_result_t res = THREAD_AWAKENED;
    if (__atomic_load_n(&gSpiIrqSeq, __ATOMIC_ACQUIRE) != seen)
        clear_wait(current_thread(), THREAD_AWAKENED);
    else
        res = thread_block(THREAD_CONTINUE_NULL);
    gSpiWait.slept = true;
    gSpiWait.woken = res != THREAD_TIMED_OUT &&
        __atomic_load_n(&gSpiIrqSeq, __ATOMIC_ACQUIRE) != seen;
    if (!gSpiWait.woken) {
        gic_v3_spi_mask(SeIntid);
        gSpiWait.sleepsLeft = 0;
    }
}

static void geniIoDelayUs(void *, unsigned us) {
    if (us > 50u) { IODelay(us); return; }
    if (gSpiWait.sleepsLeft) {
        if (mach_absolute_time() + gSpiWait.pollTail < gSpiWait.expectedEnd) {
            --gSpiWait.sleepsLeft;
            spiEngineSleep();
            return;
        }
        gSpiWait.sleepsLeft = 0;
    }
    const uint64_t ticks = (readCntFrq() * us) / 1000000ULL + 1ULL;
    spinTicks(ticks);
}

static uint64_t parentSrcHz(unsigned sel) {
    if (sel == 0u) return 19200000ULL;
    if (sel == 1u) return 600000000ULL;
    if (sel == 6u) return 300000000ULL;
    return 0ULL;
}

static uint64_t decodeRcgHz(uint32_t cfg, uint32_t mreg, uint32_t nreg) {
    const unsigned src = (cfg >> 8) & 7u;
    const unsigned mode = (cfg >> 12) & 3u;
    const unsigned hid = cfg & 0x1fu;
    uint64_t rate = parentSrcHz(src);
    if (!rate) return 0ULL;
    if (hid) {
        rate = (rate * 2ULL) / (hid + 1u);
    }
    if (mode) {
        const uint32_t m = mreg & 0xffffu;
        const uint32_t n = ((~nreg) & 0xffffu) + m;
        if (n) rate = (rate * m) / n;
    }
    return rate;
}

static unsigned smmuAddrBits(unsigned code) {
    switch (code) {
    case 0: return 32; case 1: return 36; case 2: return 40;
    case 3: return 42; case 4: return 44; case 5: return 48;
    default: return 0;
    }
}

static uint32_t setupTouchSmmu(uint64_t dmaPhys, uint64_t dmaSize) {
    MmioWin smmu;
    if (!smmu.open(AppsSmmuBase, AppsSmmuSize)) return 0x4101u;
    const uint32_t idr0 = smmu.rd(0x20u);
    const uint32_t idr1 = smmu.rd(0x24u);
    const uint32_t idr2 = smmu.rd(0x28u);
    if (!(idr0 & (1u << 30)) || !(idr2 & (1u << 12))) { smmu.close(); return 0x4102u; }
    for (unsigned shift = 0; shift <= 8; shift += 4) {
        const unsigned bits = smmuAddrBits((idr2 >> shift) & 15u);
        if (!bits || dmaPhys >= (1ULL << bits) || dmaSize > (1ULL << bits) - dmaPhys) {
            smmu.close();
            return 0x4103u;
        }
    }
    unsigned count = idr0 & 255u;
    const unsigned banks = idr1 & 255u;
    const unsigned pages = 1u << (((idr1 >> 28) & 7u) + 1u);
    if ((idr1 >> 31) || !count || pages > 128u || banks < 16u || banks > 128u ||
        (pages + banks) * 4096u > AppsSmmuSize) {
        smmu.close();
        return 0x4104u;
    }
    if (count > 128u) count = 128u;

    // First check whether SID 0xa3 already has an exclusive mapping.
    int chosenSlot = -1;
    int chosenBank = -1;
    bool reuse = false;
    for (unsigned i = 0; i < count; ++i) {
        const uint32_t smr = smmu.rd(0x800u + 4u * i);
        if (!(smr & 0x80000000u)) continue;
        const uint32_t mask = (smr >> 16) & 0x7fffu;
        if (((smr ^ QupSmmuSid) & 0xffffu & ~mask) == 0u) {
            const uint32_t s2cr = smmu.rd(0xc00u + 4u * i);
            if (mask || ((s2cr >> 16) & 3u) != 0u) { smmu.close(); return 0x4105u; }
            chosenSlot = int(i);
            chosenBank = int(s2cr & 255u);
            reuse = true;
            break;
        }
    }

    if (!reuse) {
        // Pick FIRST free SMR slot (UFS & Wi-Fi pick LAST free slot -> zero slot race).
        for (unsigned i = 0; i < count; ++i) {
            if (!(smmu.rd(0x800u + 4u * i) & 0x80000000u)) {
                chosenSlot = int(i);
                break;
            }
        }
        if (chosenSlot < 0) { smmu.close(); return 0x4106u; }

        // Pick bank from [banks-5 .. banks-16] (disjoint from UFS banks-1 and Wi-Fi banks-2).
        for (unsigned fromTop = 4u; fromTop < 16u && fromTop < banks - 1u; ++fromTop) {
            const unsigned cand = banks - 1u - fromTop;
            bool used = false;
            for (unsigned i = 0; i < count; ++i) {
                const uint32_t smr = smmu.rd(0x800u + 4u * i);
                if (!(smr & 0x80000000u)) continue;
                const uint32_t s2cr = smmu.rd(0xc00u + 4u * i);
                if (((s2cr >> 16) & 3u) == 0u && (s2cr & 255u) == cand) {
                    used = true;
                    break;
                }
            }
            if (used) continue;
            const uint32_t sctlr = smmu.rd((pages + cand) * 4096u);
            if (sctlr & 1u) continue;
            chosenBank = int(cand);
            break;
        }
        if (chosenBank < 0) { smmu.close(); return 0x4107u; }
    }

    const unsigned bank = unsigned(chosenBank);
    const unsigned slot = unsigned(chosenSlot);
    const unsigned cb = (pages + bank) * 4096u;
    if (!reuse) smmu.wr(cb, 0u);
    if (smmu.rd(cb) != 0u) { smmu.close(); return 0x4108u; }
    if (smmu.rd(0x1800u + 4u * bank) != 1u) smmu.wr(0x1800u + 4u * bank, 1u);
    if (!reuse) smmu.wr(0x1000u + 4u * bank, 0x10000u);
    if (smmu.rd(0x1800u + 4u * bank) != 1u || smmu.rd(0x1000u + 4u * bank) != 0x10000u || smmu.rd(cb) != 0u) {
        smmu.close();
        return 0x4109u;
    }
    if (!reuse) {
        smmu.wr(0xc00u + 4u * slot, bank);
        if (smmu.rd(0xc00u + 4u * slot) != bank) { smmu.close(); return 0x410au; }
        smmu.wr(0x800u + 4u * slot, 0x80000000u | QupSmmuSid);
    }
    if (smmu.rd(0x800u + 4u * slot) != (0x80000000u | QupSmmuSid) ||
        smmu.rd(0xc00u + 4u * slot) != bank) {
        smmu.close();
        return 0x410bu;
    }
    smmu.close();
    return 0u;
}

static void recordFail(uint32_t step, uint32_t code) {
    __atomic_store_n(&zorn_touch_perf[3], 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&zorn_touch_perf[4], (step << 16) | (code & 0xffffu), __ATOMIC_RELAXED);
}

static void revertToGpio(ZornTouchIdBus &bus, uint32_t step, uint32_t code) {
    if (gSpiWait.armed) {
        gic_v3_spi_mask(SeIntid);
        gSpiWait.armed = false;
    }
    for (unsigned i = 0; i < 4u; ++i) {
        if (bus.pins[i] && gSavedGpioCfg[i]) {
            *reinterpret_cast<volatile uint32_t *>(bus.pins[i]) = gSavedGpioCfg[i];
        }
    }
    __asm__ volatile("dsb sy" ::: "memory");
    gGeniActive = false;
    recordFail(step, code);
}

static bool initGeniDma(ZornTouchIdBus &bus) {
    gGeniAttempted = true;
    uint32_t enabled = 1u;
    PE_parse_boot_argn("zorn_touch_geni", &enabled, sizeof(enabled));
    if (!enabled) { recordFail(1u, 0u); return false; }

    uint32_t targetHz = DefaultSpiHz;
    PE_parse_boot_argn("zorn_touch_spi_hz", &targetHz, sizeof(targetHz));
    if (targetHz < 1000000u) targetHz = 1000000u;
    if (targetHz > 15000000u) targetHz = 15000000u;

    // 1. Verify / vote GCC QUP1 SE4 clocks and read DFS table.
    MmioWin gccLow, gccS4, gccHalt, gccVote;
    if (!gccLow.open(GccBase + 0x00000u, 0x1000u) ||
        !gccS4.open(GccBase + 0x18000u, 0x1000u) ||
        !gccHalt.open(GccBase + 0x23000u, 0x1000u) ||
        !gccVote.open(GccBase + 0x52000u, 0x1000u)) {
        gccLow.close(); gccS4.close(); gccHalt.close(); gccVote.close();
        recordFail(2u, 1u);
        return false;
    }

    gccVote.wr(GccGpll0Vote & 0xfffu, gccVote.rd(GccGpll0Vote & 0xfffu) | 1u);
    for (unsigned i = 0; i < 5000u && !(gccLow.rd(GccGpll0Mode) & (1u << 31)); ++i) IODelay(10);
    gccVote.wr(GccWrap1Vote & 0xfffu, gccVote.rd(GccWrap1Vote & 0xfffu) | VoteAll);

    auto running = [](uint32_t cbcr) -> bool { return !(cbcr & (1u << 31)) || (cbcr & 2u); };
    bool clksOk = false;
    for (unsigned i = 0; i < 2000u && !clksOk; ++i) {
        clksOk = running(gccHalt.rd(HaltMAhb & 0xfffu)) &&
                 running(gccHalt.rd(HaltSAhb & 0xfffu)) &&
                 !(gccHalt.rd(HaltCore & 0xfffu) & (1u << 31)) &&
                 !(gccHalt.rd(HaltCore2x & 0xfffu) & (1u << 31)) &&
                 !(gccS4.rd(HaltS4 & 0xfffu) & (1u << 31));
        if (!clksOk) IODelay(10);
    }

    uint64_t levelHz[DfsLevels]{};
    const uint32_t rcgOff = S4CmdRcgr & 0xfffu;
    const uint32_t dfsr = gccS4.rd(rcgOff + RcgDfsrCmd);
    if (dfsr & 1u) {
        for (unsigned l = 0; l < DfsLevels; ++l) {
            const uint32_t cfg = gccS4.rd(rcgOff + 0x1cu + 4u * l);
            const uint32_t m = gccS4.rd(rcgOff + 0x5cu + 4u * l);
            const uint32_t n = gccS4.rd(rcgOff + 0x9cu + 4u * l);
            levelHz[l] = decodeRcgHz(cfg, m, n);
        }
    } else {
        levelHz[0] = decodeRcgHz(gccS4.rd(rcgOff + RcgCfg), gccS4.rd(rcgOff + RcgM), gccS4.rd(rcgOff + RcgN));
    }
    gccLow.close(); gccS4.close(); gccHalt.close(); gccVote.close();
    if (!clksOk) { recordFail(2u, 2u); return false; }

    // 2. Map QUP Wrapper + SE4 and read engine info.
    if (!gWrapperWin.open(QupWrapperBase, QupWrapperSize) || !gSeWin.open(SeBase, SeSize)) {
        gWrapperWin.close(); gSeWin.close();
        recordFail(3u, 1u);
        return false;
    }
    memset(&gSpi, 0, sizeof(gSpi));
    gSpi.se = {reinterpret_cast<void *>(gSeWin.va), geniIoRd, geniIoWr, geniIoDelayUs};
    gSpi.wrapper = {reinterpret_cast<void *>(gWrapperWin.va), geniIoRd, geniIoWr, geniIoDelayUs};
    int rc = ZornTouchGeniCore::geni_spi_read_info(&gSpi);
    if (rc || gSpi.info.protocol != GENI_PROTO_SPI || (gSpi.info.geni_status & 0x1001u)) {
        gWrapperWin.close(); gSeWin.close();
        recordFail(3u, rc ? uint32_t(-rc) : (0x100u | (gSpi.info.protocol & 0xffu)));
        return false;
    }

    // 3. Allocate 36-bit contiguous DMA buffer and program APPS SMMU SID 0xa3 bypass.
    gDmaMem = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
        kernel_task,
        static_cast<IOOptionBits>(kIODirectionInOut) | static_cast<IOOptionBits>(kIOMemoryPhysicallyContiguous),
        2u * DmaBytes,
        DmaPhysMask36);
    if (!gDmaMem || gDmaMem->prepare() != kIOReturnSuccess) {
        OSSafeReleaseNULL(gDmaMem);
        gWrapperWin.close(); gSeWin.close();
        recordFail(4u, 1u);
        return false;
    }
    addr64_t segLen = 0;
    gDmaPhys = gDmaMem->getPhysicalSegment(0, &segLen);
    uint8_t *virt = static_cast<uint8_t *>(gDmaMem->getBytesNoCopy());
    if (!virt || !gDmaPhys || segLen < 2u * DmaBytes) {
        OSSafeReleaseNULL(gDmaMem);
        gWrapperWin.close(); gSeWin.close();
        recordFail(4u, 2u);
        return false;
    }
    memset(virt, 0, 2u * DmaBytes);
    cacheCleanInval(nullptr, virt, 2u * DmaBytes);

    const uint32_t smmuErr = setupTouchSmmu(gDmaPhys, 2u * DmaBytes);
    if (smmuErr) {
        OSSafeReleaseNULL(gDmaMem);
        gWrapperWin.close(); gSeWin.close();
        recordFail(4u, smmuErr);
        return false;
    }

    // 4. Initialize GENI SPI in SE DMA mode.
    gSpi.use_dma = 1;
    gSpi.poll_limit = 400000u;
    gSpi.poll_only = 2; // leave SE_IRQ_EN on for SE4 IRQ wake
    gSpi.dma.ctx = nullptr;
    gSpi.dma.clean = cacheClean;
    gSpi.dma.clean_inval = cacheCleanInval;
    gSpi.dma.inval = cacheInval;
    gSpi.dma.tx_virt = virt;
    gSpi.dma.rx_virt = virt + DmaBytes;
    gSpi.dma.tx_phys = gDmaPhys;
    gSpi.dma.rx_phys = gDmaPhys + DmaBytes;
    gSpi.dma.size = DmaBytes;

    rc = ZornTouchGeniCore::geni_spi_init(&gSpi);
    if (rc) {
        OSSafeReleaseNULL(gDmaMem);
        gWrapperWin.close(); gSeWin.close();
        recordFail(5u, uint32_t(-rc));
        return false;
    }

    // 5. Choose best DFS level + divider <= targetHz.
    unsigned bestLevel = 0;
    uint64_t bestSclk = 0;
    uint64_t bestActual = 0;
    const unsigned os = gSpi.oversampling ? gSpi.oversampling : 1u;
    for (unsigned l = 0; l < DfsLevels; ++l) {
        const uint64_t f = levelHz[l];
        if (!f) continue;
        const uint64_t denom = uint64_t(os) * targetHz;
        const uint64_t div = (f + denom - 1ULL) / denom;
        if (div == 0ULL || div > GENI_CLK_DIV_MAX) continue;
        const uint64_t actual = f / (uint64_t(os) * div);
        if (actual > bestActual) {
            bestActual = actual;
            bestLevel = l;
            bestSclk = f;
        }
    }
    if (!bestActual) {
        bestLevel = 0;
        bestSclk = 19200000ULL;
        const uint64_t div = (bestSclk + uint64_t(os) * targetHz - 1ULL) / (uint64_t(os) * targetHz);
        bestActual = bestSclk / (uint64_t(os) * (div ? div : 1ULL));
    }
    rc = ZornTouchGeniCore::geni_spi_set_clock(&gSpi, targetHz, static_cast<unsigned>(bestSclk), bestLevel);
    if (!rc) rc = ZornTouchGeniCore::geni_spi_setup(&gSpi, 0u, 0u);
    if (rc) {
        OSSafeReleaseNULL(gDmaMem);
        gWrapperWin.close(); gSeWin.close();
        recordFail(6u, uint32_t(-rc));
        return false;
    }
    gActualHz = bestActual;

    // 6. Attach SE4 GIC SPI 357 (INTID 389) masked for sleep-through DMA.
    uint32_t wantSpiIrq = 1u;
    PE_parse_boot_argn("zorn_touch_spi_irq", &wantSpiIrq, sizeof(wantSpiIrq));
    if (wantSpiIrq) {
        // As in ZornIrisDevice26, select the boot CPU before the sole
        // masked attach. r303 requested MPIDR 0x100 but read back zero.
        // This runs in the calibration worker outside its status lock.
        processor_t bootProc = cpu_to_processor(ml_get_boot_cpu_number());
        processor_t prior = bootProc ? thread_bind(bootProc) : nullptr;
        if (bootProc) thread_block(THREAD_CONTINUE_NULL);
        ZornGicSpiObservation26 obs{};
        const kern_return_t kr = gic_v3_spi_attach_masked_observed(SeIntid, false, spiEngineIrq, nullptr, &obs);
        if (bootProc) thread_bind(prior);
        __atomic_store_n(&zorn_touch_spi_diag[3], uint32_t(obs.requestedRoute), __ATOMIC_RELAXED);
        __atomic_store_n(&zorn_touch_spi_diag[4], uint32_t(obs.route), __ATOMIC_RELAXED);
        const uint32_t check = (obs.readMask << 24) | (obs.priority << 16) | (obs.configuration << 8) |
            (obs.enabled << 2) | (obs.group << 1) | obs.modifier;
        __atomic_store_n(&zorn_touch_spi_diag[5], check, __ATOMIC_RELAXED);
        __atomic_store_n(&zorn_touch_spi_diag[0], uint32_t(kr), __ATOMIC_RELAXED);
        if (kr == KERN_SUCCESS) {
            gSpiWait.armed = true;
            nanoseconds_to_absolutetime(120000ULL, &gSpiWait.pollTail);
        }
    }

    // 7. Save GPIO bit-bang pin configs and switch GPIO 48..51 to qup1_se4_l0..l3.
    for (unsigned i = 0; i < 4u; ++i) {
        gSavedGpioCfg[i] = bus.read(i, 0u);
        *reinterpret_cast<volatile uint32_t *>(bus.pins[i]) = SpiPinCfg;
    }
    __asm__ volatile("dsb sy" ::: "memory");

    gGeniActive = true;
    __atomic_store_n(&zorn_touch_perf[3], gSpiWait.armed ? 2u : 1u, __ATOMIC_RELAXED);
    __atomic_store_n(&zorn_touch_perf[4], static_cast<uint32_t>(gActualHz / 1000000ULL), __ATOMIC_RELAXED);
    return true;
}

static unsigned readMatrixFrameGpio(ZornTouchIdBus &bus, ZornFt::MatrixFrameResult &result) {
    result = {};
    static const uint8_t tx[1513] = {0x01, 0xa0, 0x05, 0xe0};
    auto *misoReg = reinterpret_cast<volatile uint32_t *>(bus.pins[0] + 4);
    auto *mosiReg = reinterpret_cast<volatile uint32_t *>(bus.pins[1] + 4);
    auto *clkReg = reinterpret_cast<volatile uint32_t *>(bus.pins[2] + 4);
    auto *csReg = reinterpret_cast<volatile uint32_t *>(bus.pins[3] + 4);
    for (unsigned retry = 0; retry < 3u; ++retry) {
        ++result.attempts;
        for (auto &v : result.raw) v = 0xff;
        const uint32_t halfTicks = gGpioHalfTicks;
        const uint32_t mosiBase = bus.read(1, 4) & ~2u;
        const uint32_t clkBase = bus.read(2, 4) & ~2u;
        const uint32_t csBase = bus.read(3, 4) & ~2u;
        *clkReg = clkBase;
        *csReg = csBase;
        __asm__ volatile("dsb osh" ::: "memory");
        bus.delay(1);
        uint8_t curMosi = 2u;
        for (unsigned i = 0; i < 1513u; ++i) {
            const uint8_t send = tx[i];
            uint8_t receive = 0u;
            for (unsigned bit = 0; bit < 8u; ++bit) {
                const uint8_t b = (send >> (7u - bit)) & 1u;
                if (b != curMosi) {
                    *mosiReg = mosiBase | (b ? 2u : 0u);
                    __asm__ volatile("dsb osh" ::: "memory");
                    curMosi = b;
                }
                spinTicks(halfTicks);
                *clkReg = clkBase | 2u;
                __asm__ volatile("dsb osh" ::: "memory");
                spinTicks(halfTicks);
                const uint32_t sample = *misoReg;
                __asm__ volatile("dmb oshld" ::: "memory");
                receive = static_cast<uint8_t>((static_cast<unsigned>(receive) << 1) | (sample & 1u));
                *clkReg = clkBase;
                __asm__ volatile("dsb osh" ::: "memory");
            }
            result.raw[i] = receive;
            bus.afterByte(i + 1u);
        }
        bus.delay(1);
        *csReg = csBase | 2u;
        __asm__ volatile("dsb osh" ::: "memory");
        bus.delay(1);
        if (result.raw[3] & 0xa0u) result.error = 3u;
        else if (ZornFt::crc(result.raw + 7, 1504u) != (result.raw[1511] | (uint16_t(result.raw[1512]) << 8))) result.error = 4u;
        else result.error = 0u;
        bus.delay(150);
        if (!result.error) break;
        __atomic_fetch_add(&zorn_touch_perf[2], 1u, __ATOMIC_RELAXED);
        if (gGpioHalfTicks < 20u) {
            gGpioHalfTicks = (gGpioHalfTicks + 2u <= 20u) ? (gGpioHalfTicks + 2u) : 20u;
        }
    }
    return result.error;
}

static unsigned readMatrixFrameGeni(ZornTouchIdBus &bus, ZornFt::MatrixFrameResult &result) {
    result = {};
    static const uint8_t tx[1513] = {0x01, 0xa0, 0x05, 0xe0};
    int lastRc = 0;
    for (unsigned retry = 0; retry < 3u; ++retry) {
        ++result.attempts;
        for (auto &v : result.raw) v = 0xff;
        const bool sleeps = gSpiWait.armed && gActualHz >= 1000000ULL;
        if (sleeps) {
            uint64_t clocked = 0, margin = 0;
            nanoseconds_to_absolutetime((1513ULL * 8ULL * 1000000000ULL) / gActualHz, &clocked);
            nanoseconds_to_absolutetime(8000000ULL, &margin);
            gSpiWait.expectedEnd = mach_absolute_time() + clocked;
            gSpiWait.deadline = gSpiWait.expectedEnd + margin;
            gSpiWait.slept = false;
            gSpiWait.woken = false;
            gSpiWait.sleepsLeft = 2u;
        }
        lastRc = ZornTouchGeniCore::geni_spi_transfer(&gSpi, tx, result.raw, 1513u, 0);
        if (sleeps) {
            gSpiWait.sleepsLeft = 0;
            if (gSpiWait.slept) {
                if (!gSpiWait.woken)
                    __atomic_fetch_add(&zorn_touch_spi_diag[1], 1u, __ATOMIC_RELAXED);
                if (!gSpiWait.completion(gSpiWait.woken)) {
                    gic_v3_spi_mask(SeIntid);
                    __atomic_store_n(&zorn_touch_perf[3], 1u, __ATOMIC_RELAXED);
                }
            }
        }
        if (lastRc) result.error = 2u;
        else if (result.raw[3] & 0xa0u) result.error = 3u;
        else if (ZornFt::crc(result.raw + 7, 1504u) != (result.raw[1511] | (uint16_t(result.raw[1512]) << 8))) result.error = 4u;
        else result.error = 0u;
        bus.delay(150);
        if (!result.error) {
            if (!sleeps && gSpiWait.polledFrame()) {
                __atomic_store_n(&zorn_touch_spi_diag[2], gSpiWait.probes, __ATOMIC_RELAXED);
                __atomic_store_n(&zorn_touch_perf[3], 2u, __ATOMIC_RELAXED);
            }
            gGeniQualified = true;
            gConsecutiveErrors = 0;
            return 0u;
        }
        __atomic_fetch_add(&zorn_touch_perf[2], 1u, __ATOMIC_RELAXED);
    }

    ++gConsecutiveErrors;
    if (!gGeniQualified || gConsecutiveErrors >= 5u) {
        const uint32_t diagCode = lastRc ? uint32_t(-lastRc) : ((result.error << 8) | result.raw[3]);
        revertToGpio(bus, gGeniQualified ? 8u : 7u, diagCode);
        return readMatrixFrameGpio(bus, result);
    }
    return result.error;
}

static unsigned readMatrixFrameAuto(ZornTouchIdBus &bus, ZornFt::MatrixFrameResult &result) {
    if (!gGeniAttempted) (void)initGeniDma(bus);
    const uint64_t hz = readCntFrq();
    const uint64_t t0 = readCntPct();
    const unsigned err = gGeniActive ? readMatrixFrameGeni(bus, result) : readMatrixFrameGpio(bus, result);
    const uint64_t dtUs = ((readCntPct() - t0) * 1000000ULL) / hz;
    __atomic_fetch_add(&zorn_touch_perf[0], 1u, __ATOMIC_RELAXED);
    __atomic_fetch_add(&zorn_touch_perf[1], static_cast<uint32_t>(dtUs), __ATOMIC_RELAXED);
    return err;
}

static void touchGpioIrq(void *, uint32_t) {
    if (!gIrqPinRegs) return;
    if (!(gIrqPinRegs[0xc / 4] & 1u)) return;
    gIrqPinRegs[0xc / 4] = 0u;
    __asm__ volatile("dsb sy" ::: "memory");
    __atomic_fetch_add(&zorn_touch_perf[6], 1u, __ATOMIC_RELAXED);
    __atomic_fetch_add(&gTouchIrqSeq, 1u, __ATOMIC_RELEASE);
    thread_wakeup((event_t)&gTouchIrqSeq);
}

} // namespace ZornTouchGeni26

extern "C" void zorn26_touch_arm_irq(uintptr_t irqPinVa) {
    if (ZornTouchGeni26::gTouchIrqArmed || !irqPinVa) return;
    uint32_t wantIrq = 1u;
    PE_parse_boot_argn("zorn_touch_irq", &wantIrq, sizeof(wantIrq));
    if (!wantIrq) {
        __atomic_store_n(&zorn_touch_perf[5], 0u, __ATOMIC_RELAXED);
        return;
    }
    auto *pin = reinterpret_cast<volatile uint32_t *>(irqPinVa);
    ZornTouchGeni26::gIrqPinRegs = pin;
    // SM8650 pinctrl-pineapple.c: intr_target_bit=8 (kpss=3), detection=2 (neg-edge), polarity=1 (required for 2-bit edge), raw_status=4
    uint32_t cfg = pin[0x8 / 4];
    cfg &= ~((7u << 8) | (3u << 2) | (1u << 1) | 1u);
    cfg |= (3u << 8) | (2u << 2) | (1u << 1) | (1u << 4);
    pin[0x8 / 4] = cfg;
    pin[0xc / 4] = 0u;
    __asm__ volatile("dsb sy" ::: "memory");

    const kern_return_t kr = gic_v3_spi_attach(ZornTouchGeni26::TlmmSummaryIntid, false,
        ZornTouchGeni26::touchGpioIrq, nullptr);
    if (kr != KERN_SUCCESS) {
        __atomic_store_n(&zorn_touch_perf[5], (uint32_t(kr) << 16) | 2u, __ATOMIC_RELAXED);
        return;
    }
    pin[0x8 / 4] = cfg | 1u;
    __asm__ volatile("dsb sy" ::: "memory");
    ZornTouchGeni26::gTouchIrqArmed = true;
    __atomic_store_n(&zorn_touch_perf[5], 1u, __ATOMIC_RELAXED);
}

extern "C" uint32_t zorn26_touch_irq_seq(void) {
    return __atomic_load_n(&ZornTouchGeni26::gTouchIrqSeq, __ATOMIC_ACQUIRE);
}

extern "C" void zorn26_touch_disarm_irq(void) {
    if (!ZornTouchGeni26::gTouchIrqArmed || !ZornTouchGeni26::gIrqPinRegs) return;
    auto *pin = ZornTouchGeni26::gIrqPinRegs;
    pin[0x8 / 4] = pin[0x8 / 4] & ~(1u | (1u << 4));
    pin[0xc / 4] = 0u;
    __asm__ volatile("dsb sy" ::: "memory");
    ZornTouchGeni26::gTouchIrqArmed = false;
}

extern "C" void zorn26_touch_wait_frame(uint32_t seqBeforeRead, unsigned active, unsigned fallbackPollMs) {
    const uint32_t mode = __atomic_load_n(&zorn_touch_perf[3], __ATOMIC_RELAXED);
    if (mode == 0u) {
        const unsigned sleepMs = (fallbackPollMs == 20u) ? (active ? 4u : 15u) : fallbackPollMs;
        IOSleep(sleepMs);
        return;
    }
    if (ZornTouchGeni26::gTouchIrqArmed) {
        if (__atomic_load_n(&ZornTouchGeni26::gTouchIrqSeq, __ATOMIC_ACQUIRE) != seqBeforeRead)
            return;
        const unsigned timeoutMs = active ? 12u : 30u;
        uint64_t deadline = 0;
        clock_interval_to_deadline(timeoutMs, NSEC_PER_MSEC, &deadline);
        assert_wait_deadline((event_t)&ZornTouchGeni26::gTouchIrqSeq, THREAD_UNINT, deadline);
        if (__atomic_load_n(&ZornTouchGeni26::gTouchIrqSeq, __ATOMIC_ACQUIRE) != seqBeforeRead)
            clear_wait(current_thread(), THREAD_AWAKENED);
        else
            thread_block(THREAD_CONTINUE_NULL);
        return;
    }
    IOSleep(fallbackPollMs == 20u ? (active ? 8u : 16u) : fallbackPollMs);
}
