// SPDX-License-Identifier: BSD-2-Clause-Patent
// Redmi K80 (zorn, SM8650-AB) WCN7850 ("Kiwi", 17cb:1107) PCIe0 bring-up,
// runtime firmware cache, org.unixnu.wifi.control kernel control socket, and
// Ath12kWifi + WifiNet.cpp driver harness for official iOS 27 (24A446 / v57ap).
#include "BootResetCore.h"
#include "ZornWcnPower.h"
#include "SmmuTakeover.h"
#include "WifiFirmware.h"
#include "ZornWifiPciePhy26.h"
#include "nw_abi.h"
#include "nw_control_endpoint.h"
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <kern/clock.h>
#include <kern/locks.h>
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSMetaClass.h>
#include <mach/kmod.h>
#include <pexpert/pexpert.h>
#include <stdarg.h>
#include <string.h>
#include <sys/errno.h>
#include <sys/kern_control.h>
#include <sys/kpi_mbuf.h>

extern "C" {
extern kmod_info_t g_kernel_kmod_info;
extern volatile int native_gpu_addon_stage __attribute__((weak_import));
void _disable_preemption(void);
void _enable_preemption(void);
void fuxi_network_stack_probe(void);
void native_wifi_net_static_init(void) __asm__("__GLOBAL__sub_I_WifiNet.cpp");
void sheng_wifi_net_start(const uint8_t mac[6]);
int armcpu_spi_attach(unsigned int intid, int edge, void (*fn)(void *), void *ctx,
                      void *reserved0, void *reserved1) __attribute__((weak_import));

// Exported telemetry for ZornCdcConsole27 heartbeat:
// [0]=stage (1=scheduled, 10=WLAN_EN, 11=GDSCs, 12=clocks, 13=PARF, 14=PHY+RP,
//            15=PERST#, 16=LinkUp L0, 17=EP ID, 18=BAR0, 19=arena+SMMU,
//            20=nw_wifi_start OK, 21=en0 up, 22=BSS seen; negative=error)
// [1]=EP vendor/device ID, [2]=ath12k stage, [3]=BSS count,
// [4]=STA state, [5]=control connections, [6]=last error,
// [7]=(smmu_bank << 16) | smmu_slot
volatile uint32_t zorn_wifi27_stats[8] = {0};
}

namespace zorn_wifi27 {

struct Window {
    IOMemoryMap *map;
    volatile uint32_t *va;
};

static bool mapWindow(Window &w, uint64_t base, uint64_t size) {
    IODeviceMemory *mem = IODeviceMemory::withRange(base, size);
    w.map = mem ? mem->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
    if (mem) mem->release();
    w.va = w.map ? reinterpret_cast<volatile uint32_t *>(w.map->getVirtualAddress()) : nullptr;
    return w.va != nullptr;
}

static void release(Window &w) {
    if (w.map) w.map->release();
    w = {};
}

// K80 SM8650 PCIe0 hardware map (verified from live K80 DT + zorn-kernel).
constexpr uint64_t kGcc         = 0x00100000ull;
constexpr uint64_t kTlmm        = 0x0f100000ull;
constexpr uint64_t kParf        = 0x01c00000ull;
constexpr uint64_t kPhy         = 0x01c06000ull;
constexpr uint64_t kTcsrClkref  = 0x01ff1000ull;
constexpr uint64_t kDbi         = 0x60000000ull;
constexpr uint64_t kAtu         = 0x60001000ull;
constexpr uint64_t kConfig      = 0x60100000ull;
constexpr uint64_t kMemBase     = 0x60300000ull;
constexpr uint64_t kMemSize     = 0x03d00000ull;

constexpr uint32_t kVote8       = 0x52008u;
constexpr uint32_t kVote0       = 0x52000u;
constexpr uint32_t kCollapse    = 0x5214cu;
constexpr uint32_t kGdsc        = 0x6b004u;
constexpr uint32_t kPhyGdsc     = 0x6c000u;
constexpr uint32_t kPcieBcr     = 0x6b000u;
constexpr uint32_t kPhyBcr      = 0x6c01cu;
constexpr uint32_t kPipeMux     = 0x6b070u;
constexpr uint32_t kAuxRcg      = 0x6b074u;
constexpr uint32_t kRchngRcg    = 0x6b058u;
constexpr uint32_t kVote8Bits   = 0x7fu;
constexpr uint32_t kVote0Bits   = (1u << 12) | (1u << 19) | (1u << 22);
static constexpr uint32_t kBranches[10] = {
    0x6b020u, 0x6b02cu, 0x6b038u, 0x6b03cu, 0x6b048u,
    0x6b01cu, 0x10058u, 0x10064u, 0x10074u, 0x6b054u,
};

constexpr unsigned kWlanEn      = 16u;
constexpr unsigned kPerst       = 94u;
constexpr unsigned kClkReq      = 95u;

constexpr uint32_t kParfSysCtrl       = 0x0000u;
constexpr uint32_t kParfPmCtrl        = 0x0020u;
constexpr uint32_t kParfPhyCtrl       = 0x0040u;
constexpr uint32_t kParfMhiClockReset = 0x0174u;
constexpr uint32_t kParfAxiHalt       = 0x01a8u;
constexpr uint32_t kParfLtssm         = 0x01b0u;
constexpr uint32_t kParfDbiBase       = 0x0350u;
constexpr uint32_t kParfDbiBaseHi     = 0x0354u;
constexpr uint32_t kParfSlvSpace      = 0x0358u;
constexpr uint32_t kParfAtuBase       = 0x0634u;
constexpr uint32_t kParfAtuBaseHi     = 0x0638u;
constexpr uint32_t kParfDeviceType    = 0x1000u;
constexpr uint32_t kSlvSpaceBytes     = 0x80000000u;
constexpr uint32_t kCommand           = 0x0004u;
constexpr uint32_t kBusNumbers        = 0x0018u;
constexpr uint32_t kPortDebug0        = 0x0728u;
constexpr uint32_t kPortDebug1        = 0x072cu;

static constexpr uint64_t kAppsSmmu       = 0x15000000ull;
static constexpr uint64_t kAppsSmmuSize   = 0xd0000ull;
static constexpr uint64_t kWifiIovaBase   = 0xa0000000ull;
static constexpr uint32_t kWifiArenaBytes = 64u << 20;
static constexpr unsigned kArenaBlocks    = 16384u;

constexpr uint32_t kMsiAddrLo  = 0x820u;
constexpr uint32_t kMsiAddrHi  = 0x824u;
constexpr uint32_t kMsiEnable0 = 0x828u;
constexpr uint32_t kMsiMask0   = 0x82cu;
constexpr uint32_t kMsiStatus0 = 0x830u;
constexpr uint32_t kMsiSpi     = 141u;

struct Arena {
    struct Block { uint32_t off, size; bool used; };
    IOBufferMemoryDescriptor *desc;
    IOBufferMemoryDescriptor *ptDesc;
    uint8_t *va;
    uint64_t iova;
    uint32_t bytes;
    uint64_t l1Pa;
    uint64_t page0Pa;
    Block *blocks;
    unsigned count;
};

static Arena gArena{};
static volatile uint32_t *gCfgVa = nullptr;
static volatile uint32_t *gBarVa = nullptr;
static uint32_t gPcieCap = 0, gMsiCap = 0;
static unsigned gSmmuSlot = 0, gSmmuBank = 0, gSmmuCb = 0;
static volatile uint32_t gWifiWake = 0;
static volatile uint32_t gMsiPending = 0;
static volatile uint32_t gMsiCount = 0;
static volatile uint32_t gMsiBits = 0;
static bool gMsiAttached = false;
static Window gMsiDbi{};
static uint32_t gLogCount = 0;

struct FwCacheEntry {
    char name[32];
    uint8_t *data;
    size_t size;
    bool attempted;
    int err;
};
static FwCacheEntry gFwCache[8]{};
static IOLock *gFwLock = nullptr;

static bool containsSub(const char *s, const char *sub) {
    if (!s || !sub) return false;
    for (; *s; ++s) {
        const char *a = s, *b = sub;
        while (*a && *b && *a == *b) { ++a; ++b; }
        if (!*b) return true;
    }
    return false;
}

static void wifiLog(int level, const char *line) {
    if (!line || !*line) return;
    if (!strncmp(line, "qrtr: data from", 15)) return;
    if (level <= 6 || (level == 7 && nw_wifi_stats.stage < 4u)) {
        static char lastLine[160];
        if (strcmp(lastLine, line) == 0 && level >= 6) return;
        strlcpy(lastLine, line, sizeof(lastLine));
        if (++gLogCount <= 400u || level <= 4 ||
            containsSub(line, "SCAN") || containsSub(line, "wifi:") ||
            containsSub(line, "wifi-net") || containsSub(line, "en0") ||
            containsSub(line, "board-2") || containsSub(line, "qmi") ||
            containsSub(line, "wmi") || containsSub(line, "supplicant") ||
            containsSub(line, "control")) {
            printf("[ZORN27] wifi: %.150s\n", line);
        }
    }
}

static void wifiLogf(int level, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void wifiLogf(int level, const char *fmt, ...) {
    char line[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    wifiLog(level, line);
}

static void cacheCleanRange(const void *ptr, size_t len) {
    const uintptr_t start = reinterpret_cast<uintptr_t>(ptr) & ~uintptr_t(63u);
    const uintptr_t end = reinterpret_cast<uintptr_t>(ptr) + len;
    for (uintptr_t p = start; p < end; p += 64u) {
        __asm__ volatile("dc civac, %0" :: "r"(p) : "memory");
    }
    __asm__ volatile("dsb sy" ::: "memory");
}

static void setPin(volatile uint32_t *tlmm, unsigned pin, uint32_t config, int level) {
    if (level >= 0) tlmm[(pin * 0x1000u + 4u) / 4] = level ? 2u : 0u;
    tlmm[(pin * 0x1000u) / 4] = config;
    if (level >= 0) tlmm[(pin * 0x1000u + 4u) / 4] = level ? 2u : 0u;
}

static bool waitClear(volatile uint32_t *reg, uint32_t mask, unsigned tries) {
    for (unsigned i = 0; i < tries && (*reg & mask); ++i) IODelay(100);
    return !(*reg & mask);
}

static void pulseReset(volatile uint32_t *gcc, uint32_t bcr) {
    gcc[bcr / 4] |= 1u;
    IODelay(1000);
    gcc[bcr / 4] &= ~1u;
    IODelay(1000);
}

static uint64_t pNow() {
    uint64_t ns = 0;
    absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
    return ns / 1000000ull;
}
static uint64_t pNowNs() {
    uint64_t ns = 0;
    absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
    return ns;
}
static uint64_t pBootNs() {
    uint64_t ns = 0;
    absolutetime_to_nanoseconds(mach_continuous_time(), &ns);
    return ns;
}
static void pSleep(unsigned int ms) { IOSleep(ms ? ms : 1u); }
static void pPoll() {
    nw_wifi_poll();
}
static void pHalt() {
    wifiLog(3, "HALT called");
    for (;;) IOSleep(1000);
}
static void *hAlloc(size_t n) {
    const size_t total = n + 16u;
    uint8_t *p = static_cast<uint8_t *>(IOMallocData(total));
    if (!p) return nullptr;
    bzero(p, total);
    *reinterpret_cast<size_t *>(p) = total;
    return p + 16u;
}
static void hFree(void *q) {
    if (!q) return;
    uint8_t *p = static_cast<uint8_t *>(q) - 16u;
    IOFreeData(p, *reinterpret_cast<size_t *>(p));
}

static bool arenaInit() {
    IOBufferMemoryDescriptor *d = IOBufferMemoryDescriptor::inTaskWithOptions(
        kernel_task, IOOptionBits(kIODirectionInOut) | IOOptionBits(kIOMemoryMapperNone),
        kWifiArenaBytes, 4096u);
    if (!d) { wifiLog(3, "arena 64M alloc failed"); return false; }
    uint8_t *va = static_cast<uint8_t *>(d->getBytesNoCopy());
    if (!va) { d->release(); wifiLog(3, "arena va failed"); return false; }
    bzero(va, kWifiArenaBytes);
    cacheCleanRange(va, kWifiArenaBytes);

    constexpr uint32_t kL3Count = kWifiArenaBytes >> 21;
    constexpr uint32_t kPtBytes = (2u + kL3Count) * 4096u;
    IOBufferMemoryDescriptor *pt = IOBufferMemoryDescriptor::inTaskWithOptions(
        kernel_task,
        IOOptionBits(kIODirectionInOut) | IOOptionBits(kIOMemoryPhysicallyContiguous) |
        IOOptionBits(kIOMemoryMapperNone),
        kPtBytes, 4096u);
    if (!pt) { d->release(); wifiLog(3, "pt alloc failed"); return false; }
    IOByteCount ptContig = 0;
    const uint64_t ptPa = pt->getPhysicalSegment(0, &ptContig, kIOMemoryMapperNone);
    uint8_t *ptVa = static_cast<uint8_t *>(pt->getBytesNoCopy());
    if (!ptPa || ptContig < kPtBytes || !ptVa) {
        pt->release(); d->release(); wifiLog(3, "pt phys failed"); return false;
    }

    gArena.blocks = static_cast<Arena::Block *>(IOMallocData(kArenaBlocks * sizeof(Arena::Block)));
    if (!gArena.blocks) { pt->release(); d->release(); return false; }
    bzero(ptVa, kPtBytes);

    uint64_t *l1 = reinterpret_cast<uint64_t *>(ptVa);
    uint64_t *l2 = reinterpret_cast<uint64_t *>(ptVa + 4096u);
    const uint64_t l2Pa = ptPa + 4096u;
    l1[(kWifiIovaBase >> 30) & 0x1ffu] = l2Pa | 0x3ull;
    constexpr uint64_t kLeafFlags = 0x0060000000000747ull;
    uint64_t firstPagePa = 0;
    for (uint32_t m = 0; m < kL3Count; ++m) {
        uint64_t *l3 = reinterpret_cast<uint64_t *>(ptVa + (2u + m) * 4096u);
        const uint64_t l3Pa = ptPa + (uint64_t)(2u + m) * 4096ull;
        l2[((kWifiIovaBase >> 21) & 0x1ffu) + m] = l3Pa | 0x3ull;
        for (uint32_t k = 0; k < 512u; ++k) {
            const uint64_t off = ((uint64_t)m * 512ull + k) * 4096ull;
            IOByteCount segLen = 0;
            const uint64_t pagePa = d->getPhysicalSegment(off, &segLen, kIOMemoryMapperNone);
            if (!pagePa || (pagePa & 0xfffu)) {
                IOFreeData(gArena.blocks, kArenaBlocks * sizeof(Arena::Block));
                gArena.blocks = nullptr;
                pt->release(); d->release();
                wifiLog(3, "arena page phys failed");
                return false;
            }
            if (m == 0 && k == 0) firstPagePa = pagePa;
            l3[k] = (pagePa & 0x0000fffffffff000ull) | kLeafFlags;
        }
    }
    cacheCleanRange(ptVa, kPtBytes);

    gArena.desc = d;
    gArena.ptDesc = pt;
    gArena.va = va;
    gArena.iova = kWifiIovaBase;
    gArena.bytes = kWifiArenaBytes;
    gArena.l1Pa = ptPa;
    gArena.page0Pa = firstPagePa;
    gArena.blocks[0] = { 4096u, kWifiArenaBytes - 4096u, false };
    gArena.count = 1u;
    wifiLogf(6, "arena coh ok iova=%08llx l1=%llx p0=%llx bytes=%uM",
             (unsigned long long)gArena.iova, (unsigned long long)ptPa,
             (unsigned long long)firstPagePa, kWifiArenaBytes >> 20);
    return true;
}

static void *pDmaAlloc(size_t n, uint64_t *bus) {
    n = (n + 63u) & ~size_t(63u);
    if (n >= 4096u) n = (n + 4095u) & ~size_t(4095u);
    uint64_t align = 64u;
    if (n >= 4096u) {
        align = 4096u;
        while (align < n) align <<= 1;
    }
    for (unsigned i = 0; i < gArena.count; ++i) {
        Arena::Block &b = gArena.blocks[i];
        if (b.used) continue;
        const uint64_t alignedIova = (gArena.iova + b.off + align - 1u) & ~(align - 1u);
        const uint32_t start = (uint32_t)(alignedIova - gArena.iova);
        const uint32_t pad = start - b.off;
        if (b.size < pad + n) continue;
        const bool tail = b.size > pad + n;
        const unsigned extra = (pad ? 1u : 0u) + (tail ? 1u : 0u);
        if (gArena.count + extra > kArenaBlocks) continue;
        const Arena::Block whole = b;
        memmove(&gArena.blocks[i + extra], &gArena.blocks[i], (gArena.count - i) * sizeof(Arena::Block));
        gArena.count += extra;
        unsigned at = i;
        if (pad) { gArena.blocks[at] = { whole.off, pad, false }; ++at; }
        gArena.blocks[at] = { start, (uint32_t)n, true };
        if (tail) gArena.blocks[at + 1] = { start + (uint32_t)n, whole.size - pad - (uint32_t)n, false };
        uint8_t *p = gArena.va + start;
        bzero(p, n);
        cacheCleanRange(p, n);
        if (bus) *bus = gArena.iova + start;
        return p;
    }
    wifiLogf(3, "dma full want=%zu blocks=%u", n, gArena.count);
    return nullptr;
}

static void pDmaFree(size_t, void *p, uint64_t) {
    if (!p || (uint8_t *)p < gArena.va || (uint8_t *)p >= gArena.va + gArena.bytes) return;
    const uint32_t off = (uint32_t)((uint8_t *)p - gArena.va);
    for (unsigned i = 0; i < gArena.count; ++i) {
        if (gArena.blocks[i].off != off || !gArena.blocks[i].used) continue;
        gArena.blocks[i].used = false;
        if (i + 1u < gArena.count && !gArena.blocks[i + 1u].used) {
            gArena.blocks[i].size += gArena.blocks[i + 1u].size;
            memmove(&gArena.blocks[i + 1u], &gArena.blocks[i + 2u], (gArena.count - i - 2u) * sizeof(Arena::Block));
            --gArena.count;
        }
        if (i > 0 && !gArena.blocks[i - 1u].used) {
            gArena.blocks[i - 1u].size += gArena.blocks[i].size;
            memmove(&gArena.blocks[i], &gArena.blocks[i + 1u], (gArena.count - i - 1u) * sizeof(Arena::Block));
            --gArena.count;
        }
        return;
    }
}

static uint64_t pDmaMap(void *p, size_t n, int) {
    if ((uint8_t *)p < gArena.va || (uint8_t *)p >= gArena.va + gArena.bytes) return 0;
    if (n > (size_t)(gArena.va + gArena.bytes - (uint8_t *)p)) return 0;
    if (n) cacheCleanRange(p, n);
    return gArena.iova + (uint64_t)((uint8_t *)p - gArena.va);
}

static void pDmaSync(uint64_t bus, size_t n, int) {
    if (bus >= gArena.iova && bus < gArena.iova + gArena.bytes && n) {
        const size_t avail = (size_t)(gArena.iova + gArena.bytes - bus);
        cacheCleanRange(gArena.va + (bus - gArena.iova), n < avail ? n : avail);
    } else {
        __asm__ volatile("dsb sy" ::: "memory");
    }
}

static int fwReadCached(const char *base, const uint8_t **data, size_t *size) {
    if (!base || !data || !size) return -1;
    *data = nullptr;
    *size = 0;
    if (!gFwLock) gFwLock = IOLockAlloc();
    if (gFwLock) IOLockLock(gFwLock);
    for (auto &e : gFwCache) {
        if (e.name[0] && strcmp(e.name, base) == 0) {
            if (!e.err && e.data) { *data = e.data; *size = e.size; }
            int rc = e.err;
            if (gFwLock) IOLockUnlock(gFwLock);
            return rc;
        }
    }
    int slot = -1;
    for (int i = 0; i < 8; ++i) {
        if (!gFwCache[i].name[0]) { slot = i; break; }
    }
    if (slot < 0) {
        if (gFwLock) IOLockUnlock(gFwLock);
        return ENOMEM;
    }
    strlcpy(gFwCache[slot].name, base, sizeof(gFwCache[slot].name));
    uint8_t *buf = nullptr;
    size_t len = 0;
    int err = sheng_wifi_firmware_read(base, &buf, &len);
    gFwCache[slot].data = buf;
    gFwCache[slot].size = len;
    gFwCache[slot].attempted = true;
    gFwCache[slot].err = err;
    if (!err && buf) { *data = buf; *size = len; }
    if (gFwLock) IOLockUnlock(gFwLock);
    if (!err) wifiLogf(6, "fw loaded %s (%zu B)", base, len);
    else if (strcmp(base, "join.txt") != 0 && strcmp(base, "amss2.bin") != 0)
        wifiLogf(4, "fw miss %s err=%d", base, err);
    return err;
}

static void boardMac(uint8_t m[6]) {
    uint64_t seed = 0;
    if (IORegistryEntry *chosen = IORegistryEntry::fromPath("/chosen", gIODTPlane)) {
        if (OSData *id = OSDynamicCast(OSData, chosen->getProperty("unique-chip-id"))) {
            if (id->getLength() >= sizeof(seed)) {
                memcpy(&seed, id->getBytesNoCopy(), sizeof(seed));
            }
        }
        chosen->release();
    }
    if (!seed) {
        static const uint8_t kFallback[6] = { 0x02, 0x80, 0x78, 0x50, 0x11, 0x07 };
        memcpy(m, kFallback, 6);
        return;
    }
    uint64_t h = 0xcbf29ce484222325ull;
    for (unsigned i = 0; i < 8u; ++i) {
        h = (h ^ ((seed >> (8u * i)) & 0xffu)) * 0x100000001b3ull;
    }
    for (unsigned i = 0; i < 6u; ++i) {
        m[i] = static_cast<uint8_t>(h >> (8u * i));
    }
    m[0] = static_cast<uint8_t>((m[0] & 0xfeu) | 0x02u);
}

static void publishMac() {
    uint8_t m[6];
    boardMac(m);
    if (IORegistryEntry *chosen = IORegistryEntry::fromPath("/chosen", gIODTPlane)) {
        if (!chosen->getProperty("mac-address-wifi0")) {
            chosen->setProperty("mac-address-wifi0", m, sizeof(m));
        }
        chosen->release();
    }
    if (IORegistryEntry *wlan = IORegistryEntry::fromPath("/arm-io/wlan", gIODTPlane)) {
        if (!wlan->getProperty("local-mac-address")) {
            wlan->setProperty("local-mac-address", m, sizeof(m));
        }
        wlan->release();
    }
}

static int pFwGet(const char *path, const uint8_t **data, size_t *size) {
    if (!path || !data || !size) return -1;
    const char *base = path;
    for (const char *c = path; *c; ++c) if (*c == '/') base = c + 1;
    if (!strcmp(base, "wlan_mac.bin")) {
        static char kMacBuf[32];
        uint8_t m[6];
        boardMac(m);
        if (IORegistryEntry *chosen = IORegistryEntry::fromPath("/chosen", gIODTPlane)) {
            if (OSData *md = OSDynamicCast(OSData, chosen->getProperty("mac-address-wifi0"))) {
                if (md->getLength() == 6) {
                    memcpy(m, md->getBytesNoCopy(), 6);
                }
            }
            chosen->release();
        }
        snprintf(kMacBuf, sizeof(kMacBuf), "address=%02x%02x%02x%02x%02x%02x\n",
                 m[0], m[1], m[2], m[3], m[4], m[5]);
        *data = reinterpret_cast<const uint8_t *>(kMacBuf);
        *size = strlen(kMacBuf);
        return 0;
    }
    return fwReadCached(base, data, size) == 0 ? 0 : -1;
}

static bool findCaps() {
    uint8_t cap = (uint8_t)(gCfgVa[0x34 / 4] & 0xffu);
    for (unsigned guard = 0; cap >= 0x40u && guard < 48u; ++guard) {
        const uint32_t w = gCfgVa[cap / 4];
        if ((uint8_t)w == 0x10u) gPcieCap = cap;
        if ((uint8_t)w == 0x05u) gMsiCap = cap;
        cap = (uint8_t)(w >> 8);
    }
    return gPcieCap != 0 && gMsiCap != 0;
}

static int pCfgRead(int off, int size, uint32_t *v) {
    uint32_t o = (uint32_t)off;
    if (o & 0x80000000u) o = gPcieCap + (o & 0x7fffffffu);
    const uint32_t w = gCfgVa[(o & ~3u) / 4];
    *v = size == 4 ? w : size == 2 ? ((w >> ((o & 2u) * 8u)) & 0xffffu) : ((w >> ((o & 3u) * 8u)) & 0xffu);
    return 0;
}

static int pCfgWrite(int off, int size, uint32_t v) {
    uint32_t o = (uint32_t)off;
    if (o & 0x80000000u) o = gPcieCap + (o & 0x7fffffffu);
    if (size == 4) { gCfgVa[o / 4] = v; __asm__ volatile("dsb sy" ::: "memory"); return 0; }
    const unsigned shift = (size == 2 ? (o & 2u) : (o & 3u)) * 8u;
    const uint32_t mask = (size == 2 ? 0xffffu : 0xffu) << shift;
    gCfgVa[(o & ~3u) / 4] = (gCfgVa[(o & ~3u) / 4] & ~mask) | ((v << shift) & mask);
    __asm__ volatile("dsb sy" ::: "memory");
    return 0;
}

static int pMsiTarget(uint32_t *lo, uint32_t *hi, uint32_t *data) {
    *lo = (uint32_t)gArena.iova;
    *hi = (uint32_t)(gArena.iova >> 32);
    *data = 0;
    return 0;
}

static void dumpSmmuFault(const char *tag) {
    Window smmu{};
    if (!mapWindow(smmu, kAppsSmmu, kAppsSmmuSize)) return;
    auto rd = [&](unsigned off) -> uint32_t { return smmu.va[off / 4]; };
    auto rd64 = [&](unsigned off) -> uint64_t {
        return *reinterpret_cast<volatile uint64_t *>(reinterpret_cast<uintptr_t>(smmu.va) + off);
    };
    const uint32_t gfsr = rd(0x48u), cbfsr = rd(gSmmuCb + 0x58u);
    const uint64_t gfar = rd64(0x40u), cbfar = rd64(gSmmuCb + 0x60u);
    release(smmu);
    wifiLogf(4, "smmu[%s] gfsr=%x gfar=%llx cbfsr=%x cbfar=%llx",
             tag, gfsr, (unsigned long long)gfar, cbfsr, (unsigned long long)cbfar);
}

static bool setupSmmu1401() {
    Window smmu{};
    if (!mapWindow(smmu, kAppsSmmu, kAppsSmmuSize)) {
        wifiLog(3, "smmu map failed");
        return false;
    }
    auto rd = [&](unsigned off) -> uint32_t { return smmu.va[off / 4]; };
    auto wr = [&](unsigned off, uint32_t val) {
        smmu.va[off / 4] = val;
        __asm__ volatile("dsb sy" ::: "memory");
    };
    auto rd64 = [&](unsigned off) -> uint64_t {
        return *reinterpret_cast<volatile uint64_t *>(reinterpret_cast<uintptr_t>(smmu.va) + off);
    };
    auto wr64 = [&](unsigned off, uint64_t val) {
        *reinterpret_cast<volatile uint64_t *>(reinterpret_cast<uintptr_t>(smmu.va) + off) = val;
        __asm__ volatile("dsb sy" ::: "memory");
    };
    UfsSmmuPlan plan = planUfsSmmu(0x1401u, gArena.iova, gArena.bytes, rd);
    if (plan.error) {
        wifiLogf(3, "smmu plan fail: %s slot=%u bank=%u", plan.error, plan.slot, plan.bank);
        release(smmu);
        return false;
    }
    const unsigned cb = (plan.pages + plan.bank) * 4096u;
    gSmmuSlot = plan.slot; gSmmuBank = plan.bank; gSmmuCb = cb;
    zorn_wifi27_stats[7] = (gSmmuBank << 16) | (gSmmuSlot & 0xffffu);
    const uint32_t oas = (rd(0x28u) >> 4) & 7u;
    wr(cb + 0x00u, 0u);
    wr(0x1800u + 4u * plan.bank, 1u);
    wr(0x1000u + 4u * plan.bank, 0x0001f300u);
    wr(cb + 0x10u, oas | (1u << 4) | (7u << 15));
    wr(cb + 0x30u, 28u | (1u << 8) | (1u << 10) | (3u << 12) | (1u << 23) | (1u << 31));
    wr64(cb + 0x20u, gArena.l1Pa);
    wr64(cb + 0x28u, 0ull);
    wr(cb + 0x38u, 0x0000ff44u);
    wr(cb + 0x3cu, 0u);
    wr(cb + 0x58u, 0xffffffffu);
    wr(cb + 0x618u, 0u);
    wr(cb + 0x7f0u, 0u);
    for (unsigned t = 0; t < 1000u && (rd(cb + 0x7f4u) & 1u); ++t) IODelay(1);
    wr(cb + 0x00u, 0x127u);
    wr(0xc00u + 4u * plan.slot, plan.bank);
    wr(0x800u + 4u * plan.slot, 0x80000000u | 0x1401u);

    wr64(cb + 0x800u, gArena.iova);
    for (unsigned t = 0; t < 1000u && (rd(cb + 0x8f0u) & 1u); ++t) IODelay(1);
    const uint64_t par = rd64(cb + 0x50u);
    const uint32_t sctlrRb = rd(cb + 0x00u);
    const uint32_t fsr = rd(cb + 0x58u);
    release(smmu);
    wifiLogf(6, "smmu s1 slot=%u bank=%u sctlr=%x par=%llx exp=%llx fsr=%x",
             plan.slot, plan.bank, sctlrRb, (unsigned long long)par, (unsigned long long)gArena.page0Pa, fsr);
    return (sctlrRb & 1u) != 0;
}

static void msiIrq(void *) {
    const uint32_t status = gMsiDbi.va[kMsiStatus0 / 4];
    if (status) gMsiDbi.va[kMsiStatus0 / 4] = status;
    gMsiCount = gMsiCount + 1u;
    gMsiBits = gMsiBits | status;
    __atomic_fetch_or(&gMsiPending, status, __ATOMIC_RELEASE);
    static uint32_t empty;
    empty = status ? 0 : empty + 1u;
    if (empty > 100000u) { gMsiDbi.va[kMsiEnable0 / 4] = 0; gMsiAttached = false; }
    __atomic_store_n(&gWifiWake, 1u, __ATOMIC_RELEASE);
    thread_wakeup(reinterpret_cast<event_t>(const_cast<uint32_t *>(&gWifiWake)));
}

static int msiAttach() {
    if (!&armcpu_spi_attach) return -78;
    if (!gMsiDbi.va && !mapWindow(gMsiDbi, kDbi, 0x1000)) return -12;
    gMsiDbi.va[kMsiAddrLo / 4] = static_cast<uint32_t>(gArena.iova);
    gMsiDbi.va[kMsiAddrHi / 4] = static_cast<uint32_t>(gArena.iova >> 32);
    gMsiDbi.va[kMsiMask0 / 4] = 0u;
    gMsiDbi.va[kMsiEnable0 / 4] = 0xffffffffu;
    const int rc = armcpu_spi_attach(32u + kMsiSpi, false, msiIrq, nullptr, nullptr, nullptr);
    gMsiAttached = (rc == 0);
    return rc;
}

static void wifiWaitMs(unsigned ms) {
    if (__atomic_exchange_n(&gWifiWake, 0u, __ATOMIC_ACQ_REL)) return;
    assert_wait_timeout(reinterpret_cast<event_t>(const_cast<uint32_t *>(&gWifiWake)),
                        THREAD_UNINT, ms, NSEC_PER_MSEC);
    if (__atomic_exchange_n(&gWifiWake, 0u, __ATOMIC_ACQ_REL)) {
        clear_wait(current_thread(), THREAD_AWAKENED);
        return;
    }
    thread_block(THREAD_CONTINUE_NULL);
    __atomic_store_n(&gWifiWake, 0u, __ATOMIC_RELEASE);
}

struct ControlClient {
    uint64_t session;
    uint32_t unit;
};

static kern_ctl_ref gControlRef = nullptr;
static IOLock *gControlLock = nullptr;
static ControlClient *gControlClient = nullptr;

static errno_t controlError(int status) {
    switch (status) {
        case NW_CONTROL_OK: return 0;
        case NW_CONTROL_INVALID: return EINVAL;
        case NW_CONTROL_BUSY: return EWOULDBLOCK;
        case NW_CONTROL_NOT_READY: return ENXIO;
        case NW_CONTROL_AUTH_FAILED: return EACCES;
        case NW_CONTROL_TIMED_OUT: return ETIMEDOUT;
        case NW_CONTROL_UNSUPPORTED: return EOPNOTSUPP;
        case NW_CONTROL_NO_MEMORY: return ENOBUFS;
        case NW_CONTROL_NOT_FOUND: return ENOENT;
        case NW_CONTROL_STALE: return ESTALE;
        default: return EIO;
    }
}

static errno_t controlConnect(kern_ctl_ref, sockaddr_ctl *address, void **information) {
    auto *owner = static_cast<ControlClient *>(IOMalloc(sizeof(ControlClient)));
    if (!owner) return ENOMEM;
    const int status = nw_wifi_control_attach(&owner->session);
    if (status) { IOFree(owner, sizeof(ControlClient)); return controlError(status); }
    owner->unit = address->sc_unit;
    IOLockLock(gControlLock);
    gControlClient = owner;
    IOLockUnlock(gControlLock);
    zorn_wifi27_stats[5] = zorn_wifi27_stats[5] + 1u;
    wifiLogf(6, "control connected unit=%u session=%llu", owner->unit, (unsigned long long)owner->session);
    *information = owner;
    return 0;
}

static errno_t controlDisconnect(kern_ctl_ref, uint32_t, void *information) {
    if (!information) return 0;
    auto *owner = static_cast<ControlClient *>(information);
    nw_wifi_control_detach(owner->session);
    IOLockLock(gControlLock);
    if (gControlClient == owner) gControlClient = nullptr;
    IOLockUnlock(gControlLock);
    IOFree(owner, sizeof(ControlClient));
    return 0;
}

static int controlReadMbuf(void *source, void *destination, size_t length) {
    return mbuf_copydata(static_cast<mbuf_t>(source), 0, length, destination);
}

static errno_t controlReceive(kern_ctl_ref, uint32_t, void *information, mbuf_t packet, int) {
    auto *owner = static_cast<ControlClient *>(information);
    const int status = nw_wifi_control_receive(owner->session, mbuf_pkthdr_len(packet), controlReadMbuf, packet);
    mbuf_freem(packet);
    return controlError(status);
}

static void controlReceived(kern_ctl_ref, uint32_t, void *information, int) {
    nw_wifi_control_writable(static_cast<ControlClient *>(information)->session);
}

static errno_t controlGetOption(kern_ctl_ref, uint32_t, void *information, int option, void *bytes, size_t *length) {
    if (option != NW_CONTROL_GET_SESSION) return ENOPROTOOPT;
    if (!length) return EINVAL;
    if (!bytes || *length < sizeof(uint64_t)) { *length = sizeof(uint64_t); return EMSGSIZE; }
    const uint64_t session = static_cast<ControlClient *>(information)->session;
    memcpy(bytes, &session, sizeof(session));
    *length = sizeof(session);
    return 0;
}

static int controlSend(void *, uint64_t session, const void *bytes, size_t length) {
    IOLockLock(gControlLock);
    const bool active = gControlClient && gControlClient->session == session;
    const uint32_t unit = active ? gControlClient->unit : 0;
    IOLockUnlock(gControlLock);
    if (!active) return NW_CONTROL_SEND_CLOSED;
    const errno_t result = ctl_enqueuedata(gControlRef, unit, const_cast<void *>(bytes), length, CTL_DATA_EOR);
    if (!result) return NW_CONTROL_SEND_OK;
    if (result == ENOBUFS || result == EWOULDBLOCK) return NW_CONTROL_SEND_AGAIN;
    return NW_CONTROL_SEND_CLOSED;
}

static void controlWake(void *) {
    __atomic_store_n(&gWifiWake, 1u, __ATOMIC_RELEASE);
    thread_wakeup(reinterpret_cast<event_t>(const_cast<uint32_t *>(&gWifiWake)));
}

static int controlStart() {
    if (gControlRef) return 0;
    if (!gControlLock) gControlLock = IOLockAlloc();
    if (!gControlLock) return ENOMEM;
    kern_ctl_reg registration{};
    snprintf(registration.ctl_name, sizeof(registration.ctl_name), "%s", NW_CONTROL_NAME);
    registration.ctl_flags = CTL_FLAG_PRIVILEGED | CTL_FLAG_REG_EXTENDED;
    registration.ctl_sendsize = 256 * 1024;
    registration.ctl_recvsize = 512 * 1024;
    registration.ctl_connect = controlConnect;
    registration.ctl_disconnect = controlDisconnect;
    registration.ctl_send = controlReceive;
    registration.ctl_getopt = controlGetOption;
    registration.ctl_rcvd = controlReceived;
    const errno_t result = ctl_register(&registration, &gControlRef);
    if (result) return result;
    const nw_control_transport transport{nullptr, controlSend, controlWake};
    const int status = nw_wifi_control_transport_set(&transport);
    if (status) { ctl_deregister(gControlRef); gControlRef = nullptr; return controlError(status); }
    wifiLogf(6, "control registered name=%s", NW_CONTROL_NAME);
    return 0;
}

static void netStart() {
    struct nw_wifi_status status{};
    nw_wifi_status_get(&status);
    void *handle = OSMetaClass::preModLoad(g_kernel_kmod_info.name);
    if (!handle) { wifiLog(3, "network classes: no module handle"); return; }
    native_wifi_net_static_init();
    const OSReturn r = OSMetaClass::postModLoad(handle);
    if (r) { wifiLogf(3, "network classes not registered: %d", (int)r); return; }
    sheng_wifi_net_start(status.mac);
    wifiLogf(6, "en0 started mac=%02x:%02x:%02x:%02x:%02x:%02x",
             status.mac[0], status.mac[1], status.mac[2], status.mac[3], status.mac[4], status.mac[5]);
}

static void runAth12kStack(volatile uint32_t *barVa, uint32_t barBytes, volatile uint32_t *cfgVa) {
    gCfgVa = cfgVa;
    gBarVa = barVa;
    if (!arenaInit()) { zorn_wifi27_stats[0] = (uint32_t)-19; return; }
    if (!setupSmmu1401()) { zorn_wifi27_stats[0] = (uint32_t)-19; return; }
    if (!findCaps()) { wifiLog(3, "findCaps failed"); zorn_wifi27_stats[0] = (uint32_t)-19; return; }
    zorn_wifi27_stats[0] = 19u;

    // Wait up to 30 s for GPU/Wi-Fi addon overlay to be installed into /private/var/ngpu/.
    for (unsigned waited = 0; waited < 300u; ++waited) {
        if (&native_gpu_addon_stage && native_gpu_addon_stage >= 1) break;
        IOSleep(100);
    }
    const uint8_t *fwProbe = nullptr;
    size_t fwProbeLen = 0;
    if (fwReadCached("amss.bin", &fwProbe, &fwProbeLen) != 0) {
        wifiLog(3, "Data firmware unavailable at /private/var/ngpu/firmware/ath12k/WCN7850/hw2.0");
        zorn_wifi27_stats[0] = (uint32_t)-2;
        return;
    }

    static const struct lx_platform plat = {
        pNow, pSleep, pPoll, wifiLog, pHalt,
        hAlloc, hFree, pDmaAlloc, pDmaFree, pDmaMap, pDmaSync,
        pFwGet, pNowNs, pBootNs, IODelay, _disable_preemption, _enable_preemption
    };
    static struct nw_board board{};
    board.bar = const_cast<uint32_t *>(barVa);
    board.bar_len = barBytes;
    board.device_id = (uint16_t)(cfgVa[0] >> 16);
    board.msi_cap = (uint16_t)gMsiCap;
    board.irq_base = 1000;
    board.cfg_read = pCfgRead;
    board.cfg_write = pCfgWrite;
    board.msi_target = pMsiTarget;
    board.map_phys = nullptr;
    board.diagnostics = 0;

    nw_wifi_set_platform(&plat);
    const int ctlRc = controlStart();
    if (ctlRc) wifiLogf(3, "control endpoint register failed: %d", ctlRc);

    const int rc = nw_wifi_start(&plat, &board);
    zorn_wifi27_stats[6] = (uint32_t)rc;
    if (rc) {
        dumpSmmuFault("fail");
        wifiLogf(3, "nw_wifi_start failed rc=%d stage=%u err=%d", rc, nw_wifi_stats.stage, nw_wifi_stats.last_err);
        zorn_wifi27_stats[0] = (uint32_t)-20;
        return;
    }
    zorn_wifi27_stats[0] = 20u;
    gMsiAttached = false;
    nw_wifi_irq_mode(0);
    wifiLog(6, "nw_wifi_start ok (polling mode)");

    bool netStarted = false;
    bool faultDumped = false;
    uint64_t startMs = pNow();
    uint64_t nextScanMs = 0;
    int lastLoggedBss = 0;
    uint32_t lastSta = 0xffffffffu;
    for (uint64_t iter = 0;; ++iter) {
        const int busy = nw_wifi_step();
        if (!faultDumped && pNow() >= startMs + 15000ull && nw_wifi_stats.stage < 4u) {
            faultDumped = true;
            dumpSmmuFault("bhi");
        }
        if ((iter & 31u) == 0u) {
            struct nw_wifi_status st{};
            nw_wifi_status_get(&st);
            zorn_wifi27_stats[2] = nw_wifi_stats.stage;
            zorn_wifi27_stats[3] = nw_wifi_stats.bss_seen;
            zorn_wifi27_stats[4] = st.state;
            zorn_wifi27_stats[6] = (uint32_t)nw_wifi_stats.last_err;
            if (st.state != lastSta) {
                lastSta = st.state;
                wifiLogf(6, "sta=%u res=%d freq=%u sig=%d", st.state, st.result, st.freq_mhz, (int)st.signal_dbm);
            }
        }
        if (!netStarted && nw_wifi_stats.stage >= 4u) {
            netStarted = true;
            netStart();
            zorn_wifi27_stats[0] = 21u;
            nextScanMs = pNow() + 6000ull;
        }
        const uint64_t now = pNow();
        if (netStarted && now >= nextScanMs && lastLoggedBss == 0) {
            nextScanMs = now + 20000ull;
            nw_wifi_scan(nullptr, 0);
        }
        const int bssCnt = nw_wifi_bss_count();
        if (bssCnt > lastLoggedBss) {
            lastLoggedBss = bssCnt;
            zorn_wifi27_stats[0] = 22u;
            zorn_wifi27_stats[3] = (uint32_t)bssCnt;
            for (int i = 0; i < bssCnt && i < 6; ++i) {
                struct nw_bss_info b{};
                if (nw_wifi_bss_get(i, &b) != 0) continue;
                char ssid[36];
                size_t sl = b.ssid_len < 32 ? b.ssid_len : 32;
                memcpy(ssid, b.ssid, sl);
                ssid[sl] = '\0';
                wifiLogf(6, "SCAN[%d/%d] ssid=\"%s\" rssi=%d freq=%u", i, bssCnt, ssid, (int)b.signal_dbm, b.freq_mhz);
            }
        }
        if (!busy) {
            wifiWaitMs(1u);
        } else if ((iter & 7u) == 0u) {
            thread_yield_to_preemption();
        }
    }
}

static void wifiThread(void *, wait_result_t) {
    thread_set_thread_name(current_thread(), "zorn-wifi27");
    IOSleep(2500);
    Window gcc{}, tlmm{}, parf{}, dbi{}, phy{}, atu{}, cfg{}, bar{};
    if (!mapWindow(gcc, kGcc, 0x80000) || !mapWindow(tlmm, kTlmm, 0x70000)) {
        zorn_wifi27_stats[0] = (uint32_t)-1;
        release(tlmm); release(gcc);
        thread_terminate(current_thread());
        return;
    }
    volatile uint32_t *g = gcc.va;
    volatile uint32_t *t = tlmm.va;

    const bool powerHeld = zorn_wcn_power_get(ZORN_WCN_WIFI) == 0;
    if (!powerHeld) { zorn_wifi27_stats[0] = (uint32_t)-9; goto out; }
    IOSleep(20);

    setPin(t, kPerst,  1u | (1u << 9), 0);
    setPin(t, kClkReq, 3u | (1u << 2), -1);
    setPin(t, kWlanEn, 1u | (1u << 9), 0);
    IOSleep(150);
    setPin(t, kWlanEn, 3u | (7u << 6) | (1u << 9), 1);
    IOSleep(60);
    zorn_wifi27_stats[0] = 10u;

    g[kCollapse / 4] &= ~((1u << 0) | (1u << 3));
    __asm__ volatile("dsb sy" ::: "memory");
    for (unsigned tries = 0; tries < 200; ++tries) {
        if ((g[(kGdsc + 4u) / 4] & (1u << 16)) && (g[(kPhyGdsc + 4u) / 4] & (1u << 16))) break;
        IODelay(10);
    }
    if (!((g[(kGdsc + 4u) / 4] & (1u << 16)) && (g[(kPhyGdsc + 4u) / 4] & (1u << 16)))) {
        zorn_wifi27_stats[0] = (uint32_t)-11; goto out;
    }
    zorn_wifi27_stats[0] = 11u;

    g[(kAuxRcg + 4u) / 4] = 0u;
    g[kAuxRcg / 4] |= 1u;
    g[(kRchngRcg + 4u) / 4] = (6u << 8) | 5u;
    g[kRchngRcg / 4] |= 1u;
    waitClear(&g[kAuxRcg / 4], 1u, 100);
    waitClear(&g[kRchngRcg / 4], 1u, 100);
    g[kPipeMux / 4] = (g[kPipeMux / 4] & ~3u) | 2u;
    g[kVote8 / 4] |= kVote8Bits;
    g[kVote0 / 4] |= kVote0Bits;
    {
        Window clkref{};
        if (!mapWindow(clkref, kTcsrClkref, 0x1000)) { zorn_wifi27_stats[0] = (uint32_t)-12; goto out; }
        clkref.va[0x100 / 4] |= 1u;
        __asm__ volatile("dsb sy" ::: "memory");
        release(clkref);
    }
    IODelay(200);
    {
        uint32_t off = 0;
        for (unsigned i = 0; i < 10u; ++i) {
            if (g[kBranches[i] / 4] & (1u << 31)) off |= (1u << i);
        }
        if (off & ~((1u << 4) | (1u << 1) | (1u << 6) | (1u << 7) | (1u << 8))) {
            wifiLogf(3, "clock halt mask=0x%x", off);
            zorn_wifi27_stats[0] = (uint32_t)-12; goto out;
        }
    }
    pulseReset(g, kPcieBcr);
    pulseReset(g, kPhyBcr);
    zorn_wifi27_stats[0] = 12u;

    if (!mapWindow(parf, kParf, 0x3000) || !mapWindow(dbi, kDbi, 0x1000)) {
        zorn_wifi27_stats[0] = (uint32_t)-13; goto out;
    }
    {
        volatile uint32_t *f = parf.va;
        f[kParfDeviceType / 4]     = 4u;
        f[kParfPhyCtrl / 4]       &= ~1u;
        f[kParfDbiBase / 4]        = (uint32_t)kDbi;
        f[kParfDbiBaseHi / 4]      = (uint32_t)(kDbi >> 32);
        f[kParfAtuBase / 4]        = (uint32_t)kAtu;
        f[kParfAtuBaseHi / 4]      = (uint32_t)(kAtu >> 32);
        f[kParfSlvSpace / 4]       = kSlvSpaceBytes;
        f[kParfSysCtrl / 4]       &= ~(1u << 29);
        f[kParfMhiClockReset / 4] |= (1u << 4);
        f[kParfPmCtrl / 4]        &= ~(1u << 5);
        f[kParfAxiHalt / 4]       |= (1u << 31);
        __asm__ volatile("dsb sy" ::: "memory");
    }
    zorn_wifi27_stats[0] = 13u;

    if (!mapWindow(phy, kPhy, 0x2000)) { zorn_wifi27_stats[0] = (uint32_t)-14; goto out; }
    {
        volatile uint32_t *p = phy.va;
        const size_t n = sizeof(zorn_wifi_phy::kSequence) / sizeof(zorn_wifi_phy::kSequence[0]);
        for (size_t i = 0; i < n; ++i) {
            const auto &e = zorn_wifi_phy::kSequence[i];
            if (e.offset == 0x0200u && e.value == 0u) {
                g[kPipeMux / 4] &= ~3u;
                __asm__ volatile("dsb sy" ::: "memory");
            }
            p[e.offset / 4] = e.value;
            __asm__ volatile("dsb sy" ::: "memory");
            if (e.delay_us) IODelay(e.delay_us);
        }
        IODelay(1000);
        const bool ready = waitClear(&p[zorn_wifi_phy::kStatusOffset / 4], 1u << zorn_wifi_phy::kStatusBit, 200);
        release(phy);
        if (!ready) { zorn_wifi27_stats[0] = (uint32_t)-14; goto out; }
    }

    {
        volatile uint32_t *f = parf.va;
        for (unsigned i = 0; i < 256u; ++i) f[(0x2000u + 4u * i) / 4] = 0u;
        f[0x2c00u / 4] &= ~1u;
        uint8_t crc = 0;
        const uint8_t bytes[2] = { 0x01u, 0x00u };
        for (uint8_t byte : bytes) {
            crc ^= byte;
            for (int bit = 0; bit < 8; ++bit) crc = (crc & 0x80u) ? (uint8_t)((crc << 1) ^ 7u) : (uint8_t)(crc << 1);
        }
        f[(0x2000u + 4u * crc) / 4] = (0x100u << 16) | (1u << 8);
        f[0x2c4 / 4] = (f[0x2c4 / 4] & ~1u) | (1u << 8);
        __asm__ volatile("dsb sy" ::: "memory");
    }
    dbi.va[0x714 / 4] |= (1u << 5);
    dbi.va[kBusNumbers / 4] = 0x00010100u;
    dbi.va[kCommand / 4] |= 0x6u;
    __asm__ volatile("dsb sy" ::: "memory");
    zorn_wifi27_stats[0] = 14u;

    IOSleep(100);
    setPin(t, kPerst, 1u | (1u << 9), 1);
    IODelay(1000);
    zorn_wifi27_stats[0] = 15u;
    parf.va[kParfLtssm / 4] |= (1u << 8);
    __asm__ volatile("dsb sy" ::: "memory");
    {
        volatile uint32_t *d = dbi.va;
        unsigned ms = 0;
        for (; ms < 1000u; ++ms) {
            if ((d[kPortDebug1 / 4] & (1u << 4)) && (d[kPortDebug0 / 4] & 0x3fu) == 0x11u) break;
            IOSleep(1);
        }
        if (ms == 1000u) {
            wifiLogf(3, "LTSSM timeout dbg0=%x dbg1=%x", d[kPortDebug0 / 4], d[kPortDebug1 / 4]);
            zorn_wifi27_stats[0] = (uint32_t)-16; goto out;
        }
        wifiLogf(6, "PCIe0 L0 up in %u ms", ms);
    }
    zorn_wifi27_stats[0] = 16u;

    if (!mapWindow(atu, kAtu, 0x1000) || !mapWindow(cfg, kConfig, 0x1000)) {
        zorn_wifi27_stats[0] = (uint32_t)-17; goto out;
    }
    {
        volatile uint32_t *a = atu.va;
        a[0x08 / 4] = (uint32_t)kConfig;
        a[0x0c / 4] = (uint32_t)(kConfig >> 32);
        a[0x10 / 4] = (uint32_t)(kConfig + 0xfffffu);
        a[0x20 / 4] = (uint32_t)((kConfig + 0xfffffu) >> 32);
        a[0x14 / 4] = (1u << 24);
        a[0x18 / 4] = 0u;
        a[0x00 / 4] = 0x4u;
        a[0x04 / 4] = (1u << 31);
        for (unsigned i = 0; i < 5u && !(a[0x04 / 4] & (1u << 31)); ++i) IODelay(10);
        const uint32_t id = cfg.va[0];
        zorn_wifi27_stats[1] = id;
        zorn_wifi27_stats[0] = 17u;
        wifiLogf(6, "EP ID=0x%08x", id);
        if ((id & 0xffffu) != 0x17cbu) goto out;

        volatile uint32_t *r1 = a + (0x200u / 4);
        r1[0x08 / 4] = (uint32_t)kMemBase;
        r1[0x0c / 4] = (uint32_t)(kMemBase >> 32);
        r1[0x10 / 4] = (uint32_t)(kMemBase + kMemSize - 1u);
        r1[0x20 / 4] = (uint32_t)((kMemBase + kMemSize - 1u) >> 32);
        r1[0x14 / 4] = (uint32_t)kMemBase;
        r1[0x18 / 4] = (uint32_t)(kMemBase >> 32);
        r1[0x00 / 4] = 0u;
        r1[0x04 / 4] = (1u << 31);
        for (unsigned i = 0; i < 5u && !(r1[0x04 / 4] & (1u << 31)); ++i) IODelay(10);
        dbi.va[0x20 / 4] = (uint32_t)(((kMemBase + kMemSize - 1u) & 0xfff00000u) | ((kMemBase >> 16) & 0xfff0u));

        const uint32_t saved = cfg.va[0x10 / 4];
        cfg.va[0x10 / 4] = 0xffffffffu;
        const uint32_t mask = cfg.va[0x10 / 4];
        cfg.va[0x10 / 4] = saved;
        const uint32_t barSize = ~(mask & ~0xfu) + 1u;
        if ((mask & ~0xfu) && barSize && barSize <= kMemSize) {
            const uint32_t barAddr = (uint32_t)((kMemBase + barSize - 1u) & ~uint64_t(barSize - 1u));
            cfg.va[0x10 / 4] = barAddr | (mask & 0xfu);
            if ((mask & 6u) == 4u) cfg.va[0x14 / 4] = 0u;
            cfg.va[0x04 / 4] = (cfg.va[0x04 / 4] & 0xffffu) | 0x6u;
            __asm__ volatile("dsb sy" ::: "memory");
            const uint32_t mapBytes = barSize < 0x200000u ? barSize : 0x200000u;
            if (mapWindow(bar, barAddr, mapBytes)) {
                zorn_wifi27_stats[0] = 18u;
                wifiLogf(6, "BAR0=0x%08x size=0x%x", barAddr, barSize);
                runAth12kStack(bar.va, mapBytes, cfg.va);
            }
        }
    }
out:
    if (powerHeld) zorn_wcn_power_put(ZORN_WCN_WIFI);
    release(bar); release(cfg); release(atu); release(phy);
    release(dbi); release(parf); release(tlmm); release(gcc);
    thread_terminate(current_thread());
}

static uint32_t gScheduled = 0;

}  // namespace zorn_wifi27

extern "C" void native_wifi_logf(int level, const char *fmt, ...) {
    char line[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    zorn_wifi27::wifiLog(level, line);
}

extern "C" int sheng_wifi_file(const char *name, const uint8_t **data, size_t *size) {
    return zorn_wifi27::fwReadCached(name, data, size);
}

extern "C" void sheng_wifi_wake(void) {
    __atomic_store_n(&zorn_wifi27::gWifiWake, 1u, __ATOMIC_RELEASE);
    thread_wakeup(reinterpret_cast<event_t>(const_cast<uint32_t *>(&zorn_wifi27::gWifiWake)));
}

extern "C" void zorn_wifi_probe27(void) {
    uint32_t enabled = 0;
    if (!PE_parse_boot_argn("wifi", &enabled, sizeof(enabled)) || enabled == 0u) {
        return;
    }
    uint32_t zero = 0;
    if (!__atomic_compare_exchange_n(&zorn_wifi27::gScheduled, &zero, 1u, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        return;
    }
    zorn_wifi27_stats[0] = 1u;
    zorn_wifi27::publishMac();
    fuxi_network_stack_probe();
    thread_t thread = THREAD_NULL;
    if (kernel_thread_start(zorn_wifi27::wifiThread, nullptr, &thread) == KERN_SUCCESS && thread != THREAD_NULL) {
        thread_deallocate(thread);
    } else {
        zorn_wifi27_stats[0] = (uint32_t)-7;
    }
}
