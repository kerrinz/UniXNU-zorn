// SPDX-License-Identifier: BSD-2-Clause-Patent
// Redmi K80 (zorn, SM8650 / DPU 10.0) iOS 27 (24A446) support for:
//   1. Zero-copy DPU SMMU direct scanout (native_ufs_dpu_state / native_ufs_dpu_map)
//   2. K80 O11 OLED hardware DSI0 v2.8 backlight (qcom_dsi_backlight_set_level)
//
// Reuses verified K80 SM8650 hardware constants and register sequences from
// patches/gpu/ios26-perf-dvfs/ZornDpuSmmu26.h and native/display/ZornDsiBrightness.h.
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <kern/task.h>
#include <libkern/libkern.h>
#include <pexpert/pexpert.h>
#include <stdint.h>
#include <string.h>

extern "C" {
volatile uint32_t native_ufs_dpu_state = 0;
volatile uint32_t zorn_bl27_stats[4] = {}; // [0]=state, [1]=last_dbv, [2]=writes, [3]=errors
}

namespace {

inline constexpr uint64_t kAppsSmmuBase = 0x15000000ULL;
inline constexpr size_t kAppsSmmuSize = 0xd0000u;
inline constexpr uint64_t kMdpBase = 0x0ae00000ULL;
inline constexpr size_t kMdpSize = 0x20000u;

inline constexpr uint32_t kDpuSlot = 3u;
inline constexpr uint32_t kDpuBank = 3u;
inline constexpr uint32_t kDpuExpectedSmr = 0x80021c00u;
inline constexpr uint32_t kDpuFaults = 0x7eu;

inline constexpr uint32_t kDpuWindow = 0x10000000u;
inline constexpr uint32_t kDpuSlots = 4u;
inline constexpr uint32_t kDpuSlotBytes = 32u << 20;
inline constexpr uint32_t kDpuSlotPages = 8192u;
inline constexpr uint32_t kDpuSlotTables = 16u;

inline constexpr uint32_t kSplashStart = 0xfc400000u;
inline constexpr uint32_t kSplashEnd = 0xfef00000u;
inline constexpr uint32_t kLargeBlock = 1u << 21;
inline constexpr uint32_t kSplashAligned = kSplashStart & ~(kLargeBlock - 1u);
inline constexpr uint32_t kSplashBlocks =
    (kSplashEnd - kSplashAligned + kLargeBlock - 1u) / kLargeBlock;
inline constexpr uint32_t kSplashL2 = 2u + kDpuSlots * kDpuSlotTables;
inline constexpr size_t kTablePages = kSplashL2 + 1u + kSplashBlocks;
inline constexpr size_t kTableBytes = kTablePages * 4096u;
inline constexpr size_t kAllocBytes = (kTableBytes + 16383u) & ~size_t(16383u);

inline constexpr uint64_t kLeafAttrs =
    (3ULL << 53) | (1ULL << 10) | (3ULL << 6) | 3ULL;

static bool gDpuTried = false;
static bool gDpuActive = false;
static IOMemoryMap *gDpuSmmuMap = nullptr;
static IOMemoryMap *gDpuMdpMap = nullptr;
static IOBufferMemoryDescriptor *gDpuTables = nullptr;
static uintptr_t gDpuSmmuVa = 0;
static uintptr_t gDpuCbVa = 0;
static uintptr_t gDpuMdpVa = 0;
static uint64_t *gDpuL1 = nullptr;
static IOLock *gDpuLock = nullptr;

inline uint32_t rd32(uintptr_t base, uint32_t off)
{
    const uint32_t v = *reinterpret_cast<volatile uint32_t *>(base + off);
    __asm__ volatile("dmb oshld" ::: "memory");
    return v;
}

inline void wr32(uintptr_t base, uint32_t off, uint32_t v)
{
    *reinterpret_cast<volatile uint32_t *>(base + off) = v;
    __asm__ volatile("dsb sy" ::: "memory");
}

inline void cleanRange(const void *ptr, size_t len)
{
    if (!ptr || !len) {
        return;
    }
    const uintptr_t start = reinterpret_cast<uintptr_t>(ptr) & ~uintptr_t(63u);
    const uintptr_t end = reinterpret_cast<uintptr_t>(ptr) + len;
    for (uintptr_t addr = start; addr < end; addr += 64u) {
        __asm__ volatile("dc cvac, %0" : : "r"(addr) : "memory");
    }
    __asm__ volatile("dsb sy" ::: "memory");
}

bool tlbFlush(uintptr_t cb)
{
    wr32(cb, 0x618u, 0u);
    wr32(cb, 0x7f0u, 0xffffffffu);
    for (unsigned i = 0; i < 10000u; ++i) {
        if ((rd32(cb, 0x7f4u) & 1u) == 0u) {
            return true;
        }
        IODelay(1);
    }
    return (rd32(cb, 0x7f4u) & 1u) == 0u;
}

uint64_t dpuPagePa(unsigned pageIdx)
{
    IOByteCount segLen = 0;
    const uint64_t pa = gDpuTables->getPhysicalSegment(
        static_cast<size_t>(pageIdx) * 4096u, &segLen, kIOMemoryMapperNone);
    return (segLen >= 4096u && !(pa & 4095ULL) && pa < (1ULL << 36)) ? pa : 0ULL;
}

// K80 O11 OLED DSI0 v2.8 hardware backlight (0x0ae94000, 4 KiB)
inline constexpr uint64_t kDsi0Base = 0x0ae94000ULL;
inline constexpr size_t kDsi0Size = 0x1000u;

// =========================================================================
// K80 O11 OLED INTF1 AutoRefresh live cadence switch (ZornK80AutorefreshPeriod347)
// UEFI leaves AutoRefreshConfig (0x0ae362b4) at 0x8000003c (every 60 TE ~= 2 Hz).
// Switch cleanly to 0x80000002 (60 Hz) or 0x80000001 (120 Hz).
// =========================================================================
inline constexpr uint64_t kIntfPageBase = 0x0ae34000ULL;
inline constexpr size_t kIntfPageSize = 0x8000u;
inline constexpr uint32_t kIntfOff = 0x2000u;
inline constexpr uint32_t kTearOff = 0x2800u;
inline constexpr uint32_t kTearSyncVsync = 0x288u;
inline constexpr uint32_t kExternalTe = 1u << 20;
inline constexpr uint32_t kAutoRefreshCfg = 0x2b4u;
inline constexpr uint32_t kAutoRefreshStatus = 0x2c0u;
inline constexpr uint32_t kAutoEnabled = 1u << 31;
inline constexpr uint32_t kAutoInherited = 0x8000003cu;
inline constexpr uint32_t kAutoLive60 = 0x80000002u;
inline constexpr uint32_t kAutoLive120 = 0x80000001u;
inline constexpr uint32_t kWriteLine = 0x2b0u;
inline constexpr uint32_t kInterfaceFrames = 0xacu;
inline constexpr uint32_t kTearEnable = 0x0u;
inline constexpr uint32_t kTearDoneMask = 0x3u;
inline constexpr uint32_t kDsiStatus = 0x008u;
inline constexpr uint32_t kDsiCmdMdpBusy = 1u << 2;
inline constexpr uint32_t kDsiIrq = 0x110u;
inline constexpr uint32_t kDsiDoneEnabled = 1u << 9;
inline constexpr uint32_t kDsiError = 1u << 24;

void zornDpuSetLiveCadence()
{
    unsigned enableAr = 1u;
    PE_parse_boot_argn("zorn-autorefresh", &enableAr, sizeof(enableAr));
    if (!enableAr) {
        printf("[ZORN27] dpu27: cadence skipped (zorn-autorefresh=0)\n");
        return;
    }

    unsigned vsyncHz = 60u;
    PE_parse_boot_argn("vsync", &vsyncHz, sizeof(vsyncHz));
    const uint32_t target = (vsyncHz > 60u) ? kAutoLive120 : kAutoLive60;

    IODeviceMemory *intfDev = IODeviceMemory::withRange(kIntfPageBase, kIntfPageSize);
    IOMemoryMap *intfMap = intfDev ? intfDev->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
    OSSafeReleaseNULL(intfDev);

    IODeviceMemory *dsiDev = IODeviceMemory::withRange(kDsi0Base, kDsi0Size);
    IOMemoryMap *dsiMap = dsiDev ? dsiDev->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
    OSSafeReleaseNULL(dsiDev);

    if (!intfMap || !dsiMap || !intfMap->getVirtualAddress() || !dsiMap->getVirtualAddress()) {
        printf("[ZORN27] dpu27: cadence map failed intf=%p dsi=%p\n", intfMap, dsiMap);
        OSSafeReleaseNULL(intfMap);
        OSSafeReleaseNULL(dsiMap);
        return;
    }

    const uintptr_t intf = intfMap->getVirtualAddress() + kIntfOff;
    const uintptr_t tear = intfMap->getVirtualAddress() + kTearOff;
    const uintptr_t dsi = dsiMap->getVirtualAddress();

    const uint32_t savedVsync = rd32(intf, kTearSyncVsync);
    const uint32_t curAuto = rd32(intf, kAutoRefreshCfg);
    const uint32_t tearEn = rd32(tear, kTearEnable);
    const uint32_t dsiIrq = rd32(dsi, kDsiIrq);

    if (curAuto == target && (savedVsync & kExternalTe)) {
        printf("[ZORN27] dpu27: cadence already live 0x%x vsync=%u\n", curAuto, vsyncHz);
        OSSafeReleaseNULL(intfMap);
        OSSafeReleaseNULL(dsiMap);
        return;
    }

    const bool legalFrom = (curAuto == kAutoInherited || curAuto == kAutoLive60 || curAuto == kAutoLive120);
    if (!(savedVsync & kExternalTe) || !legalFrom ||
        (tearEn & kTearDoneMask) != 0u ||
        (dsiIrq & (kDsiDoneEnabled | kDsiError)) != 0u) {
        printf("[ZORN27] dpu27: cadence refused qualify vsync_cfg=0x%x auto=0x%x tear=0x%x dsi=0x%x\n",
               savedVsync, curAuto, tearEn, dsiIrq);
        OSSafeReleaseNULL(intfMap);
        OSSafeReleaseNULL(dsiMap);
        return;
    }

    const uint32_t detached = savedVsync & ~kExternalTe;
    wr32(intf, kTearSyncVsync, detached);
    if (rd32(intf, kTearSyncVsync) != detached) {
        printf("[ZORN27] dpu27: cadence detach TE verify failed\n");
        wr32(intf, kTearSyncVsync, savedVsync);
        OSSafeReleaseNULL(intfMap);
        OSSafeReleaseNULL(dsiMap);
        return;
    }

    const uint32_t disabled = curAuto & ~kAutoEnabled;
    wr32(intf, kAutoRefreshCfg, disabled);
    if (rd32(intf, kAutoRefreshCfg) != disabled) {
        printf("[ZORN27] dpu27: cadence disable AR verify failed\n");
        wr32(intf, kTearSyncVsync, savedVsync);
        wr32(intf, kAutoRefreshCfg, curAuto);
        OSSafeReleaseNULL(intfMap);
        OSSafeReleaseNULL(dsiMap);
        return;
    }

    bool drained = false;
    bool prevQuiet = false;
    uint32_t lastFrames = 0;
    uint32_t lastBusy = 0;
    uint32_t lastDsiSt = 0;
    uint32_t lastLine = 0;
    unsigned polls = 0;
    while (polls < 25u) {
        IODelay(2000);
        ++polls;
        const uint32_t busy = rd32(intf, kAutoRefreshStatus);
        const uint32_t dsiSt = rd32(dsi, kDsiStatus);
        const uint32_t line = rd32(intf, kWriteLine);
        const uint32_t frames = rd32(intf, kInterfaceFrames);
        const uint32_t prevFrames = lastFrames;
        lastBusy = busy;
        lastDsiSt = dsiSt;
        lastLine = line;
        lastFrames = frames;
        const bool quiet = (busy == 0u) && ((dsiSt & kDsiCmdMdpBusy) == 0u) &&
                           (line == 0u || line >= 3200u);
        if (quiet && prevQuiet && frames == prevFrames) {
            drained = true;
            break;
        }
        prevQuiet = quiet;
    }

    if (!drained) {
        printf("[ZORN27] dpu27: cadence drain failed polls=%u busy=0x%x dsi_st=0x%x line=%u frames=%u\n",
               polls, lastBusy, lastDsiSt, lastLine, lastFrames);
        wr32(intf, kTearSyncVsync, savedVsync);
        wr32(intf, kAutoRefreshCfg, curAuto);
        OSSafeReleaseNULL(intfMap);
        OSSafeReleaseNULL(dsiMap);
        return;
    }

    wr32(intf, kTearSyncVsync, savedVsync);
    const uint32_t rbVsync = rd32(intf, kTearSyncVsync);
    if (rbVsync != savedVsync) {
        printf("[ZORN27] dpu27: cadence restore TE verify failed got=0x%x want=0x%x\n",
               rbVsync, savedVsync);
        wr32(intf, kAutoRefreshCfg, curAuto);
        OSSafeReleaseNULL(intfMap);
        OSSafeReleaseNULL(dsiMap);
        return;
    }

    wr32(intf, kAutoRefreshCfg, target);
    const uint32_t rbAuto = rd32(intf, kAutoRefreshCfg);
    if (rbAuto != target) {
        printf("[ZORN27] dpu27: cadence apply verify failed got=0x%x want=0x%x\n",
               rbAuto, target);
        wr32(intf, kAutoRefreshCfg, curAuto);
        OSSafeReleaseNULL(intfMap);
        OSSafeReleaseNULL(dsiMap);
        return;
    }

    printf("[ZORN27] dpu27: cadence 0x%x->0x%x polls=%u frames=%u vsync=%u\n",
           curAuto, target, polls, lastFrames, vsyncHz);
    OSSafeReleaseNULL(intfMap);
    OSSafeReleaseNULL(dsiMap);
}

// =========================================================================
// K80 O11 OLED DSI0 v2.8 hardware backlight (0x0ae94000, 4 KiB)
// =========================================================================
inline constexpr uint32_t kDsiIrqMasks = 0xa222aa02u;
inline constexpr uint32_t kBlDbvMin = 15u;
inline constexpr uint32_t kBlDbvMax = 2047u;

enum BlError : uint32_t {
    kBlOk = 0,
    kBlHandoff = 1,
    kBlBusy = 2,
    kBlExistingError = 3,
    kBlTimeout = 4,
    kBlTransferError = 5,
    kBlResponse = 6,
    kBlRange = 7,
};

static bool gBlTried = false;
static bool gBlReady = false;
static bool gBlPoisoned = false;
static IOMemoryMap *gBlMap = nullptr;
static volatile uint32_t *gBlRegs = nullptr;
static uint64_t gBlFreq = 0;
static uint32_t gBlSavedDma = 0;
static uint32_t gBlSavedLen = 0;
static uint32_t gBlLastDbv = 0;
static IOLock *gBlLock = nullptr;

inline uint64_t cntPct()
{
    uint64_t value = 0;
    __asm__ volatile("isb\n\tmrs %0, cntpct_el0" : "=r"(value) :: "memory");
    return value;
}

inline uint32_t blRead(uint32_t off)
{
    const uint32_t v = gBlRegs[off / 4u];
    __asm__ volatile("dsb sy" ::: "memory");
    return v;
}

inline void blWrite(uint32_t off, uint32_t v)
{
    gBlRegs[off / 4u] = v;
    __asm__ volatile("dsb sy" ::: "memory");
}

void blDelayUs(uint32_t us)
{
    const uint64_t start = cntPct();
    const uint64_t ticks = (gBlFreq * static_cast<uint64_t>(us) + 999999ULL) / 1000000ULL;
    while (cntPct() - start < ticks) {
        __asm__ volatile("yield" ::: "memory");
    }
}

bool blHealthy()
{
    return !(blRead(0x110u) & (1u << 24)) &&
           !blRead(0x068u) &&
           !(blRead(0x0c0u) & 0x111u) &&
           !(blRead(0x0b4u) & 0x11111u) &&
           !(blRead(0x00cu) & 0xcccc0480u) &&
           !(blRead(0x120u) & 0x10000u);
}

bool blTransfer(uint32_t first, uint32_t second, uint32_t &err)
{
    if (gBlPoisoned || blRead(0x008u) != 0u) {
        err = kBlBusy;
        return false;
    }
    if (!blHealthy()) {
        err = kBlExistingError;
        return false;
    }
    const uint32_t masks = blRead(0x110u) & kDsiIrqMasks;
    blWrite(0x110u, masks | 0x100001u);
    if (blRead(0x110u) & 0x100001u) {
        err = kBlExistingError;
        return false;
    }
    blWrite(0x15cu, 0x30006u);
    blWrite(0x17cu, first);
    blWrite(0x17cu, second);
    // HS, VC0, unicast, embedded FIFO (never DMA).
    blWrite(0x03cu, (gBlSavedDma & ~0xc4000000u) | 0x10000000u);
    blWrite(0x04cu, 8u);
    blWrite(0x090u, 1u);
    bool done = false;
    for (unsigned i = 0; i < 500u; ++i) {
        if (blRead(0x110u) & 1u) {
            done = true;
            break;
        }
        blDelayUs(10u);
    }
    if (!done || blRead(0x008u) != 0u) {
        // Never reset a potentially active DSI engine; poison and stop.
        gBlPoisoned = true;
        err = kBlTimeout;
        return false;
    }
    const bool clean = blHealthy();
    blWrite(0x110u, masks | 0x100001u);
    blWrite(0x15cu, 0u);
    blWrite(0x1ecu, 1u);
    blDelayUs(1u);
    blWrite(0x1ecu, 0u);
    blWrite(0x04cu, gBlSavedLen);
    blWrite(0x03cu, gBlSavedDma);
    if (!clean) {
        err = kBlTransferError;
        return false;
    }
    err = kBlOk;
    return true;
}

bool blQualify(uint32_t &err)
{
    if (blRead(0x000u) != 0x20080000u || blRead(0x004u) != 0x1f5u ||
        blRead(0x084u) != 0x80000004u || (blRead(0x0a8u) & 0x1f1fu) != 0x1f1fu ||
        blRead(0x15cu) != 0u || blRead(0x2ccu) != 0u || (blRead(0x330u) & 1u) != 0u) {
        err = kBlHandoff;
        return false;
    }
    if (blRead(0x008u) != 0u) {
        err = kBlBusy;
        return false;
    }
    if (!blHealthy()) {
        err = kBlExistingError;
        return false;
    }
    gBlSavedDma = blRead(0x03cu);
    gBlSavedLen = blRead(0x04cu);
    if (gBlSavedDma != 0x14000000u) {
        err = kBlHandoff;
        return false;
    }
    err = kBlOk;
    return true;
}

bool blReadDbv(uint32_t &dbv, uint32_t &err)
{
    if (gBlPoisoned) {
        err = kBlBusy;
        return false;
    }
    blWrite(0x1d4u, 1u);
    blWrite(0x1d4u, 0u);
    if (blRead(0x1d4u) >> 16) {
        err = kBlResponse;
        return false;
    }
    if (!blTransfer(0x00370002u, 0xa0060052u, err)) {
        return false;
    }
    const uint32_t count = blRead(0x1d4u) >> 16;
    const uint32_t response = blRead(0x06cu);
    if (count != 4u || (response >> 24) != 0x22u) {
        err = kBlResponse;
        return false;
    }
    const uint32_t level = (response >> 8) & 0xffffu; // O11 inverted DBV: high byte first.
    if (level > 16383u) {
        err = kBlRange;
        return false;
    }
    dbv = level;
    err = kBlOk;
    return true;
}

} // namespace

extern "C" {

void zorn_dpu27_init(void)
{
    if (gDpuTried) {
        return;
    }
    gDpuTried = true;

    unsigned mode = 0;
    PE_parse_boot_argn("dpu-scanout", &mode, sizeof(mode));
    if (mode < 2u) {
        printf("[ZORN27] dpu27: disabled (dpu-scanout=%u)\n", mode);
        return;
    }

    IODeviceMemory *smmuDev = IODeviceMemory::withRange(kAppsSmmuBase, kAppsSmmuSize);
    IOMemoryMap *smmuMap = smmuDev ? smmuDev->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
    OSSafeReleaseNULL(smmuDev);

    IODeviceMemory *mdpDev = IODeviceMemory::withRange(kMdpBase, kMdpSize);
    IOMemoryMap *mdpMap = mdpDev ? mdpDev->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
    OSSafeReleaseNULL(mdpDev);

    auto refuse = [&](uint32_t code, uint32_t detail) {
        OSSafeReleaseNULL(smmuMap);
        OSSafeReleaseNULL(mdpMap);
        __atomic_store_n(&native_ufs_dpu_state, code, __ATOMIC_RELEASE);
        printf("[ZORN27] dpu27: refused state=0x%x detail=0x%x\n", code, detail);
    };

    if (!smmuMap || !mdpMap || !smmuMap->getVirtualAddress() || !mdpMap->getVirtualAddress()) {
        refuse(0xdead0002u, 0u);
        return;
    }

    const uintptr_t smmu = smmuMap->getVirtualAddress();
    const uintptr_t mdp = mdpMap->getVirtualAddress();
    const uint32_t mdpVer = rd32(mdp, 0x0000u);
    if (mdpVer != 0xa0000000u) {
        refuse(0xdead0003u, mdpVer);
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
        !(id2 & (1u << 12))) {
        refuse(0xdead0010u, id1);
        return;
    }

    const uint32_t smr3 = rd32(smmu, 0x800u + kDpuSlot * 4u);
    const uint32_t s2cr3 = rd32(smmu, 0xc00u + kDpuSlot * 4u);
    const uint32_t cbar3 = rd32(smmu, 0x1800u + kDpuBank * 4u);
    if (smr3 != kDpuExpectedSmr || s2cr3 != kDpuBank || !(cbar3 & 1u)) {
        refuse(0xdead0010u, smr3);
        return;
    }

    const uintptr_t cb = smmu + static_cast<size_t>(pages + kDpuBank) * 4096u;
    const uint32_t oldSctlr = rd32(cb, 0x00u);
    const uint32_t oldFsr = rd32(cb, 0x58u);
    if (oldSctlr != 0xe0u || (oldFsr & kDpuFaults)) {
        refuse(0xdead0011u, (oldSctlr << 16) | (oldFsr & 0xffffu));
        return;
    }

    for (unsigned idx = 0; idx < groups; ++idx) {
        if (idx == kDpuSlot) {
            continue;
        }
        const uint32_t smr = rd32(smmu, 0x800u + idx * 4u);
        if (!(smr & (1u << 31))) {
            continue;
        }
        const uint32_t route = rd32(smmu, 0xc00u + idx * 4u);
        const uint32_t compare = ~(smr >> 16) & 0x7fffu;
        if (((route & 0x300ffu) == kDpuBank) ||
            !((smr ^ 0x1c00u) & compare) ||
            !((smr ^ 0x1c02u) & compare)) {
            refuse(0xdead0012u, (idx << 16) | (smr & 0xffffu));
            return;
        }
    }

    IOBufferMemoryDescriptor *tables = IOBufferMemoryDescriptor::inTaskWithOptions(
        kernel_task,
        static_cast<IOOptionBits>(kIODirectionInOut) |
            static_cast<IOOptionBits>(kIOMemoryMapperNone),
        kAllocBytes, 16384u);
    if (!tables || tables->prepare() != kIOReturnSuccess) {
        OSSafeReleaseNULL(tables);
        refuse(0xdead0013u, 0u);
        return;
    }

    uint64_t *l1 = static_cast<uint64_t *>(tables->getBytesNoCopy());
    gDpuTables = tables;
    bool valid = (l1 != nullptr);
    for (unsigned idx = 0; valid && idx < kTablePages; ++idx) {
        if (!dpuPagePa(idx)) {
            valid = false;
        }
    }
    if (!valid) {
        gDpuTables = nullptr;
        tables->complete();
        tables->release();
        refuse(0xdead0014u, 0u);
        return;
    }

    IOLock *lock = IOLockAlloc();
    if (!lock) {
        gDpuTables = nullptr;
        tables->complete();
        tables->release();
        refuse(0xdead0013u, 1u);
        return;
    }

    bzero(l1, kTableBytes);
    const uint64_t rootPa = dpuPagePa(0);
    l1[kDpuWindow >> 30] = dpuPagePa(1) | 3ULL;
    for (unsigned idx = 0; idx < kDpuSlots * kDpuSlotTables; ++idx) {
        l1[512u + ((kDpuWindow >> 21) & 511u) + idx] = dpuPagePa(2u + idx) | 3ULL;
    }

    l1[kSplashStart >> 30] = dpuPagePa(kSplashL2) | 3ULL;
    uint64_t *splashL2 = l1 + static_cast<size_t>(kSplashL2) * 512u;
    for (unsigned blk = 0; blk < kSplashBlocks; ++blk) {
        const unsigned tblIdx = kSplashL2 + 1u + blk;
        splashL2[((kSplashAligned >> 21) & 511u) + blk] = dpuPagePa(tblIdx) | 3ULL;
        for (unsigned pte = 0; pte < 512u; ++pte) {
            const uint64_t phys = static_cast<uint64_t>(kSplashAligned) +
                static_cast<uint64_t>(blk) * kLargeBlock +
                static_cast<uint64_t>(pte) * 4096u;
            if (phys >= kSplashStart && phys < kSplashEnd) {
                l1[static_cast<size_t>(tblIdx) * 512u + pte] = phys | kLeafAttrs;
            }
        }
    }

    cleanRange(l1, kTableBytes);

    // Keep mappings and page tables permanently once register programming begins.
    gDpuSmmuMap = smmuMap;
    gDpuMdpMap = mdpMap;
    gDpuSmmuVa = smmu;
    gDpuCbVa = cb;
    gDpuMdpVa = mdp;
    gDpuL1 = l1;
    gDpuLock = lock;

    wr32(cb, 0x10u, outputSize | (7u << 15));
    wr32(cb, 0x20u, static_cast<uint32_t>(rootPa));
    wr32(cb, 0x24u, static_cast<uint32_t>(rootPa >> 32));
    wr32(cb, 0x30u, 32u | (1u << 23));
    wr32(cb, 0x38u, 0x44u);

    if (rd32(cb, 0x20u) != static_cast<uint32_t>(rootPa) ||
        rd32(cb, 0x24u) != static_cast<uint32_t>(rootPa >> 32) ||
        rd32(cb, 0x30u) != (32u | (1u << 23)) ||
        !tlbFlush(cb)) {
        __atomic_store_n(&native_ufs_dpu_state, 0xdead0015u, __ATOMIC_RELEASE);
        printf("[ZORN27] dpu27: refused state=0xdead0015\n");
        return;
    }

    wr32(cb, 0x00u, 0x61u);
    __asm__ volatile("dsb sy\n\tisb" ::: "memory");
    const uint32_t newSctlr = rd32(cb, 0x00u);
    const uint32_t fsr = rd32(cb, 0x58u);
    if ((newSctlr & 0x61u) != 0x61u || (fsr & kDpuFaults)) {
        __atomic_store_n(&native_ufs_dpu_state, 0xdead0016u, __ATOMIC_RELEASE);
        printf("[ZORN27] dpu27: refused state=0xdead0016 sctlr=0x%x fsr=0x%x\n", newSctlr, fsr);
        return;
    }

    const uint32_t state = 0x80000000u | kDpuBank;
    __atomic_store_n(&gDpuActive, true, __ATOMIC_RELEASE);
    __atomic_store_n(&native_ufs_dpu_state, state, __ATOMIC_RELEASE);
    printf("[ZORN27] dpu27: active state=0x%x bank=%u slots=%u ttbr0=0x%llx\n",
           state, kDpuBank, kDpuSlots, static_cast<unsigned long long>(rootPa));
    zornDpuSetLiveCadence();
}

uint32_t native_ufs_dpu_map(unsigned slot, const uint64_t *pages, unsigned count)
{
    if (!__atomic_load_n(&gDpuActive, __ATOMIC_ACQUIRE) || !gDpuL1 || !gDpuLock ||
        slot >= kDpuSlots || !pages || !count || count > kDpuSlotPages) {
        return 0;
    }
    IOLockLock(gDpuLock);
    if (!__atomic_load_n(&gDpuActive, __ATOMIC_ACQUIRE)) {
        IOLockUnlock(gDpuLock);
        return 0;
    }
    const uint32_t fsr = rd32(gDpuCbVa, 0x58u);
    if (fsr & kDpuFaults) {
        printf("[ZORN27] dpu27: smmu fault fsr=0x%x\n", fsr);
        __atomic_store_n(&gDpuActive, false, __ATOMIC_RELEASE);
        __atomic_store_n(&native_ufs_dpu_state, 0xdead0300u, __ATOMIC_RELEASE);
        IOLockUnlock(gDpuLock);
        return 0;
    }
    uint64_t *l3 = gDpuL1 + static_cast<size_t>(2u + slot * kDpuSlotTables) * 512u;
    for (unsigned idx = 0; idx < count; ++idx) {
        const uint64_t pa = pages[idx];
        if (!pa || (pa & 4095ULL) || pa >= (1ULL << 36)) {
            IOLockUnlock(gDpuLock);
            return 0;
        }
        l3[idx] = pa | kLeafAttrs;
    }
    for (unsigned idx = count; idx < kDpuSlotPages; ++idx) {
        l3[idx] = 0ULL;
    }
    cleanRange(l3, static_cast<size_t>(kDpuSlotTables) * 4096u);
    if (!tlbFlush(gDpuCbVa)) {
        __atomic_store_n(&gDpuActive, false, __ATOMIC_RELEASE);
        __atomic_store_n(&native_ufs_dpu_state, 0xdead0200u, __ATOMIC_RELEASE);
        IOLockUnlock(gDpuLock);
        return 0;
    }
    IOLockUnlock(gDpuLock);
    return kDpuWindow + slot * kDpuSlotBytes;
}

void zorn_bl27_init(void)
{
    if (gBlTried) {
        return;
    }
    gBlTried = true;

    unsigned enabled = 0;
    PE_parse_boot_argn("zorn-bl", &enabled, sizeof(enabled));
    if (enabled != 1u) {
        printf("[ZORN27] bl27: disabled\n");
        return;
    }

    uint64_t freq = 0;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(freq));
    if (!freq || freq > 1000000000ULL) {
        __atomic_store_n(&zorn_bl27_stats[0], 0xdead0001u, __ATOMIC_RELEASE);
        printf("[ZORN27] bl27: invalid cntfrq=0x%llx\n", static_cast<unsigned long long>(freq));
        return;
    }

    IODeviceMemory *mem = IODeviceMemory::withRange(kDsi0Base, kDsi0Size);
    IOMemoryMap *map = mem ? mem->map(kIOMapInhibitCache) : nullptr;
    OSSafeReleaseNULL(mem);
    if (!map || !map->getVirtualAddress() || map->getPhysicalAddress() != kDsi0Base ||
        map->getLength() < kDsi0Size) {
        OSSafeReleaseNULL(map);
        __atomic_store_n(&zorn_bl27_stats[0], 0xdead0002u, __ATOMIC_RELEASE);
        printf("[ZORN27] bl27: map failed\n");
        return;
    }

    IOLock *lock = IOLockAlloc();
    if (!lock) {
        OSSafeReleaseNULL(map);
        __atomic_store_n(&zorn_bl27_stats[0], 0xdead0003u, __ATOMIC_RELEASE);
        printf("[ZORN27] bl27: lock alloc failed\n");
        return;
    }

    gBlMap = map;
    gBlRegs = reinterpret_cast<volatile uint32_t *>(map->getVirtualAddress());
    gBlFreq = freq;
    gBlLock = lock;

    uint32_t err = kBlOk;
    if (!blQualify(err)) {
        __atomic_store_n(&zorn_bl27_stats[0], 0xdead0100u | err, __ATOMIC_RELEASE);
        printf("[ZORN27] bl27: qualify failed err=%u ver=0x%x ctrl=0x%x trig=0x%x lanes=0x%x dma=0x%x tpg=0x%x sec=0x%x split=0x%x\n",
               err, blRead(0x000u), blRead(0x004u), blRead(0x084u), blRead(0x0a8u),
               blRead(0x03cu), blRead(0x15cu), blRead(0x2ccu), blRead(0x330u));
        return;
    }

    uint32_t bootDbv = 0;
    if (!blReadDbv(bootDbv, err)) {
        __atomic_store_n(&zorn_bl27_stats[0], 0xdead0200u | err, __ATOMIC_RELEASE);
        printf("[ZORN27] bl27: read boot dbv failed err=%u\n", err);
        return;
    }

    gBlLastDbv = bootDbv;
    __atomic_store_n(&zorn_bl27_stats[1], bootDbv, __ATOMIC_RELEASE);
    __atomic_store_n(&zorn_bl27_stats[0], 1u, __ATOMIC_RELEASE);
    __atomic_store_n(&gBlReady, true, __ATOMIC_RELEASE);
    printf("[ZORN27] bl27: ready boot_dbv=%u\n", bootDbv);
}

IOReturn qcom_dsi_backlight_set_level(int32_t level_q16)
{
    if (!__atomic_load_n(&gBlReady, __ATOMIC_ACQUIRE) || !gBlLock) {
        return kIOReturnUnsupported;
    }
    uint32_t clamped = 0u;
    if (level_q16 >= 0x10000) {
        clamped = 0x10000u;
    } else if (level_q16 > 0) {
        clamped = static_cast<uint32_t>(level_q16);
    }
    const uint32_t target = kBlDbvMin + static_cast<uint32_t>(
        (static_cast<uint64_t>(clamped) * (kBlDbvMax - kBlDbvMin) + 0x8000ULL) >> 16);

    IOLockLock(gBlLock);
    if (gBlPoisoned) {
        IOLockUnlock(gBlLock);
        return kIOReturnError;
    }
    if (target == gBlLastDbv) {
        IOLockUnlock(gBlLock);
        return kIOReturnSuccess;
    }
    const uint32_t payload = 0xff000051u | ((target >> 8) << 8) | ((target & 0xffu) << 16);
    uint32_t err = kBlOk;
    const bool ok = blTransfer(0xc0390003u, payload, err);
    if (ok) {
        gBlLastDbv = target;
        __atomic_store_n(&zorn_bl27_stats[1], target, __ATOMIC_RELEASE);
        const uint32_t writes = __atomic_add_fetch(&zorn_bl27_stats[2], 1u, __ATOMIC_RELAXED);
        if (writes <= 12u) {
            printf("[ZORN27] bl27: set q16=0x%x dbv=%u err=0\n",
                   static_cast<unsigned>(level_q16), target);
        }
    } else {
        __atomic_add_fetch(&zorn_bl27_stats[3], 1u, __ATOMIC_RELAXED);
        __atomic_store_n(&zorn_bl27_stats[0], 0xdead0000u | err, __ATOMIC_RELEASE);
        printf("[ZORN27] bl27: set q16=0x%x dbv=%u err=%u\n",
               static_cast<unsigned>(level_q16), target, err);
    }
    IOLockUnlock(gBlLock);
    return ok ? kIOReturnSuccess : kIOReturnIOError;
}

} // extern "C"
