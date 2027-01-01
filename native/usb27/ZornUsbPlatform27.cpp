// SPDX-License-Identifier: BSD-2-Clause-Patent
// SM8650 USB2 device glue adapted from UniXNU-caihong PadUsbDwc3.
// Included in the staged QcomDwc3 translation unit before its device classes.
#include "OriginalUsbXdciABI.h"
#include "QcomEusb2Phy.h"
#include "QcomUcsi.h"
#include <IOKit/IOLib.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/pwr_mgt/IOPM.h>
#include <IOKit/IOLocks.h>
#include "ZornUsbMode27.h"

extern "C" {
int armcpu_spi_attach(uint32_t, bool, void (*)(void *), void *, uint32_t *, uint64_t *);
int armcpu_spi_mask(uint32_t, bool);
volatile uint32_t native_usb_stats[54];
}

namespace {
constexpr uint64_t kCore        = 0x0a600000ULL;
constexpr uint64_t kAppleWindow = kCore + 0xc000ULL;
constexpr uint64_t kQscratch    = kCore + 0xf8800ULL;
constexpr uint64_t kGcc         = 0x00100000ULL;
constexpr uint64_t kTcsr        = 0x01ff1000ULL; // SM8650 TCSR clkref page (0x1fc0000 + 0x31000)
constexpr uint64_t kPhy         = 0x088e3000ULL; // eUSB2 HS PHY
constexpr uint64_t kSmmu        = 0x15000000ULL;
constexpr uint32_t kIrq         = 133u + 32u;    // GIC SPI 133 -> INTID 165
constexpr uint32_t kSid         = 0x40u;

struct Region {
    IOMemoryMap *map;
    volatile uint32_t *va;
};

Region gGcc, gScratch, gPhy, gTcsrMap, gSmmu;
bool gSuperSpeed = false;
bool gDpModeActive, gDpFourLane;

void stage(int value) {
    __atomic_store_n(&native_usb_stats[0], static_cast<uint32_t>(value), __ATOMIC_RELEASE);
}

bool mapRegion(Region &r, uint64_t pa, uint64_t bytes) {
    IODeviceMemory *d = IODeviceMemory::withRange(pa, bytes);
    r.map = d ? d->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
    OSSafeReleaseNULL(d);
    r.va = r.map ? reinterpret_cast<volatile uint32_t *>(r.map->getVirtualAddress()) : nullptr;
    return r.va != nullptr;
}

inline void barrier() { __asm__ volatile("dsb sy" ::: "memory"); }

bool waitBits(volatile uint32_t *reg, uint32_t mask, uint32_t value, unsigned ms) {
    for (unsigned i = 0; i < ms * 10u; ++i) {
        if ((*reg & mask) == value) return true;
        IODelay(100);
    }
    return (*reg & mask) == value;
}

bool gccUpdate32(volatile uint32_t *reg, uint32_t clearMask, uint32_t setMask) {
    if (!reg) return false;
    const uint32_t v = (*reg & ~clearMask) | setMask;
    *reg = v;
    barrier();
    return true;
}

bool gdsc(uint32_t offset, unsigned statIndex) {
    volatile uint32_t *reg = gGcc.va + offset / 4;
    // Clear SW_COLLAPSE (bit 0), set RETAIN_FF_ENABLE (bit 11).
    if (!gccUpdate32(reg, 1u, 1u << 11)) return false;
    const bool ok = waitBits(reg, 0x80000000u, 0x80000000u, 100);
    native_usb_stats[statIndex] = *reg;
    return ok;
}

bool branch(uint32_t offset) {
    volatile uint32_t *reg = gGcc.va + offset / 4;
    if (!gccUpdate32(reg, 0u, 1u)) return false;
    return waitBits(reg, 0x80000000u, 0u, 100);
}

bool rcg(uint32_t cmd, uint32_t cfg) {
    volatile uint32_t *c = gGcc.va + cmd / 4;
    if ((c[1] & 0x71fu) == cfg) return true;
    c[1] = (c[1] & ~0x71fu) | cfg;
    barrier();
    c[0] = c[0] | 1u;
    barrier();
    return waitBits(c, 1u, 0u, 10);
}

bool clocksAndResets() {
    // SM8650 gcc-sm8650.c: USB30_PRIM_BCR 0x39000, QUSB2PHY_PRIM_BCR 0x12000.
    volatile uint32_t *core = gGcc.va + 0x39000 / 4;
    volatile uint32_t *phy  = gGcc.va + 0x12000 / 4;
    *core = *core | 1u; barrier(); IODelay(20);
    *core = *core & ~1u; barrier();
    // Master 200 MHz from GPLL0_OUT_MAIN (src=1, hid_div=5 -> /3), mock UTMI 19.2 MHz from XO (0).
    if (!rcg(0x3902c, (1u << 8) | 5u) || !rcg(0x39044, 0u)) return false;
    // cfg_noc_usb3_prim_axi, usb30_prim_master, aggre_usb3_prim_axi, usb30_prim_sleep, usb30_prim_mock_utmi
    if (!branch(0x39088) || !branch(0x39018) || !branch(0x3908c) || !branch(0x39024) || !branch(0x39028)) return false;
    // SM8650 TCSR clkref: 0x01ff1000 + 0x118 (TCSR_USB2_CLKREF_EN), + 0x108 (TCSR_USB3_CLKREF_EN)
    gTcsrMap.va[0x118 / 4] = gTcsrMap.va[0x118 / 4] | 1u;
    gTcsrMap.va[0x108 / 4] = gTcsrMap.va[0x108 / 4] | 1u;
    barrier();
    *phy = *phy | 1u; barrier(); IODelay(150);
    *phy = *phy & ~1u; barrier();
    return true;
}

// SPMI arbiter v7 (spmi@c400000, EE 0) for PM8550B eUSB2 repeater (SID 7, peripheral 0xfd).
struct Spmi {
    volatile uint32_t *core, *cnfg, *obs, *chn;
    int apid;
};

uint32_t spmiCmd(uint8_t op, uint8_t addr) {
    return (static_cast<uint32_t>(op) << 27) | (static_cast<uint32_t>(addr) << 4);
}

bool spmiWait(volatile uint32_t *ch) {
    for (unsigned i = 0; i < 100; ++i) {
        const uint32_t status = ch[2];
        if (status) return status == 1u;
        IODelay(10);
    }
    return false;
}

bool spmiRead(const Spmi &s, uint8_t addr, uint8_t *out) {
    volatile uint32_t *ch = s.obs + (0x20u * static_cast<uint32_t>(s.apid)) / 4;
    ch[0] = spmiCmd(1, addr);
    if (!spmiWait(ch)) return false;
    *out = static_cast<uint8_t>(ch[6]);
    return true;
}

bool spmiWrite(const Spmi &s, uint8_t addr, uint8_t value) {
    volatile uint32_t *ch = s.chn + (0x1000u * static_cast<uint32_t>(s.apid)) / 4;
    ch[4] = value;
    barrier();
    ch[0] = spmiCmd(0, addr);
    return spmiWait(ch);
}

bool repeater() {
    Region core = {}, cnfg = {}, obs = {}, chn = {};
    if (!mapRegion(core, 0xc400000, 0x3000) || !mapRegion(cnfg, 0xc42d000, 0x2000)) {
        if (core.map) core.map->release();
        if (cnfg.map) cnfg.map->release();
        return false;
    }
    Spmi s = {core.va, cnfg.va, nullptr, nullptr, -1};
    const uint32_t count = core.va[0x4 / 4] & 0x7ffu;
    for (uint32_t i = 0; i < count && i < 1024; ++i) {
        const uint32_t map = core.va[(0x2000 + 4 * i) / 4];
        if (((map >> 8) & 0xfffu) != 0x7fdu) continue; // PM8550B SID 7, 0xfd00
        const int owner = static_cast<int>(cnfg.va[i] & 7u);
        if (owner == 0) s.apid = static_cast<int>(i);
    }
    bool ok = s.apid >= 0 &&
              mapRegion(obs, 0xc440000, 0x20ULL * static_cast<uint32_t>(s.apid + 1)) &&
              mapRegion(chn, 0xc500000, 0x1000ULL * static_cast<uint32_t>(s.apid + 1));
    if (ok) {
        s.obs = obs.va;
        s.chn = chn.va;
        ok = spmiWrite(s, kQcomRepeaterEnable, kQcomRepeaterEnableBit);
        // K80 PM8550B qcom,param-override-seq, consecutive registers 0x50..0x5b.
        constexpr uint8_t tune[] = {0, 9, 0, 7, 3, 3, 0, 7, 2, 3, 1, 2};
        for (unsigned i = 0; ok && i < sizeof(tune); ++i)
            ok = spmiWrite(s, 0x50 + i, tune[i]);
        ok = ok && spmiWrite(s, kQcomRepeaterForceEn5, 0) && spmiWrite(s, kQcomRepeaterForceVal5, 0);
        IODelay(50);
        uint8_t status = 0;
        ok = ok && spmiRead(s, kQcomRepeaterStatus, &status);
        native_usb_stats[8] = status | (static_cast<uint32_t>(s.apid) << 16);
        ok = ok && (status & kQcomRepeaterOk);
    }
    Region *regions[] = {&core, &cnfg, &obs, &chn};
    for (Region *r : regions) {
        if (r->map) r->map->release();
    }
    return ok;
}

void phyInit() {
    for (const auto &w : kQcomEusb2Init) {
        volatile uint32_t *reg = gPhy.va + w.offset / 4;
        *reg = (*reg & ~static_cast<uint32_t>(w.mask)) | w.value;
        barrier();
    }
}

void selectUtmiClock() {
    volatile uint32_t *cfg = gScratch.va + 0x8 / 4;
    *cfg = *cfg | (1u << 8); barrier(); IOSleep(1);
    *cfg = *cfg | 1u | (1u << 3); barrier(); IOSleep(1);
    *cfg = *cfg & ~(1u << 8); barrier();
}

void vbusOverride(bool on) {
    volatile uint32_t *ss = gScratch.va + 0x30 / 4;
    volatile uint32_t *hs = gScratch.va + 0x10 / 4;
    const uint32_t ssBits = (1u << 24);
    const uint32_t hsBits = (1u << 20) | (1u << 28);
    if (on) {
        *ss = *ss | ssBits;
        *hs = *hs | hsBits;
    } else {
        *ss = *ss & ~ssBits;
        *hs = *hs & ~hsBits;
    }
    barrier();
    native_usb_stats[10] = *hs;
}
// Apps SMMU Stage-1 coherent identity map (1 GiB blocks, Normal WB Inner-Shareable, 2 GiB..64 GiB) for SID 0x40.
IOBufferMemoryDescriptor *gSmmuTable = nullptr;
constexpr uint32_t kCbSctlr = 0x0, kCbTcr2 = 0x10, kCbTtbr0 = 0x20, kCbTtbr1 = 0x28, kCbTcr = 0x30,
                   kCbMair0 = 0x38, kCbMair1 = 0x3c, kCbFsr = 0x58, kCbFar = 0x60, kCbFsynr0 = 0x68,
                   kCbTlbiAsid = 0x610, kCbTlbSync = 0x7f0, kCbTlbStatus = 0x7f4;

bool smmuIdentity() {
    if (!mapRegion(gSmmu, kSmmu, 0x100000)) return false;
    const uint32_t idr0 = gSmmu.va[0x20 / 4];
    const uint32_t idr1 = gSmmu.va[0x24 / 4];
    const uint32_t idr2 = gSmmu.va[0x28 / 4];
    const uint32_t oas  = (idr2 >> 4) & 7u; // SM8650 Apps SMMU reports OAS=1 (36-bit = 64 GiB)
    unsigned groups = idr0 & 255u;
    if (groups > 128u) groups = 128u;
    const unsigned banks = idr1 & 255u;
    const unsigned pages = 1u << (((idr1 >> 28) & 7u) + 1u);
    if (!(idr0 & (1u << 30)) || !(idr2 & (1u << 12))) return false;
    if ((idr1 >> 31) || !groups || banks < 2 || banks > 128 || pages > 128 || (pages + banks) * 4096u > 0x100000u)
        return false;

    uint64_t used[2] = {};
    unsigned slot = 0xffffffffu;
    unsigned existingSlot = 0xffffffffu;
    for (unsigned i = 0; i < groups; ++i) {
        const uint32_t smr = gSmmu.va[(0x800 + 4 * i) / 4];
        if (!(smr & 0x80000000u)) {
            if (slot == 0xffffffffu) slot = i;
            continue;
        }
        const uint32_t s2cr = gSmmu.va[(0xc00 + 4 * i) / 4];
        if (((smr ^ kSid) & 0xffffu & ~((smr >> 16) & 0x7fffu)) == 0) {
            if ((smr & 0x7fff7fffu) == kSid && existingSlot == 0xffffffffu) {
                existingSlot = i;
            } else {
                IOLog("zorn-usb: stream 0x40 overlaps SMR[%u]=0x%x S2CR=0x%x\n", i, smr, s2cr);
                return false;
            }
        }
        if (((s2cr >> 16) & 3u) == 0) {
            used[(s2cr & 127u) / 64u] |= 1ULL << ((s2cr & 127u) % 64u);
        }
    }
    if (existingSlot != 0xffffffffu) slot = existingSlot;
    if (slot == 0xffffffffu) return false;

    // K80 reserves 63..67 for FastRPC, IPA, touch and BT, and 69 for Wi-Fi.
    // The DT specifies a stream, not a context bank. Never steal an active bank.
    constexpr unsigned bank = 68;
    if (banks <= bank || (used[bank / 64] & (1ULL << (bank % 64))) ||
        (gSmmu.va[(pages + bank) * 1024u] & 1u) || oas < 1) return false;

    gSmmuTable = IOBufferMemoryDescriptor::withOptions(
        static_cast<IOOptionBits>(kIODirectionInOut) | static_cast<IOOptionBits>(kIOMemoryPhysicallyContiguous),
        4096, 4096);
    if (!gSmmuTable || gSmmuTable->prepare() != kIOReturnSuccess) return false;
    uint64_t *table = static_cast<uint64_t *>(gSmmuTable->getBytesNoCopy());
    bzero(table, 4096);
    // T0SZ=28 -> 64 GiB VA space, L1 walk (1 GiB blocks). Map 2 GiB .. 64 GiB as Normal WB-ISH.
    for (uint64_t i = 2; i < 64; ++i) {
        table[i] = (i << 30) | (1ULL << 10) | (3ULL << 8) | (1ULL << 6) | 1ULL;
    }
    for (uintptr_t at = reinterpret_cast<uintptr_t>(table);
         at < reinterpret_cast<uintptr_t>(table) + 4096u; at += 64u) {
        __asm__ volatile("dc cvac, %0" :: "r"(at) : "memory");
    }
    barrier();
    const uint64_t tablePa = gSmmuTable->getPhysicalSegment(0, nullptr, 0);
    if (!tablePa || (tablePa & 4095u)) return false;
    volatile uint32_t *cb = gSmmu.va + (pages + bank) * 1024u;
    gSmmu.va[(0x1800 + 4 * bank) / 4] = 1u;                                        // CBA2R: AArch64
    gSmmu.va[(0x1000 + 4 * bank) / 4] = (1u << 16) | (0xfu << 12) | (3u << 8);     // CBAR: S1 + S2 bypass, WB-ISH
    cb[kCbTcr2 / 4] = oas | (7u << 15);                                            // PA matches IDR2.OAS (36-bit on SM8650), SEP=7
    cb[kCbTcr / 4]  = 28u | (1u << 8) | (1u << 10) | (3u << 12) | (1u << 23);      // 4 KiB granule, WB-ISH walk, EPD1
    cb[kCbTtbr0 / 4]     = static_cast<uint32_t>(tablePa);
    cb[kCbTtbr0 / 4 + 1] = static_cast<uint32_t>(tablePa >> 32);
    cb[kCbTtbr1 / 4]     = 0u;
    cb[kCbTtbr1 / 4 + 1] = 0u;
    cb[kCbMair0 / 4]     = 0xffu; // Attr0 = Normal WB-RWA
    cb[kCbMair1 / 4]     = 0u;
    barrier();
    cb[kCbTlbiAsid / 4] = 0u;
    cb[kCbTlbSync / 4]  = 0u;
    barrier();
    for (unsigned i = 0; i < 1000 && (cb[kCbTlbStatus / 4] & 1u); ++i) IODelay(10);
    if (cb[kCbTlbStatus / 4] & 1u) return false;
    cb[kCbFsr / 4] = cb[kCbFsr / 4];
    cb[kCbSctlr / 4] = 1u | (1u << 1) | (1u << 2) | (1u << 5) | (1u << 12); // M, TRE, AFE, CFRE, ASIDPNE
    barrier();
    // Recheck the slot after allocation and TLB sync. Other probes run concurrently.
    const uint32_t match = gSmmu.va[(0x800 + 4 * slot) / 4];
    if (existingSlot == 0xffffffffu ? (match & 0x80000000u) != 0 : match != (0x80000000u | kSid))
        return false;
    if (!(cb[kCbSctlr / 4] & 1u)) return false;
    gSmmu.va[(0xc00 + 4 * slot) / 4] = bank;
    barrier();
    gSmmu.va[(0x800 + 4 * slot) / 4] = 0x80000000u | kSid;
    barrier();
    native_usb_stats[7] = slot | (bank << 16);
    const bool ok = (cb[kCbSctlr / 4] & 1u) &&
                    ((gSmmu.va[(0xc00 + 4 * slot) / 4] & 255u) == bank) &&
                    (gSmmu.va[(0x800 + 4 * slot) / 4] == (0x80000000u | kSid));
    if (!ok) {
        IOLog("zorn-usb: SMMU readback failed sctlr=%x s2cr=%x smr=%x\n",
              cb[kCbSctlr / 4], gSmmu.va[(0xc00 + 4 * slot) / 4], gSmmu.va[(0x800 + 4 * slot) / 4]);
    }
    return ok;
}

bool bringUp() {
    stage(1);
    if (!mapRegion(gGcc, kGcc, 0x1f0000) ||
        !mapRegion(gTcsrMap, kTcsr, 0x1000) ||
        !mapRegion(gPhy, kPhy, 0x1000) ||
        !mapRegion(gScratch, kQscratch & ~0xfffULL, 0x1000)) {
        stage(-1);
        return false;
    }
    gScratch.va += (kQscratch & 0xfffu) / 4u;
    // Retain the K80 firmware USB rail votes used by the CDC handoff.
    stage(3);
    if (!gdsc(0x50018, 6) || !gdsc(0x39004, 5)) { stage(-3); return false; }
    stage(4);
    if (!clocksAndResets()) { stage(-4); return false; }
    stage(5);
    if (!smmuIdentity()) { stage(-5); return false; }
    stage(6);
    if (!repeater()) { stage(-6); return false; }
    stage(7);
    phyInit();
    IOSleep(2);
    selectUtmiClock();
    stage(8);
    Region window = {};
    if (!mapRegion(window, kAppleWindow, 0x1000)) { stage(-8); return false; }
    const uint32_t id = window.va[0x120 / 4];
    native_usb_stats[1] = id;
    window.map->release();
    if ((id & 0xffff0000u) != 0x55330000u &&
        (id & 0xffff0000u) != 0x33310000u &&
        (id & 0xffff0000u) != 0x33320000u) {
        stage(-9);
        return false;
    }
    stage(9);
    return true;
}
} // namespace

extern "C" bool qcom_dwc3_bring_up(void) {
    return zorn_usb_native() && bringUp();
}
