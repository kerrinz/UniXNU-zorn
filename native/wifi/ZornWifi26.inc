// SPDX-License-Identifier: BSD-2-Clause-Patent
// Redmi K80 (zorn, SM8650-AB) WCN7850 ("Kiwi", 17cb:1107) PCIe0 bring-up
// and Milestone 5A/5B driver harness.
// Hardware facts verified from live K80 Recovery DT + zorn-kernel gcc-pineapple.c:
//   - PCIe0: PARF 0x01c00000, PHY 0x01c06000, DBI 0x60000000, iATU 0x60001000,
//            CFG 0x60100000, MEM 0x60300000..0x63ffffff, TCSR clkref 0x01ff1100.
//   - GPIOs: WLAN_EN=16, PERST#=94, CLKREQ#=95, WAKE#=96.
//   - RPMh rails: smpc2 (950mV), smpi4 (950mV), smpc3 (950mV), smpc1 (1300mV),
//                 smpc6 (1900mV), ldob15 (1800mV), ldoc3 (1200mV) + SN7 BCM.
//   - SMMU SID: 0x1400 (RP), 0x1401 (EP); MSI: 0x17110040 SPI 768..799.
#pragma once
#include "BootResetCore.h"
#include "QcomRpmh.h"
#include "SmmuTakeover.h"
#include "ZornWifiPciePhy26.h"
#include "nw_abi.h"
#include "nw_control_endpoint.h"
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <kern/clock.h>
#include <kern/thread.h>
#include <string.h>
#ifdef ZORN_WIFI_DIAG
#include <sys/msgbuf.h>
#include "ZornClientFailure261.h"
#include "ZornApplicationObservation26.h"
#endif
#include "ZornBuildEpoch26.h"

extern "C" {
char PE_builtin_boot_args[] =
    "sched_preemption_disable_debug_mode=1 interrupt-masked-debug-mode=1 "
    "epoch=" ZORN_BUILD_EPOCH_STR " "
    "houji_native_root=1 zorn26_root=1 zorn26_installed_root_trial=1";
void _disable_preemption(void);
void _enable_preemption(void);
IOReturn zorn_adreno_init_pool(size_t bytes);
extern volatile uint32_t zorn_direct_io_coherent;
extern volatile uint32_t zorn_direct_wc_enabled;
#ifdef ZORN_WIFI_DIAG
extern unsigned int vm_page_free_count;
extern unsigned int vm_page_wire_count;
extern unsigned int vm_page_active_count;
extern unsigned int vm_page_inactive_count;
extern uint32_t zorn26_retained_ramblock_observation(uint64_t *);
extern void zorn26_vm_completed_totals264(uint64_t *);
extern void zorn26_native_gpu_irq_observation(uint32_t (&)[4]);
extern volatile uint32_t native_adreno_pool_mib;
extern volatile uint32_t native_adreno_pool_status;
extern volatile uint32_t native_adreno_pool_wc;
extern volatile uint32_t native_adreno_pool_stats[8];
extern volatile uint32_t zorn_direct_coherent_skips[4];
extern volatile uint32_t zorn_direct_wc_audit[6];
extern volatile uint32_t zorn_direct_wc_distrusted;
extern volatile uint64_t zorn_direct_submit_cost[12];
#endif
extern const uint8_t zorn_wifi_fw_amss_start[];
extern const uint8_t zorn_wifi_fw_amss_end[];
extern const uint8_t zorn_wifi_fw_m3_start[];
extern const uint8_t zorn_wifi_fw_m3_end[];
extern const uint8_t zorn_wifi_fw_board_start[];
extern const uint8_t zorn_wifi_fw_board_end[];
extern const uint8_t zorn_wifi_fw_regdb_start[];
extern const uint8_t zorn_wifi_fw_regdb_end[];
}

// [0] stage (10=WLAN_EN, 11=GDSCs, 12=clocks, 13=PARF, 14=PHY+RP, 15=PERST#,
//            16=LinkUp L0, 17=EP ID, 18=BAR0+MHI read; negative = failed step)
// [1] rails voted mask, [2] clk halt mask, [3] PHY status1 | polls<<16,
// [4] LTSSM debug0, [5] LTSSM debug1, [6] EP vendor/device (expect 0x110717cb),
// [7] BAR0 assigned, [8] MHIVER, [9] MHISTATUS, [10] BHI_EE, [11] link_ms
static volatile uint32_t zorn_wifi_stats[16];

// Lock-free SPSC log ring (wifiThread -> CDC pump)
static constexpr unsigned kWifiLogSlots = 256u;
static constexpr unsigned kWifiLogWidth = 160u;
static char gWifiLogBuf[kWifiLogSlots][kWifiLogWidth];
static volatile uint32_t gWifiLogHead = 0;
static volatile uint32_t gWifiLogTail = 0;

extern "C" void zorn_wifi_log_push(const char *line) {
    if (!line || !*line) return;
    const uint32_t head = __atomic_load_n(&gWifiLogHead, __ATOMIC_RELAXED);
    const uint32_t tail = __atomic_load_n(&gWifiLogTail, __ATOMIC_ACQUIRE);
    if (head - tail >= kWifiLogSlots) return;
    char *dst = gWifiLogBuf[head % kWifiLogSlots];
    size_t i = 0;
    for (; i + 1 < kWifiLogWidth && line[i]; ++i) {
        char c = line[i];
        dst[i] = (c == '\r' || c == '\n') ? ' ' : c;
    }
    dst[i] = '\0';
    __atomic_store_n(&gWifiLogHead, head + 1u, __ATOMIC_RELEASE);
}

static bool zorn_wifi_log_pop(char *dst, size_t cap) {
    const uint32_t tail = __atomic_load_n(&gWifiLogTail, __ATOMIC_RELAXED);
    const uint32_t head = __atomic_load_n(&gWifiLogHead, __ATOMIC_ACQUIRE);
    if (tail == head) return false;
    strlcpy(dst, gWifiLogBuf[tail % kWifiLogSlots], cap);
    __atomic_store_n(&gWifiLogTail, tail + 1u, __ATOMIC_RELEASE);
    return true;
}

namespace zorn_wifi26 {

struct Window { IOMemoryMap *map; volatile uint32_t *va; };

static bool mapWindow(Window &w, uint64_t base, uint64_t size) {
    IODeviceMemory *mem = IODeviceMemory::withRange(base, size).detach();
    w.map = mem ? mem->map(kIOMapAnywhere | kIOMapInhibitCache).detach() : nullptr;
    if (mem) mem->release();
    w.va = w.map ? reinterpret_cast<volatile uint32_t *>(w.map->getVirtualAddress()) : nullptr;
    return w.va != nullptr;
}
static void release(Window &w) {
    if (w.map) w.map->release();
    w = {};
}

constexpr uint64_t kGcc        = 0x00100000ull;
constexpr uint64_t kTlmm       = 0x0f100000ull;
constexpr uint64_t kParf       = 0x01c00000ull;
constexpr uint64_t kPhy        = 0x01c06000ull;
constexpr uint64_t kTcsrClkref = 0x01ff1000ull; // tcsrcc@1f40000 + 0xb1100
constexpr uint64_t kDbi        = 0x60000000ull;
constexpr uint64_t kAtu        = 0x60001000ull;
constexpr uint64_t kConfig     = 0x60100000ull;
constexpr uint64_t kMemBase    = 0x60300000ull;
constexpr uint64_t kMemSize    = 0x03d00000ull;

constexpr uint64_t kSpmiCore = 0x0c400000ull;
constexpr uint64_t kSpmiCnfg = 0x0c42d000ull;
constexpr uint64_t kSpmiObs  = 0x0c440000ull;
constexpr uint64_t kSpmiChn  = 0x0c500000ull;
constexpr uint32_t kSleepClkPpid = 0x0bau; // PMK8550 GPIO 3

constexpr uint64_t kRscDrv    = 0x17a20000ull;
constexpr uint32_t kRscTcs    = 0xd00u;
constexpr uint64_t kCmdDb     = 0x81c60000ull;
constexpr uint64_t kCmdDbSize = 0x20000ull;

// K80 SM8650 GCC PCIe0 registers (verified from gcc-pineapple.c + pineapple-gdsc.dtsi)
constexpr uint32_t kVote8    = 0x52008u;
constexpr uint32_t kVote0    = 0x52000u;
constexpr uint32_t kCollapse = 0x5214cu; // gcc_apcs_gdsc_vote_ctrl (syscon@15214c)
constexpr uint32_t kGdsc     = 0x6b004u;
constexpr uint32_t kPhyGdsc  = 0x6c000u;
constexpr uint32_t kPcieBcr  = 0x6b000u;
constexpr uint32_t kPhyBcr   = 0x6c01cu;
constexpr uint32_t kPipeMux  = 0x6b070u;
constexpr uint32_t kAuxRcg   = 0x6b074u;
constexpr uint32_t kRchngRcg = 0x6b058u;
constexpr uint32_t kVote8Bits = 0x7fu;
constexpr uint32_t kVote0Bits = (1u << 12) | (1u << 19) | (1u << 22);
// slv_axi, mstr_axi, cfg_ahb, aux, pipe, slv_q2a, cnoc_sf, aggre_noc, ddrss_sf, phy_rchng
static constexpr uint32_t kBranches[10] = {
    0x6b020u, 0x6b02cu, 0x6b038u, 0x6b03cu, 0x6b048u,
    0x6b01cu, 0x10058u, 0x10064u, 0x10074u, 0x6b054u,
};

// K80 GPIOs (verified from live DT)
constexpr unsigned kWlanEn = 16u;
constexpr unsigned kPerst  = 94u;
constexpr unsigned kClkReq = 95u;

// PARF / DWC offsets
constexpr uint32_t kParfSysCtrl        = 0x0000u;
constexpr uint32_t kParfPmCtrl         = 0x0020u;
constexpr uint32_t kParfPhyCtrl        = 0x0040u;
constexpr uint32_t kParfMhiClockReset  = 0x0174u;
constexpr uint32_t kParfAxiHalt        = 0x01a8u;
constexpr uint32_t kParfLtssm          = 0x01b0u;
constexpr uint32_t kParfDbiBase        = 0x0350u;
constexpr uint32_t kParfDbiBaseHi      = 0x0354u;
constexpr uint32_t kParfSlvSpace       = 0x0358u;
constexpr uint32_t kParfSlvSpaceHi     = 0x035cu;
constexpr uint32_t kParfAtuBase        = 0x0634u;
constexpr uint32_t kParfAtuBaseHi      = 0x0638u;
constexpr uint32_t kParfDeviceType     = 0x1000u;
constexpr uint32_t kSlvSpaceBytes      = 0x80000000u;
constexpr uint32_t kCommand            = 0x0004u;
constexpr uint32_t kBusNumbers         = 0x0018u;
constexpr uint32_t kPortDebug0         = 0x0728u;
constexpr uint32_t kPortDebug1         = 0x072cu;

static void setPin(volatile uint32_t *tlmm, unsigned pin, uint32_t config, int level) {
    if (level >= 0) tlmm[(pin * 0x1000u + 4u) / 4] = level ? 2u : 0u;
    tlmm[(pin * 0x1000u) / 4] = config;
    if (level >= 0) tlmm[(pin * 0x1000u + 4u) / 4] = level ? 2u : 0u;
}

static bool waitClear(volatile uint32_t *reg, uint32_t mask, unsigned tries, unsigned *used = nullptr) {
    unsigned i = 0;
    for (; i < tries && (*reg & mask); ++i) IODelay(100);
    if (used) *used = i;
    return !(*reg & mask);
}

static void pulseReset(volatile uint32_t *gcc, uint32_t bcr) {
    gcc[bcr / 4] |= 1u;
    IODelay(1000);
    gcc[bcr / 4] &= ~1u;
    IODelay(1000);
}

static void enableSleepClock() {
    Window core{}, cnfg{}, obs{}, chn{};
    if (!mapWindow(core, kSpmiCore, 0x3000) || !mapWindow(cnfg, kSpmiCnfg, 0x4000)) {
        release(core); release(cnfg); return;
    }
    br_arbiter arb{};
    arb.core = core.va; arb.cnfg = cnfg.va; arb.ee = 0;
    const uint32_t apids = core.va[BR_FEATURES / 4] & BR_FEATURES_APIDS_MASK;
    if (apids && apids <= 1024u &&
        mapWindow(obs, kSpmiObs, ((uint64_t)BR_OBS_APID_STRIDE * apids + 0xfffu) & ~0xfffull) &&
        mapWindow(chn, kSpmiChn, (uint64_t)BR_CHNL_APID_STRIDE * apids)) {
        int found = -1, owner = -1;
        for (uint32_t i = 0; i < apids; ++i) {
            const uint32_t m = core.va[(BR_APID_MAP + 4u * i) / 4];
            if (!m || ((m >> 8) & 0xfffu) != kSleepClkPpid) continue;
            const int o = (int)(cnfg.va[(BR_CNFG_OWNER + 4u * i) / 4] & 7u);
            if (found < 0 || o == 0) { found = (int)i; owner = o; }
        }
        if (found >= 0 && owner == 0) {
            uint8_t mode = 0, src = 0, en = 0;
            (void)br_read8(obs.va, &arb, found, 0x40, &mode);
            (void)br_read8(obs.va, &arb, found, 0x44, &src);
            (void)br_read8(obs.va, &arb, found, 0x46, &en);
            if (!((en & 0x80u) && (mode & 3u) == 1u && (src & 0xfu) == 2u)) {
                (void)br_write8(chn.va, found, 0x42, 5);
                (void)br_write8(chn.va, found, 0x41, 0);
                (void)br_write8(chn.va, found, 0x44, 2);
                (void)br_write8(chn.va, found, 0x40, 1);
                (void)br_write8(chn.va, found, 0x46, 0x80);
            }
            uint8_t en2 = 0, mode2 = 0, src2 = 0;
            (void)br_read8(obs.va, &arb, found, 0x40, &mode2);
            (void)br_read8(obs.va, &arb, found, 0x44, &src2);
            (void)br_read8(obs.va, &arb, found, 0x46, &en2);
            char msg[128];
            snprintf(msg, sizeof msg, "sleepclk apid=%d own=%d pre=%02x/%02x/%02x post=%02x/%02x/%02x",
                found, owner, mode, src, en, mode2, src2, en2);
            zorn_wifi_log_push(msg);
        } else {
            char msg[96];
            snprintf(msg, sizeof msg, "sleepclk skip apid=%d own=%d apids=%u", found, owner, apids);
            zorn_wifi_log_push(msg);
        }
    }
    release(chn); release(obs); release(cnfg); release(core);
}

static bool powerRails() {
    uint8_t *db = static_cast<uint8_t *>(IOMallocData(kCmdDbSize));
    if (!db) return false;
    Window dbw{}, rsc{};
    if (!mapWindow(dbw, kCmdDb, kCmdDbSize)) { IOFreeData(db, kCmdDbSize); return false; }
    for (uint64_t i = 0; i < kCmdDbSize; i += 4) {
        const uint32_t w = dbw.va[i / 4];
        memcpy(db + i, &w, 4);
    }
    release(dbw);
    if (!mapWindow(rsc, kRscDrv, 0x10000)) { IOFreeData(db, kCmdDbSize); return false; }
    volatile uint32_t *r = rsc.va;
    const QcomRscLayout layout = qcom_rsc_layout(r[0]);
    const unsigned tcs = 0;
    r[kRscTcs / 4] = 7u;
    __asm__ volatile("dsb sy" ::: "memory");
    auto send = [&](uint32_t addr, uint32_t val) {
        QcomRpmhWrite writes[16];
        const unsigned n = qcom_rpmh_active_request(&layout, tcs, &addr, &val, 1, writes, 16);
        for (unsigned i = 0; i < n; ++i) r[(kRscTcs + writes[i].offset) / 4] = writes[i].value;
        __asm__ volatile("dsb sy" ::: "memory");
        IOSleep(2);
        const unsigned m = qcom_rpmh_finish(&layout, tcs, writes, 16);
        for (unsigned i = 0; i < m; ++i) r[(kRscTcs + writes[i].offset) / 4] = writes[i].value;
    };
    struct Rail { const char *name; uint32_t mv; };
    static constexpr Rail kRails[] = {
        // K80 WCN7850 supplies (exact voltages from live DT qcom,cnss-kiwi@b0000000)
        { "ldob15", 1800u }, // vdd-wlan-io
        { "ldoc3",  1200u }, // vdd-wlan-io12
        { "smpi4",   940u }, // vdd-wlan
        { "smpc2",   976u }, // vdd-wlan-aon
        { "smpc3",   916u }, // vdd-wlan-dig
        { "smpc6",  1864u }, // vdd-wlan-rfa1
        { "smpc1",  1316u }, // vdd-wlan-rfa2
        { "ldok6",  1800u }, // vdd-wlan-ant-share
        // SM8650 PCIe0 PHY analog/PLL/QREF supplies (pineapple-pcie.dtsi)
        { "ldoe3",   912u },
        { "ldoi3",  1200u },
        { "ldoi1",   880u },
    };
    uint32_t voted = 0;
    for (unsigned i = 0; i < sizeof(kRails) / sizeof(kRails[0]); ++i) {
        QcomRpmhResource res{};
        if (qcom_cmd_db_find(db, kCmdDbSize, kRails[i].name, &res) == QcomRpmhOk && res.address) {
            voted |= (1u << i);
            send(res.address + 8u, 7u);
            send(res.address, kRails[i].mv);
            send(res.address + 4u, 1u);
        }
    }
    // Enable WCN7850 RF clock (RPMH_RF_CLK1 = "clka1" in clk-rpmh.c pineapple_rpmh_clocks)
    {
        QcomRpmhResource rfclk{};
        if (qcom_cmd_db_find(db, kCmdDbSize, "clka1", &rfclk) == QcomRpmhOk && rfclk.address) {
            send(rfclk.address + 4u, 1u);
            voted |= (1u << 17);
        }
    }
    // Vote SM8650 PCIe NoC BCM (SN4 in pineapple.c)
    QcomRpmhResource bcm{};
    if (qcom_cmd_db_find(db, kCmdDbSize, "SN4", &bcm) == QcomRpmhOk && bcm.address) {
        uint32_t vote = 0x400u;
        if (bcm.level_count >= 3u) {
            const uint64_t unit = (uint64_t)bcm.levels[0] | ((uint64_t)bcm.levels[1] << 16);
            if (unit && bcm.levels[2]) {
                const uint64_t scaled = (2000000ull * bcm.levels[2] + 15ull) / 16ull;
                const uint64_t x = (scaled * 1000ull + unit - 1ull) / unit;
                vote = x < 1u ? 1u : (x > 0x3fffu ? 0x3fffu : (uint32_t)x);
            }
        }
        send(bcm.address, (1u << 30) | (1u << 29) | (vote << 14) | vote);
        voted |= (1u << 16);
    }
    zorn_wifi_stats[1] = voted;
    release(rsc);
    IOFreeData(db, kCmdDbSize);
    return (voted & 0x7fu) != 0;
}

static void runAth12kStack(volatile uint32_t *barVa, uint32_t barBytes, volatile uint32_t *cfgVa);

static void wifiThread(void *, wait_result_t) {
    thread_set_thread_name(current_thread(), "zorn-wifi26");
    // Wait briefly so early boot / UFS / display settle cleanly
    IOSleep(3000);
    Window gcc{}, tlmm{}, parf{}, dbi{}, phy{}, atu{}, cfg{}, bar{};
    if (!mapWindow(gcc, kGcc, 0x80000) || !mapWindow(tlmm, kTlmm, 0x70000)) {
        zorn_wifi_stats[0] = (uint32_t)-1;
        release(tlmm); release(gcc); return;
    }
    volatile uint32_t *g = gcc.va;
    volatile uint32_t *t = tlmm.va;

    enableSleepClock();
    if (!powerRails()) { zorn_wifi_stats[0] = (uint32_t)-9; goto out; }
    IOSleep(20);

    // PERST# low, CLKREQ# PCIe func1, WLAN_EN toggle low -> high (16mA pull-up, 60ms power-up)
    setPin(t, kPerst,  1u | (1u << 9), 0);
    setPin(t, kClkReq, 3u | (1u << 2), -1);
    setPin(t, kWlanEn, 1u | (1u << 9), 0);
    IOSleep(150);
    setPin(t, kWlanEn, 3u | (7u << 6) | (1u << 9), 1);
    IOSleep(60);
    zorn_wifi_stats[0] = 10u;

    // Uncollapse PCIe0 and PCIe0 PHY GDSCs (bits 0 and 3 in gcc_apcs_gdsc_vote_ctrl @ 0x5214c)
    // Both have qcom,support-cfg-gdscr: POWER_UP_COMPLETE is BIT(16) at gdscr + 4.
    g[kCollapse / 4] &= ~((1u << 0) | (1u << 3));
    __asm__ volatile("dsb sy" ::: "memory");
    for (unsigned tries = 0; tries < 200; ++tries) {
        if ((g[(kGdsc + 4u) / 4] & (1u << 16)) && (g[(kPhyGdsc + 4u) / 4] & (1u << 16))) break;
        IODelay(10);
    }
    if (!((g[(kGdsc + 4u) / 4] & (1u << 16)) && (g[(kPhyGdsc + 4u) / 4] & (1u << 16)))) {
        zorn_wifi_stats[2] = (g[(kGdsc + 4u) / 4] & 0xffff0000u) | ((g[(kPhyGdsc + 4u) / 4] >> 16) & 0xffffu);
        zorn_wifi_stats[0] = (uint32_t)-11; goto out;
    }
    zorn_wifi_stats[0] = 11u;

    // Clocks: AUX (TCXO), RCHNG (GPLL0_EVEN/3), PIPE mux parked on TCXO (2), enable branches + TCSR clkref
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
        if (!mapWindow(clkref, kTcsrClkref, 0x1000)) { zorn_wifi_stats[0] = (uint32_t)-12; goto out; }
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
        zorn_wifi_stats[2] = off;
        // Ignore pipe (bit 4) and HWCG/SKIP-halt NOC branches mstr_axi (1), cnoc_sf (6), aggre_noc (7), ddrss_sf (8)
        if (off & ~((1u << 4) | (1u << 1) | (1u << 6) | (1u << 7) | (1u << 8))) {
            zorn_wifi_stats[0] = (uint32_t)-12; goto out;
        }
    }
    pulseReset(g, kPcieBcr);
    pulseReset(g, kPhyBcr);
    zorn_wifi_stats[0] = 12u;

    // PARF init
    if (!mapWindow(parf, kParf, 0x3000) || !mapWindow(dbi, kDbi, 0x1000)) {
        zorn_wifi_stats[0] = (uint32_t)-13; goto out;
    }
    {
        volatile uint32_t *f = parf.va;
        f[kParfDeviceType / 4]    = 4u;
        f[kParfPhyCtrl / 4]      &= ~1u;
        f[kParfDbiBase / 4]       = (uint32_t)kDbi;
        f[kParfDbiBaseHi / 4]     = (uint32_t)(kDbi >> 32);
        f[kParfAtuBase / 4]       = (uint32_t)kAtu;
        f[kParfAtuBaseHi / 4]     = (uint32_t)(kAtu >> 32);
        f[kParfSlvSpace / 4]      = kSlvSpaceBytes;
        f[kParfSysCtrl / 4]      &= ~(1u << 29);
        f[kParfMhiClockReset / 4]|= (1u << 4);
        f[kParfPmCtrl / 4]       &= ~(1u << 5);
        f[kParfAxiHalt / 4]      |= (1u << 31);
        __asm__ volatile("dsb sy" ::: "memory");
    }
    zorn_wifi_stats[0] = 13u;

    // K80 SM8650 QMP PCIe0 PHY init from live DT sequence
    if (!mapWindow(phy, kPhy, 0x2000)) { zorn_wifi_stats[0] = (uint32_t)-14; goto out; }
    {
        volatile uint32_t *p = phy.va;
        const size_t n = sizeof(zorn_wifi_phy::kSequence) / sizeof(zorn_wifi_phy::kSequence[0]);
        for (size_t i = 0; i < n; ++i) {
            const auto &e = zorn_wifi_phy::kSequence[i];
            if (e.offset == 0x0200u && e.value == 0u) {
                // Switch PIPE clock mux to PHY right before deasserting PHY SW_RESET
                g[kPipeMux / 4] &= ~3u;
                __asm__ volatile("dsb sy" ::: "memory");
            }
            p[e.offset / 4] = e.value;
            __asm__ volatile("dsb sy" ::: "memory");
            if (e.delay_us) IODelay(e.delay_us);
        }
        IODelay(1000);
        unsigned polls = 0;
        const bool ready = waitClear(&p[zorn_wifi_phy::kStatusOffset / 4], 1u << zorn_wifi_phy::kStatusBit, 200, &polls);
        zorn_wifi_stats[3] = (p[zorn_wifi_phy::kStatusOffset / 4] & 0xffffu) | (polls << 16);
        release(phy);
        if (!ready) { zorn_wifi_stats[0] = (uint32_t)-14; goto out; }
    }

    // SMMU SID hash table: BDF 0 -> 0x1400, BDF 0x0100 -> 0x1401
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
        __asm__ volatile("dsb sy" ::: "memory");
    }

    // Root Port setup + SM8650 PARF_CFG_BITS_3 (0x2c4) / LANE_SKEW_OFF (0x714)
    {
        volatile uint32_t *d = dbi.va;
        volatile uint32_t *f = parf.va;
        f[0x2c4 / 4] = (f[0x2c4 / 4] & ~1u) | (1u << 8);
        d[0x714 / 4] |= (1u << 5);
        d[kBusNumbers / 4] = 0x00010100u;
        d[kCommand / 4]   |= 0x6u;
        __asm__ volatile("dsb sy" ::: "memory");
    }
    zorn_wifi_stats[0] = 14u;

    // PERST# deassert + LTSSM enable
    IOSleep(100);
    setPin(t, kPerst, 1u | (1u << 9), 1);
    IODelay(1000);
    zorn_wifi_stats[0] = 15u;
    parf.va[kParfLtssm / 4] |= (1u << 8);
    __asm__ volatile("dsb sy" ::: "memory");
    {
        volatile uint32_t *d = dbi.va;
        const uint64_t t0 = mach_absolute_time();
        unsigned ms = 0;
        for (; ms < 1000u; ++ms) {
            if ((d[kPortDebug1 / 4] & (1u << 4)) && (d[kPortDebug0 / 4] & 0x3fu) == 0x11u) break;
            IOSleep(1);
        }
        uint64_t ns = 0;
        absolutetime_to_nanoseconds(mach_absolute_time() - t0, &ns);
        zorn_wifi_stats[4] = d[kPortDebug0 / 4];
        zorn_wifi_stats[5] = d[kPortDebug1 / 4];
        zorn_wifi_stats[11] = (uint32_t)(ns / 1000000ull);
        if (ms == 1000u) {
            zorn_wifi_stats[7] = parf.va[kParfLtssm / 4];
            zorn_wifi_stats[8] = d[0];
            zorn_wifi_stats[9] = (t[(kWlanEn * 0x1000u + 4u) / 4] & 0xfu) |
                                 ((t[(kPerst * 0x1000u + 4u) / 4] & 0xfu) << 4) |
                                 ((t[(kClkReq * 0x1000u + 4u) / 4] & 0xfu) << 8);
            zorn_wifi_stats[0] = (uint32_t)-16; goto out;
        }
    }
    zorn_wifi_stats[0] = 16u;

    // iATU region 0 -> Config Type 0 to Bus 1 Dev 0 -> read WCN7850 ID (expect 0x110717cb)
    if (!mapWindow(atu, kAtu, 0x1000) || !mapWindow(cfg, kConfig, 0x1000)) {
        zorn_wifi_stats[0] = (uint32_t)-17; goto out;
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
        zorn_wifi_stats[6] = id;
        zorn_wifi_stats[0] = 17u;
        if ((id & 0xffffu) != 0x17cbu) goto out;

        // iATU region 1 -> MEM window + BAR0 sizing/assignment + MHI register check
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
            zorn_wifi_stats[7] = cfg.va[0x10 / 4];
            if (mapWindow(bar, barAddr, barSize < 0x200000u ? barSize : 0x200000u)) {
                zorn_wifi_stats[0] = 18u;
                runAth12kStack(bar.va, barSize < 0x200000u ? barSize : 0x200000u, cfg.va);
            }
        }
    }
out:
    release(bar); release(cfg); release(atu); release(phy);
    release(dbi); release(parf); release(tlmm); release(gcc);
}

// ---- Milestone 5B: SMMU stream 0x1401 + <4GiB DMA Arena + Ath12kWifi ----
static constexpr uint64_t kAppsSmmu = 0x15000000ull;
static constexpr uint64_t kAppsSmmuSize = 0xd0000ull;
static constexpr uint64_t kWifiIovaBase = 0xa0000000ull;
static constexpr uint32_t kWifiArenaBytes = 64u << 20; // 64 MiB at IOVA 0xa0000000..0xa4000000
static constexpr unsigned kArenaBlocks = 16384u;

struct Arena {
    struct Block { uint32_t off, size; bool used; };
    IOBufferMemoryDescriptor *desc;
    IOMemoryMap *ucMap;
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
static volatile uint32_t gScanDone = 0;

static void cacheCleanRange(const void *ptr, size_t len) {
    const uintptr_t start = reinterpret_cast<uintptr_t>(ptr) & ~uintptr_t(63u);
    const uintptr_t end = reinterpret_cast<uintptr_t>(ptr) + len;
    for (uintptr_t p = start; p < end; p += 64u) {
        __asm__ volatile("dc civac, %0" :: "r"(p) : "memory");
    }
    __asm__ volatile("dsb sy" ::: "memory");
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
static void pPoll() {}
static void dumpSmmuFault(const char *tag);
static void pLog(int level, const char *line) {
    if (!line) return;
    if (!strncmp(line, "qrtr: data from", 15)) return;
    if (level <= 6 || (level == 7 && nw_wifi_stats.stage < 4u)) {
        static char lastLine[160];
        if (strcmp(lastLine, line) != 0) {
            strlcpy(lastLine, line, sizeof lastLine);
            zorn_wifi_log_push(line);
        }
        if (!strncmp(line, "Processing disable transition", 29)) dumpSmmuFault("pre-dis");
        if (!strncmp(line, "Image transfer failed", 21) ||
            !strncmp(line, "MHI did not load", 16) ||
            !strncmp(line, "failed to set mhi state", 23)) dumpSmmuFault("mhi");
    }
}
static void pHalt() {
    zorn_wifi_log_push("wifi: HALT called");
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
    // Allocate 64 MiB normal WBWA cached buffer; SM8650 pcie0 is hardware dma-coherent
    // (pineapple-pcie.dtsi: dma-coherent;), paired with SMMU S1 WBWA + Inner-Shareable PTEs.
    IOBufferMemoryDescriptor *d = IOBufferMemoryDescriptor::inTaskWithOptions(
        kernel_task, IOOptionBits(kIODirectionInOut) | IOOptionBits(kIOMemoryMapperNone),
        kWifiArenaBytes, 4096u).detach();
    if (!d) { zorn_wifi_log_push("arena 64M alloc failed"); return false; }
    uint8_t *va = static_cast<uint8_t *>(d->getBytesNoCopy());
    if (!va) { d->release(); zorn_wifi_log_push("arena va failed"); return false; }
    bzero(va, kWifiArenaBytes);
    cacheCleanRange(va, kWifiArenaBytes);

    // 3-level AArch64 4 KiB page tables: 1 L1 + 1 L2 + 32 L3 = 34 contiguous 4 KiB pages (136 KiB)
    constexpr uint32_t kL3Count = kWifiArenaBytes >> 21; // 32
    constexpr uint32_t kPtBytes = (2u + kL3Count) * 4096u;
    IOBufferMemoryDescriptor *pt = IOBufferMemoryDescriptor::inTaskWithOptions(
        kernel_task,
        IOOptionBits(kIODirectionInOut) | IOOptionBits(kIOMemoryPhysicallyContiguous) |
        IOOptionBits(kIOMemoryMapperNone),
        kPtBytes, 4096u).detach();
    if (!pt) { d->release(); zorn_wifi_log_push("pt alloc failed"); return false; }
    IOByteCount ptContig = 0;
    const uint64_t ptPa = pt->getPhysicalSegment(0, &ptContig, kIOMemoryMapperNone);
    uint8_t *ptVa = static_cast<uint8_t *>(pt->getBytesNoCopy());
    if (!ptPa || ptContig < kPtBytes || !ptVa) {
        pt->release(); d->release(); zorn_wifi_log_push("pt phys failed"); return false;
    }

    gArena.blocks = static_cast<Arena::Block *>(IOMallocData(kArenaBlocks * sizeof(Arena::Block)));
    if (!gArena.blocks) { pt->release(); d->release(); return false; }

    bzero(ptVa, kPtBytes);

    uint64_t *l1 = reinterpret_cast<uint64_t *>(ptVa);
    uint64_t *l2 = reinterpret_cast<uint64_t *>(ptVa + 4096u);
    const uint64_t l2Pa = ptPa + 4096u;
    // IOVA 0xa0000000: L1 index = 2; L2 index = 256..287
    l1[(kWifiIovaBase >> 30) & 0x1ffu] = l2Pa | 0x3ull;
    // Hardware dma-coherent SM8650 pcie0: MAIR0 Attr1 = 0xff (WBWA), SH = 3 (Inner Shareable), AF = 1, AP = 01 (EL0/EL1 RW), UXN|PXN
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
                zorn_wifi_log_push("arena page phys failed");
                return false;
            }
            if (m == 0 && k == 0) firstPagePa = pagePa;
            l3[k] = (pagePa & 0x0000fffffffff000ull) | kLeafFlags;
        }
    }
    cacheCleanRange(ptVa, kPtBytes);

    gArena.desc = d;
    gArena.ucMap = nullptr;
    gArena.ptDesc = pt;
    gArena.va = va;
    gArena.iova = kWifiIovaBase;
    gArena.bytes = kWifiArenaBytes;
    gArena.l1Pa = ptPa;
    gArena.page0Pa = firstPagePa;
    gArena.blocks[0] = { 4096u, kWifiArenaBytes - 4096u, false }; // page 0 = MSI target sink
    gArena.count = 1u;
    char msg[128];
    snprintf(msg, sizeof msg, "arena coh ok iova=%08llx l1=%llx p0=%llx bytes=%uM",
        (unsigned long long)gArena.iova, (unsigned long long)ptPa,
        (unsigned long long)firstPagePa, kWifiArenaBytes >> 20);
    zorn_wifi_log_push(msg);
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
    char msg[96];
    snprintf(msg, sizeof msg, "dma full want=%zu blocks=%u", n, gArena.count);
    zorn_wifi_log_push(msg);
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

static int pFwGet(const char *path, const uint8_t **data, size_t *size) {
    if (!path || !data || !size) return -1;
    const char *base = path;
    for (const char *c = path; *c; ++c) if (*c == '/') base = c + 1;
    if (!strcmp(base, "amss.bin")) {
        *data = zorn_wifi_fw_amss_start;
        *size = (size_t)(zorn_wifi_fw_amss_end - zorn_wifi_fw_amss_start);
        return 0;
    }
    if (!strcmp(base, "m3.bin")) {
        *data = zorn_wifi_fw_m3_start;
        *size = (size_t)(zorn_wifi_fw_m3_end - zorn_wifi_fw_m3_start);
        return 0;
    }
    if (!strcmp(base, "board-2.bin")) {
        *data = zorn_wifi_fw_board_start;
        *size = (size_t)(zorn_wifi_fw_board_end - zorn_wifi_fw_board_start);
        return 0;
    }
    if (!strcmp(base, "regdb.bin")) {
        *data = zorn_wifi_fw_regdb_start;
        *size = (size_t)(zorn_wifi_fw_regdb_end - zorn_wifi_fw_regdb_start);
        return 0;
    }
    if (!strcmp(base, "wlan_mac.bin")) {
        static char kMacBuf[32] = "address=028078501107\n";
        if (auto chosen = IORegistryEntry::fromPath("/chosen", gIODTPlane)) {
            if (OSData *md = OSDynamicCast(OSData, chosen->getProperty("mac-address-wifi0"))) {
                if (md->getLength() == 6) {
                    const uint8_t *m = static_cast<const uint8_t *>(md->getBytesNoCopy());
                    snprintf(kMacBuf, sizeof kMacBuf, "address=%02x%02x%02x%02x%02x%02x\n",
                        m[0], m[1], m[2], m[3], m[4], m[5]);
                }
            }
        }
        *data = reinterpret_cast<const uint8_t *>(kMacBuf);
        *size = strlen(kMacBuf);
        return 0;
    }
    return -1;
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

static void onScanDone() {
    __atomic_store_n(&gScanDone, 1u, __ATOMIC_RELEASE);
}

static unsigned gSmmuSlot = 0, gSmmuBank = 0, gSmmuCb = 0;

static void dumpSmmuFault(const char *tag) {
    Window smmu{};
    if (!mapWindow(smmu, kAppsSmmu, kAppsSmmuSize)) return;
    auto rd = [&](unsigned off) -> uint32_t { return smmu.va[off / 4]; };
    auto rd64 = [&](unsigned off) -> uint64_t {
        return *reinterpret_cast<volatile uint64_t *>(reinterpret_cast<uintptr_t>(smmu.va) + off);
    };
    const uint32_t gfsr = rd(0x48u), gfsynr0 = rd(0x50u), gfsynr1 = rd(0x54u);
    const uint64_t gfar = rd64(0x40u);
    const uint32_t cbfsr = rd(gSmmuCb + 0x58u), cbfsynr0 = rd(gSmmuCb + 0x68u);
    const uint64_t cbfar = rd64(gSmmuCb + 0x60u);
    const uint32_t sctlr = rd(gSmmuCb + 0x00u), tcr = rd(gSmmuCb + 0x30u), tcr2 = rd(gSmmuCb + 0x10u);
    const uint64_t ttbr0 = rd64(gSmmuCb + 0x20u);
    const uint32_t cbar = rd(0x1000u + 4u * gSmmuBank), cba2r = rd(0x1800u + 4u * gSmmuBank);
    const uint32_t smr = rd(0x800u + 4u * gSmmuSlot), s2cr = rd(0xc00u + 4u * gSmmuSlot);
    const uint32_t scr0 = rd(0x00u), idr0 = rd(0x20u), idr2 = rd(0x28u);
    release(smmu);
    char msg[156];
    snprintf(msg, sizeof msg, "smmu[%s] gfsr=%x gfar=%llx gsyn=%x/%x cbfsr=%x cbfar=%llx cbsyn=%x",
        tag, gfsr, (unsigned long long)gfar, gfsynr0, gfsynr1, cbfsr, (unsigned long long)cbfar, cbfsynr0);
    zorn_wifi_log_push(msg);
    snprintf(msg, sizeof msg, "smmu[%s] sctlr=%x tcr=%x tcr2=%x ttbr0=%llx cbar=%x cba2r=%x smr=%x s2cr=%x",
        tag, sctlr, tcr, tcr2, (unsigned long long)ttbr0, cbar, cba2r, smr, s2cr);
    zorn_wifi_log_push(msg);
    snprintf(msg, sizeof msg, "smmu[%s] scr0=%x idr0=%x idr2=%x", tag, scr0, idr0, idr2);
    zorn_wifi_log_push(msg);
    if (gBarVa) {
        const uint32_t mhiver = gBarVa[0x08u / 4];
        const uint32_t mhictrl = gBarVa[0x38u / 4];
        const uint32_t mhist = gBarVa[0x48u / 4];
        const uint32_t bhi = gBarVa[0x28u / 4];
        const uint32_t bhie = gBarVa[0x2cu / 4];
        const uint32_t ee = (bhi && bhi < 0x10000u) ? gBarVa[(bhi + 0x28u) / 4] : 0xffffffffu;
        const uint32_t bst = (bhi && bhi < 0x10000u) ? gBarVa[(bhi + 0x2cu) / 4] : 0xffffffffu;
        const uint32_t berr = (bhi && bhi < 0x10000u) ? gBarVa[(bhi + 0x30u) / 4] : 0xffffffffu;
        const uint32_t btx = (bhie && bhie < 0x10000u) ? gBarVa[(bhie + 0x44u) / 4] : 0xffffffffu;
        const uint32_t brx = (bhie && bhie < 0x10000u) ? gBarVa[(bhie + 0x78u) / 4] : 0xffffffffu;
        snprintf(msg, sizeof msg, "mhi[%s] ver=%x ctrl=%x st=%x bhi=%x ee=%x bst=%x err=%x bhie=%x tx=%x rx=%x",
            tag, mhiver, mhictrl, mhist, bhi, ee, bst, berr, bhie, btx, brx);
        zorn_wifi_log_push(msg);
        const uint64_t ecabap = gBarVa[0x60u / 4] | (uint64_t(gBarVa[0x64u / 4]) << 32);
        const uint32_t erdb = gBarVa[0x20u / 4];
        const uint32_t mhicfg = gBarVa[0x10u / 4];
        const uint32_t sink0 = gArena.va ? *reinterpret_cast<volatile uint32_t *>(gArena.va) : 0xdeadbeefu;
        if (gArena.va && ecabap >= gArena.iova && ecabap + 44u <= gArena.iova + gArena.bytes) {
            const uint8_t *ec = gArena.va + (ecabap - gArena.iova);
            uint64_t rbase = 0, rlen = 0, rrp = 0, rwp = 0;
            memcpy(&rbase, ec + 12, 8); memcpy(&rlen, ec + 20, 8);
            memcpy(&rrp, ec + 28, 8); memcpy(&rwp, ec + 36, 8);
            snprintf(msg, sizeof msg, "er0[%s] cfg=%x ecabap=%llx erdb=%x base=%llx len=%llx rp=%llx wp=%llx sink=%x",
                tag, mhicfg, (unsigned long long)ecabap, erdb, (unsigned long long)rbase,
                (unsigned long long)rlen, (unsigned long long)rrp, (unsigned long long)rwp, sink0);
            zorn_wifi_log_push(msg);
            if (rbase >= gArena.iova && rbase + 64u <= gArena.iova + gArena.bytes) {
                uint32_t ev[8];
                memcpy(ev, gArena.va + (rbase - gArena.iova), 32);
                snprintf(msg, sizeof msg, "ev0[%s] %08x %08x %08x %08x | %08x %08x %08x %08x",
                    tag, ev[0], ev[1], ev[2], ev[3], ev[4], ev[5], ev[6], ev[7]);
                zorn_wifi_log_push(msg);
            }
        } else {
            snprintf(msg, sizeof msg, "er0[%s] cfg=%x ecabap=%llx erdb=%x sink=%x",
                tag, mhicfg, (unsigned long long)ecabap, erdb, sink0);
            zorn_wifi_log_push(msg);
        }
    }
}

static bool setupSmmu1401() {
    Window smmu{};
    if (!mapWindow(smmu, kAppsSmmu, kAppsSmmuSize)) {
        zorn_wifi_log_push("smmu map failed");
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
        char msg[128];
        snprintf(msg, sizeof msg, "smmu plan fail: %s slot=%u bank=%u", plan.error, plan.slot, plan.bank);
        zorn_wifi_log_push(msg);
        release(smmu);
        return false;
    }
    const unsigned cb = (plan.pages + plan.bank) * 4096u;
    gSmmuSlot = plan.slot; gSmmuBank = plan.bank; gSmmuCb = cb;
    const uint32_t oas = (rd(0x28u) >> 4) & 7u;
    // Configure Stage-1 AArch64 4 KiB translation (36-bit VA matching idr2 UBS=1, L1 start, Inner-Shareable WBWA)
    // Match ArmSmmu4KContext.c: CBA2R -> CBAR -> TCR2 -> TCR (T0SZ=28 for 36-bit VA) -> TTBR0/1 -> MAIR0 -> SCTLR
    wr(cb + 0x00u, 0u); // SCTLR off
    wr(0x1800u + 4u * plan.bank, 1u); // CBA2R.VA64 = 1
    wr(0x1000u + 4u * plan.bank, 0x0001f300u); // CBAR: S1_TRANS_S2_BYPASS | MEMATTR_WB(0xf) | BPSHCFG_NSH(3)
    wr(cb + 0x10u, oas | (1u << 4) | (7u << 15)); // TCR2: PASize=oas, AS=1, SEP=7
    wr(cb + 0x30u, 28u | (1u << 8) | (1u << 10) | (3u << 12) | (1u << 23) | (1u << 31)); // TCR: TG1=4K|EPD1|SH0=IS|ORGN0=WBWA|IRGN0=WBWA|T0SZ=28 (36-bit VA)
    wr64(cb + 0x20u, gArena.l1Pa);
    wr64(cb + 0x28u, 0ull);
    wr(cb + 0x38u, 0x0000ff44u); // MAIR0: Attr0 = 0x44 (NC), Attr1 = 0xff (WBWA)
    wr(cb + 0x3cu, 0u);
    wr(cb + 0x58u, 0xffffffffu); // clear FSR
    wr(cb + 0x618u, 0u); // ARM_SMMU_CB_S1_TLBIALL
    wr(cb + 0x7f0u, 0u); // TLBSYNC
    for (unsigned t = 0; t < 1000u && (rd(cb + 0x7f4u) & 1u); ++t) IODelay(1);
    wr(cb + 0x00u, 0x127u); // SCTLR: M=1, TRE=1, AFE=1, CFRE=1, HUPCF=1
    wr(0xc00u + 4u * plan.slot, plan.bank); // S2CR -> context bank
    wr(0x800u + 4u * plan.slot, 0x80000000u | 0x1401u); // SMR: valid, SID 0x1401

    // Hardware ATOS check on IOVA 0xa0000000 (atomic 64-bit write to ATS1PR=0x800, poll ATSR=0x8f0, read PAR=0x50)
    wr64(cb + 0x800u, gArena.iova);
    for (unsigned t = 0; t < 1000u && (rd(cb + 0x8f0u) & 1u); ++t) IODelay(1);
    const uint64_t par = rd64(cb + 0x50u);
    const uint32_t sctlrRb = rd(cb + 0x00u);
    const uint32_t fsr = rd(cb + 0x58u);
    release(smmu);

    char msg[156];
    snprintf(msg, sizeof msg, "smmu s1 slot=%u bank=%u sctlr=%x par=%llx exp=%llx fsr=%x",
        plan.slot, plan.bank, sctlrRb, (unsigned long long)par, (unsigned long long)gArena.page0Pa, fsr);
    zorn_wifi_log_push(msg);
    dumpSmmuFault("init");
    return (sctlrRb & 1u) != 0;
}

}  // namespace zorn_wifi26

extern "C" volatile int32_t zorn_wpa_supplicant_stage_status;
extern "C" volatile int32_t zorn_wpa_supplicant_pid;
extern "C" volatile int32_t zorn_wifi_gestalt_unlink;
extern "C" volatile int32_t zorn_wifi_plist_err;
extern "C" char zorn_wifi_plist_dump[1024];
extern "C" volatile int32_t zorn_wifi_plist_len;
extern "C" char zorn_wifi_nif_dump[256];
extern "C" volatile int32_t zorn_wifi_nif_len;
extern "C" volatile uint32_t zorn_wifi_ready_for_supplicant = 0;
#include "ZornWifiControl26.inc"
#include "ZornWifiNet26.inc"

namespace zorn_wifi26 {

static void runAth12kStack(volatile uint32_t *barVa, uint32_t barBytes, volatile uint32_t *cfgVa) {
    gCfgVa = cfgVa;
    gBarVa = barVa;
    if (!arenaInit()) { zorn_wifi_stats[0] = (uint32_t)-19; return; }
    if (!setupSmmu1401()) { zorn_wifi_stats[0] = (uint32_t)-19; return; }
    if (!findCaps()) { zorn_wifi_log_push("findCaps failed"); zorn_wifi_stats[0] = (uint32_t)-19; return; }
    zorn_wifi_stats[0] = 19u;

    static const struct lx_platform plat = {
        pNow, pSleep, pPoll, pLog, pHalt,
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

    static const struct nw_wifi_events ev = { onScanDone, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr };
    nw_wifi_set_events(&ev);
    nw_wifi_set_platform(&plat);
    zorn_wifi_ctrl::init();

    const int rc = nw_wifi_start(&plat, &board);
    zorn_wifi_stats[10] = (uint32_t)rc;
    if (rc) {
        dumpSmmuFault("fail");
        char msg[96];
        snprintf(msg, sizeof msg, "nw_wifi_start failed rc=%d stage=%u err=%d", rc, nw_wifi_stats.stage, nw_wifi_stats.last_err);
        zorn_wifi_log_push(msg);
        zorn_wifi_stats[0] = (uint32_t)-20;
        return;
    }
    zorn_wifi_stats[0] = 20u;
    {
        char msg[96];
        snprintf(msg, sizeof msg, "nw_wifi_start ok, supplicant stage=%d", (int)zorn_wpa_supplicant_stage_status);
        zorn_wifi_log_push(msg);
    }

    bool netStarted = false;
    bool faultDumped = false;
    uint64_t startMs = pNow();
    uint64_t nextScanMs = 0;
    int lastLoggedBss = 0;
    for (uint64_t iter = 0;; ++iter) {
        const int busy = nw_wifi_step();
        zorn_wifi_net::flushRx();
        if (!faultDumped && pNow() >= startMs + 15000ull && nw_wifi_stats.stage < 4u) {
            faultDumped = true;
            dumpSmmuFault("bhi");
        }
        if ((iter & 31u) == 0u) {
            zorn_wifi_stats[8] = nw_wifi_stats.stage;
            zorn_wifi_stats[9] = nw_wifi_stats.bss_seen;
            zorn_wifi_stats[10] = (uint32_t)nw_wifi_stats.last_err;
        }
        if (!netStarted && nw_wifi_stats.stage >= 4u) {
            netStarted = true;
            struct nw_wifi_status st{};
            nw_wifi_status_get(&st);
            zorn_wifi_net::start(st.mac);
            __atomic_store_n(&zorn_wifi_ready_for_supplicant, 1u, __ATOMIC_RELEASE);
            zorn_wifi_stats[0] = 21u;
            nextScanMs = pNow() + 8000ull;
        }
        static int32_t lastSupStage = -1;
        const int32_t curSupStage = __atomic_load_n(&zorn_wpa_supplicant_stage_status, __ATOMIC_ACQUIRE);
        if (curSupStage != lastSupStage) {
            lastSupStage = curSupStage;
            char msg[128];
            snprintf(msg, sizeof msg, "supplicant spawn status=%d pid=%d nif=%d/%d wplist=%d/%d",
                (int)curSupStage, (int)zorn_wpa_supplicant_pid,
                (int)zorn_wifi_gestalt_unlink, (int)zorn_wifi_nif_len,
                (int)zorn_wifi_plist_err, (int)zorn_wifi_plist_len);
            zorn_wifi_log_push(msg);
            if (zorn_wifi_plist_len > 0) {
                static const char hx[] = "0123456789abcdef";
                for (int off = 0, part = 0; off < zorn_wifi_plist_len && part < 16; off += 48, ++part) {
                    char hex[104];
                    int o = 0;
                    for (int i = off; i < zorn_wifi_plist_len && i < off + 48; ++i) {
                        const unsigned char c = (unsigned char)zorn_wifi_plist_dump[i];
                        hex[o++] = hx[c >> 4];
                        hex[o++] = hx[c & 15];
                    }
                    hex[o] = '\0';
                    snprintf(msg, sizeof msg, "wplist_hex[%d]: %s", part, hex);
                    zorn_wifi_log_push(msg);
                }
            }
            if (zorn_wifi_nif_len > 0) {
                char txt[128];
                int o = 0;
                for (int i = 0; i < zorn_wifi_nif_len && o < 110; ++i) {
                    unsigned char c = (unsigned char)zorn_wifi_nif_dump[i];
                    if (c >= 32 && c < 127) txt[o++] = (char)c;
                    else if (o > 0 && txt[o - 1] != ' ') txt[o++] = ' ';
                }
                txt[o] = '\0';
                snprintf(msg, sizeof msg, "nif[0]: %.112s", txt);
                zorn_wifi_log_push(msg);
            }
        }
        const uint64_t now = pNow();
        if (netStarted) {
            struct nw_wifi_status st{};
            nw_wifi_status_get(&st);
            static uint32_t lastSt = 0xffffffffu;
            static int lastRes = 0x7fffffff;
            if (st.state != lastSt || st.result != lastRes) {
                const uint32_t prevSt = lastSt;
                lastSt = st.state;
                lastRes = st.result;
                char msg[128];
                snprintf(msg, sizeof msg, "wifi: sta %u->%u res=%d freq=%u sig=%d",
                    prevSt, st.state, st.result, st.freq_mhz, (int)st.signal_dbm);
                zorn_wifi_log_push(msg);
            }
        }
        static bool busyLogged = false;
        if (netStarted && !busyLogged && now >= startMs + 25000ull) {
            busyLogged = true;
            IOService *root = IOService::getServiceRoot();
            const UInt32 busyCnt = root ? root->getBusyState() : 0u;
            struct nw_wifi_status st{};
            nw_wifi_status_get(&st);
            char msg[128];
            snprintf(msg, sizeof msg, "wifi: t+25s iokit_busy=%u sta_state=%u res=%d rx=%u",
                (unsigned)busyCnt, st.state, st.result, zorn_wifi_net::gRxFrames);
            zorn_wifi_log_push(msg);
        }
        if (netStarted && now >= nextScanMs && lastLoggedBss == 0) {
            nextScanMs = now + 20000ull;
            nw_wifi_scan(nullptr, 0);
        }
        static uint64_t nextIpLogMs = 0;
        if (netStarted && now >= nextIpLogMs) {
            nextIpLogMs = now + 10000ull;
            struct nw_wifi_status st{};
            nw_wifi_status_get(&st);
            if (st.state == NW_STA_UP && zorn_wifi_net::gIf) {
                char ipStr[32] = "none";
                ifaddr_t *list = nullptr;
                if (!ifnet_get_address_list_family(zorn_wifi_net::gIf, &list, AF_INET) && list) {
                    if (list[0]) {
                        struct sockaddr_in sa{};
                        if (!ifaddr_address(list[0], reinterpret_cast<struct sockaddr *>(&sa), sizeof sa)) {
                            const uint8_t *b = reinterpret_cast<const uint8_t *>(&sa.sin_addr);
                            snprintf(ipStr, sizeof ipStr, "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
                        }
                    }
                    ifnet_free_address_list(list);
                }
                char msg[128];
                snprintf(msg, sizeof msg, "wifi: UP ssid=%.*s rssi=%d ip=%s rx=%u",
                    (int)st.ssid_len, reinterpret_cast<const char *>(st.ssid),
                    (int)st.signal_dbm, ipStr, zorn_wifi_net::gRxFrames);
                zorn_wifi_log_push(msg);
            }
        }
#ifdef ZORN_WIFI_DIAG
        static uint64_t nextSysDbgMs = 0;
        if (netStarted && now >= nextSysDbgMs) {
            nextSysDbgMs = now + 5000ull;
            uint64_t vm264[4]{};
            zorn26_vm_completed_totals264(vm264);
            uint64_t rbReads = 0;
            (void)zorn26_retained_ramblock_observation(&rbReads);
            uint32_t girq[4]{};
            zorn26_native_gpu_irq_observation(girq);
            char smsg[160];
            snprintf(smsg, sizeof smsg,
                "SYSDBG vm=%llx/%llx/%llx/%llx rb=%llx girq=%x/%x/%x/%x mem=%u/%u/%u/%uM",
                (unsigned long long)vm264[0], (unsigned long long)vm264[1],
                (unsigned long long)vm264[2], (unsigned long long)vm264[3],
                (unsigned long long)rbReads,
                girq[0], girq[1], girq[2], girq[3],
                vm_page_free_count >> 6, vm_page_active_count >> 6,
                vm_page_inactive_count >> 6, vm_page_wire_count >> 6);
            zorn_wifi_log_push(smsg);
            ZornClientFailure261 cf{};
            static uint32_t cfRound = 0;
            const uint32_t baseRound = cfRound++;
            const int hasCf = zorn_failure_snapshot261(baseRound * 3u, &cf);
            char gmsg[160];
            snprintf(gmsg, sizeof gmsg,
                "GPUDBG cf=%d p=%u f=%x c=%u r=%u rej=%u:%u:%u:%x:%u:%u:%u fail=%u:%u:%u:%x:%u:%u:%u cls=%u:%x",
                hasCf, cf.pid, cf.flags, cf.calls, cf.records,
                cf.reject.sequence, cf.reject.stage, cf.reject.reason, cf.reject.raw, cf.reject.method, cf.reject.detail0, cf.reject.detail1,
                cf.failure.sequence, cf.failure.stage, cf.failure.reason, cf.failure.raw, cf.failure.method, cf.failure.detail0, cf.failure.detail1,
                cf.closeStage, cf.closeRaw);
            zorn_wifi_log_push(gmsg);
            if (hasCf && cf.failure.sequence != 0) {
                for (uint32_t k = 1u; k < 4u; ++k) {
                    ZornClientFailure261 cf2{};
                    if (zorn_failure_snapshot261((baseRound + k) * 3u, &cf2) &&
                        cf2.id && cf2.id != cf.id && cf2.failure.sequence != 0) {
                        char fmsg[160];
                        snprintf(fmsg, sizeof fmsg,
                            "GPUDBG_F p=%u f=%x c=%u fail=%u:%u:%u:%x:%u:%u:%u cls=%u:%x",
                            cf2.pid, cf2.flags, cf2.calls,
                            cf2.failure.sequence, cf2.failure.stage, cf2.failure.reason, cf2.failure.raw,
                            cf2.failure.method, cf2.failure.detail0, cf2.failure.detail1,
                            cf2.closeStage, cf2.closeRaw);
                        zorn_wifi_log_push(fmsg);
                    }
                }
            }
            ZornApplicationObservation26 obs{};
            const int hasObs = zorn26_application_snapshot(&obs);
            uint32_t dp[16]{};
            const int hasDp = zorn26_present_snapshot245(dp) ? 1 : 0;
            char gmsg2[160];
            snprintf(gmsg2, sizeof gmsg2,
                "GPUDBG2 app=%d/%u/%x/%u/%u/%x ses=%u/%u nr=%u/%u/%u/%x/%x dp=%d/%u/%u/%u/%u/%u",
                hasObs, obs.pid, obs.flags, obs.calls, obs.method, obs.raw,
                obs.sessions, obs.sessionRejected,
                obs.nativeReturn225.sequence, obs.nativeReturn225.method, obs.nativeReturn225.stage,
                obs.nativeReturn225.runRaw, obs.nativeReturn225.externalRaw,
                hasDp, dp[0], dp[2], dp[4], dp[11], dp[12]);
            zorn_wifi_log_push(gmsg2);
            clock_sec_t calSec = 0;
            clock_usec_t calUsec = 0;
            clock_get_calendar_microtime(&calSec, &calUsec);
            char pmsg[160];
            snprintf(pmsg, sizeof pmsg,
                "POOLDBG mib=%u st=%x wc=%x s=%u/%u/%u/%u/%u/%u/%u/%u cal=%llu",
                native_adreno_pool_mib, native_adreno_pool_status, native_adreno_pool_wc,
                native_adreno_pool_stats[0], native_adreno_pool_stats[1],
                native_adreno_pool_stats[2], native_adreno_pool_stats[3],
                native_adreno_pool_stats[4], native_adreno_pool_stats[5],
                native_adreno_pool_stats[6], native_adreno_pool_stats[7],
                (unsigned long long)calSec);
            zorn_wifi_log_push(pmsg);
            char cmsg[160];
            snprintf(cmsg, sizeof cmsg,
                "COHDBG coh=%u sk=%u/%u/%u/%u wc=%u/%u/%u/%u cost=%llu:%llu/%llu:%llu/%llu:%llu/%llu:%llu",
                zorn_direct_io_coherent,
                zorn_direct_coherent_skips[0], zorn_direct_coherent_skips[1],
                zorn_direct_coherent_skips[2], zorn_direct_coherent_skips[3],
                zorn_direct_wc_audit[0], zorn_direct_wc_audit[2], zorn_direct_wc_audit[5], zorn_direct_wc_distrusted,
                (unsigned long long)(zorn_direct_submit_cost[0] ? zorn_direct_submit_cost[1] / zorn_direct_submit_cost[0] : 0ull),
                (unsigned long long)zorn_direct_submit_cost[2],
                (unsigned long long)(zorn_direct_submit_cost[3] ? zorn_direct_submit_cost[4] / zorn_direct_submit_cost[3] : 0ull),
                (unsigned long long)zorn_direct_submit_cost[5],
                (unsigned long long)(zorn_direct_submit_cost[6] ? zorn_direct_submit_cost[7] / zorn_direct_submit_cost[6] : 0ull),
                (unsigned long long)zorn_direct_submit_cost[8],
                (unsigned long long)(zorn_direct_submit_cost[9] ? zorn_direct_submit_cost[10] / zorn_direct_submit_cost[9] : 0ull),
                (unsigned long long)zorn_direct_submit_cost[11]);
            zorn_wifi_log_push(cmsg);
        }
        static uint64_t nextDmesgMs = 0;
        static int lastMsgX = -1;
        static char dline[150];
        static unsigned dlen = 0;
        if (netStarted && now >= nextDmesgMs) {
            nextDmesgMs = now + 1000ull;
            if (msgbufp && msgbufp->msg_bufc && msgbufp->msg_size > 0 && msgbufp->msg_size <= 1048576) {
                const int msz = msgbufp->msg_size;
                const int curX = msgbufp->msg_bufx;
                if (curX >= 0 && curX < msz) {
                    if (lastMsgX < 0 || lastMsgX >= msz) {
                        lastMsgX = curX;
                    } else if (lastMsgX != curX) {
                        int avail = (curX >= lastMsgX) ? (curX - lastMsgX) : (msz - lastMsgX + curX);
                        if (avail > 8192) {
                            lastMsgX = (curX + msz - 8192) % msz;
                            avail = 8192;
                            dlen = 0;
                        }
                        unsigned emitted = 0;
                        while (lastMsgX != curX && avail > 0 && emitted < 16u) {
                            const char c = msgbufp->msg_bufc[lastMsgX];
                            lastMsgX = (lastMsgX + 1) % msz;
                            --avail;
                            if (c == '\r' || c == '\n') {
                                if (dlen > 0) {
                                    dline[dlen] = '\0';
                                    auto hasSub = [](const char *s, const char *sub) -> bool {
                                        for (; *s; ++s) {
                                            const char *a = s, *b = sub;
                                            while (*a && *b && *a == *b) { ++a; ++b; }
                                            if (!*b) return true;
                                        }
                                        return false;
                                    };
                                    const bool noisy =
                                        strncmp(dline, "K80 ", 4) == 0 ||
                                        hasSub(dline, "tcp ") ||
                                        hasSub(dline, "tcp_") ||
                                        hasSub(dline, "so_gencnt") ||
                                        hasSub(dline, "rtt:") ||
                                        hasSub(dline, "flowctl:") ||
                                        hasSub(dline, "SYN ") ||
                                        hasSub(dline, "bpf") ||
                                        hasSub(dline, "rtrequest") ||
                                        hasSub(dline, "wifi-net:") ||
                                        hasSub(dline, "wifictl:") ||
                                        hasSub(dline, "triggered unnest") ||
                                        hasSub(dline, "Corpse released");
                                    if (!noisy) {
                                        char out[160];
                                        snprintf(out, sizeof out, "DMESG: %.145s", dline);
                                        zorn_wifi_log_push(out);
                                        ++emitted;
                                    }
                                    dlen = 0;
                                }
                            } else if ((unsigned char)c >= 32 && (unsigned char)c < 127) {
                                if (dlen + 1 < sizeof dline) {
                                    dline[dlen++] = c;
                                }
                            }
                        }
                    }
                }
            }
        }
#endif
        const int bssCnt = nw_wifi_bss_count();
        if (bssCnt > lastLoggedBss) {
            lastLoggedBss = bssCnt;
            zorn_wifi_stats[0] = 22u;
            for (int i = 0; i < bssCnt; ++i) {
                struct nw_bss_info b{};
                if (nw_wifi_bss_get(i, &b) != 0) continue;
                const bool isK = (b.ssid_len == 1 && b.ssid[0] == 'K');
                if (i >= 6 && !isK) continue;
                char ssid[36];
                size_t sl = b.ssid_len < 32 ? b.ssid_len : 32;
                memcpy(ssid, b.ssid, sl);
                ssid[sl] = '\0';
                char msg[156];
                snprintf(msg, sizeof msg, "SCAN[%d/%d] ssid=\"%s\" rssi=%d freq=%u caps=%04x bssid=%02x:%02x:%02x:%02x:%02x:%02x",
                    i, bssCnt, ssid, (int)b.signal_dbm, b.freq_mhz, (unsigned)b.caps,
                    b.bssid[0], b.bssid[1], b.bssid[2], b.bssid[3], b.bssid[4], b.bssid[5]);
                zorn_wifi_log_push(msg);
            }
        }
        static unsigned busyStreak = 0;
        if (!busy) {
            busyStreak = 0;
            struct nw_wifi_status st{};
            nw_wifi_status_get(&st);
            const bool active = zorn_wifi_net::gScanning || st.state >= NW_STA_SCANNING;
            IOSleep(active ? 2u : 20u);
        } else if (++busyStreak >= 8u) {
            busyStreak = 0;
            IOSleep(1u);
        }
    }
}

static uint32_t gScheduled = 0;
}  // namespace zorn_wifi26

static void zorn26_wifi_schedule() {
    uint32_t zero = 0;
    if (!__atomic_compare_exchange_n(&zorn_wifi26::gScheduled, &zero, 1u, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        return;
    zorn_direct_wc_enabled = 0u;
    zorn_direct_io_coherent = 2u;
    (void)zorn_adreno_init_pool(1024u * 1024u * 1024u); // NativeAdrenoCoherenceReadWrite (SM8650 adreno_smmu dma-coherent)
    clock_sec_t bootCalSec = 0;
    clock_usec_t bootCalUsec = 0;
    clock_get_calendar_microtime(&bootCalSec, &bootCalUsec);
    if ((uint64_t)bootCalSec < 1700000000ull) {
        clock_set_calendar_microtime((clock_sec_t)ZORN_BUILD_EPOCH_ULL, 0);
    }
    zorn_wifi_net::ensureNetworkStack();
    thread_t thread = THREAD_NULL;
    if (kernel_thread_start(zorn_wifi26::wifiThread, nullptr, &thread) == KERN_SUCCESS && thread != THREAD_NULL)
        thread_deallocate(thread);
    else
        zorn_wifi_stats[0] = (uint32_t)-7;
}
