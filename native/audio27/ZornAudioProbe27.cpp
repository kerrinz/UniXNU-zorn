// SPDX-License-Identifier: BSD-2-Clause-Patent
/*
 * Milestone 14 pure-kernel audio driver integration for Redmi K80 (zorn, SM8650-AB) on iOS 27.0.1 (24A446):
 *   1. Pure-kernel IOAudio2Device endpoints (Speaker, Receiver, HPMic) via upstream NativeIOA2Audio.
 *   2. Proven K80 SM8650 backend: GENI I2C SE7 + dual SIA9187 SmartPAs (0x6c/0x6d, GPIO 70 switch),
 *      ADSP boot + GLINK "adsp_apps" + AudioReach SPF/APM graphs, WCD9395 SoundWire mic capture.
 *   3. HARD KERNEL SAFETY CEILING: <= 30.0% full scale ([-9830, +9830]) on BOTH Speaker and Receiver.
 */
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOLocks.h>
#include <kern/clock.h>
#include <kern/sched.h>
#include <kern/thread.h>
#include <libkern/c++/OSSharedPtr.h>
#include <libkern/c++/OSString.h>
#include <mach/mach_time.h>
#include <pexpert/pexpert.h>
#include <stdarg.h>
#include <stdint.h>
#include <string.h>
#include <sys/errno.h>

#include "NativeIOA2Audio.h"
#include "NativeIOA2Core.h"

extern "C" kern_return_t kernel_thread_start_priority(thread_continue_t continuation,
                                                      void *parameter,
                                                      integer_t priority,
                                                      thread_t *new_thread);

extern "C" {
#include "GeniI2c.h"
#include "ShengGpr.h"
#include "ShengAudioReach.h"
#include "SmmuBypass.h"
#include "QcomRpmh.h"
#include "HoujiCmdDb.h"
#include "HoujiSpi.h"
#include "ZornAudioAbi.h"

extern volatile int native_gpu_addon_stage __attribute__((weak_import));
extern volatile int32_t zorn_gpu27_done __attribute__((weak_import));
extern volatile int32_t native_adsp_stats[16];
extern char native_adsp_text[96];

// ArmCpu SPI API (UniXNU/drivers/ArmCpu/ArmCpu.cpp)
IOReturn armcpu_spi_attach(uint32_t intid, bool edge, void (*handler)(void *), void *context,
                           uint32_t *readback, uint64_t *router);
uint64_t armcpu_spi_count(uint32_t intid);

bool zorn_tcs2_acquire(void) __attribute__((weak_import));
void zorn_tcs2_release(bool idle) __attribute__((weak_import));

void zorn_mpss_preflight(void);
int zorn_modem_partition(uint64_t *blocks);
void zorn_modem_status(unsigned *stage, uint32_t *result, uint32_t *sense);
int houji_adsp_preflight(void);
void houji_adsp_run(void);

typedef struct HoujiAdspChannel HoujiAdspChannel;
typedef struct {
    void (*state)(void *context, int up);
    void (*receive)(void *context, const uint8_t *data, uint32_t length);
} HoujiAdspClient;

HoujiAdspChannel *houji_adsp_channel(const char *name, uint32_t intent_size,
                                     uint32_t intent_count, int initiator,
                                     const HoujiAdspClient *client, void *context);
int houji_adsp_send(HoujiAdspChannel *channel, const void *data, uint32_t length);
void houji_adsp_kick_poll(void);
void houji_adsp_glink_fifo(uint32_t out[4]);
void houji_adsp_read_crash(void);
}
#include "ZornTcs2.h"

// Strong defaults for optional/M15 symbols so static XNU prelink has zero chained fixup imports.
extern "C" {
extern volatile int32_t houji_battery_stats[16];
#ifndef ZORN_QCOM_BASEBAND
void zorn_mpss_log_line(const char *line) {
    if (line && line[0]) {
        printf("[ZORN27] audio: %s\n", line);
    }
}
#endif

// HoujiSpi.h adapter forwarding to ArmCpu.
int houji_spi_attach(uint32_t intid, int edge, void (*handler)(void *), void *context,
                     uint32_t *readback, uint64_t *router) {
    const IOReturn rc = armcpu_spi_attach(intid, edge != 0, handler, context, readback, router);
    return (rc == kIOReturnSuccess) ? HoujiSpiOk : HoujiSpiArgument;
}
uint64_t houji_spi_count(uint32_t intid) {
    return armcpu_spi_count(intid);
}
int houji_spi_dispatch(uint32_t) {
    return HoujiSpiNotReady;
}
}

// Telemetry exported to ZornCdcConsole27.c heartbeat.
// [0] stage (1=started, 2=clocks/pins, 3=i2c_ready, 4=pa_probed, 5=modem_ok,
//            6=adsp_running, 7=glink_online, 8=spf_ready, 9=dma_mapped,
//            11=ioa2_published, 12=playing; negative on failure)
extern "C" volatile int32_t zorn_audio_stats[16] = {
    0, 0, 0, 0, -1, -1, -1, -1, 0, 0, 0, 0, 0, 0, 0, 0
};
// Shared with NativeIOA2Audio: [0] published, [1] startIO, [3] setControlValue, [5] getIOBuffer, [7] peak
extern "C" volatile int32_t zorn_audio_svc_stats[8] = {
    0, 0, 0, 0, 0, 0, 0, 0
};
extern "C" volatile uint32_t zorn_audio_ar_diag[9] = { 0 };

namespace {
constexpr uint64_t kGccBase      = 0x00100000ULL;
constexpr uint64_t kGccSize      = 0x00060000ULL;
constexpr uint64_t kTlmmBase     = 0x0f100000ULL;
constexpr uint64_t kTlmmSize     = 0x00100000ULL;
constexpr uint64_t kQup1Se7Base  = 0x00a9c000ULL;
constexpr uint64_t kQup1Se7Size  = 0x00004000ULL;
constexpr uint64_t kAppsSmmuBase = 0x15000000ULL;
constexpr uint64_t kAppsSmmuSize = 0x00200000ULL;

constexpr uint32_t kVote1Reg   = 0x52008u;
constexpr uint32_t kVote1Bits  = (1u << 18) | (1u << 19) | (1u << 20) | (1u << 21);
constexpr uint32_t kVote2Reg   = 0x52010u;
constexpr uint32_t kVote2BitS7 = (1u << 16);
constexpr uint32_t kHaltWrap1[] = { 0x23154u, 0x23144u, 0x2313cu, 0x23140u, 0x18764u };
constexpr uint32_t kS7RcgCmd   = 0x18770u;
constexpr uint32_t kS7RcgCfg   = 0x18774u;
constexpr uint32_t kS7DfsCmd   = 0x18784u;

constexpr unsigned kPinI2cSda  = 60u;
constexpr unsigned kPinI2cScl  = 61u;
constexpr unsigned kPinSpkSw   = 70u;
constexpr unsigned kPinRstR    = 85u;
constexpr unsigned kPinRstL    = 111u;
constexpr unsigned kTdmPins[]  = { 121u, 122u, 123u, 124u };

constexpr uint32_t kClkCfg400k      = (2u << 4) | 1u;
constexpr uint32_t kSclCounters400k = (5u << 20) | (11u << 10) | 22u;
constexpr uint32_t kAudioPort       = 0x2001u;

struct Region {
    OSSharedPtr<IOMemoryMap> map;
    uintptr_t va = 0;
};

volatile int32_t gPaRebootReady = 0;
volatile int32_t gPaRebootMuted = 0;
volatile int32_t gScheduled = 0;
uintptr_t gRebootSeVa = 0;
uintptr_t gRebootTlmmVa = 0;

volatile uint32_t gVoiceWant = 0;
volatile uint32_t gVoiceSub = 0;
volatile uint32_t gVoiceCallId = 0;
volatile uint32_t gVoiceCallState = 0;

int noopActuatorStart(void *) { return 0; }
void noopActuatorReset(void *) {}
void noopActuatorEnqueue(void *, uint8_t) {}
void noopActuatorCancel(void *) {}
const NativeIOA2ActuatorOps kNoopActuatorOps = {
    nullptr,
    noopActuatorStart,
    noopActuatorReset,
    noopActuatorEnqueue,
    noopActuatorCancel,
};

void audioLog(const char *fmt, ...) {
    char buf[192];
    va_list ap;
    va_start(ap, fmt);
    const int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n <= 0) return;
    printf("[ZORN27] %s\n", buf);
}

uint64_t nowMs() {
    uint64_t ns = 0;
    absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
    return ns / 1000000ULL;
}

uint64_t detectTimebaseHz() {
    mach_timebase_info_data_t mti = {};
    clock_timebase_info(&mti);
    return (mti.numer != 0u) ? ((1000000000ULL * mti.denom) / mti.numer) : 24000000ULL;
}

bool mapRegionMode(uint64_t phys, uint64_t size, IOOptionBits cacheMode, Region &out) {
    IODeviceMemory *mem = IODeviceMemory::withRange(phys, size);
    if (!mem) return false;
    out.map = OSSharedPtr<IOMemoryMap>(mem->map(kIOMapAnywhere | cacheMode), OSNoRetain);
    mem->release();
    out.va = out.map ? static_cast<uintptr_t>(out.map->getVirtualAddress()) : 0;
    return out.va != 0;
}

bool mapRegion(uint64_t phys, uint64_t size, Region &out) {
    return mapRegionMode(phys, size, kIOMapInhibitCache, out);
}

bool mapRegionWc(uint64_t phys, uint64_t size, Region &out) {
    return mapRegionMode(phys, size, kIOMapWriteCombineCache, out);
}

// Single non-writeback ldr/str inline asm required under Gunyah Stage-2 MMIO trap emulation.
uint32_t rd32(uintptr_t base, uint32_t reg) {
    uint32_t v;
    const uintptr_t addr = base + reg;
    __asm__ volatile("ldr %w0, [%1]" : "=r"(v) : "r"(addr) : "memory");
    return v;
}

void wr32(uintptr_t base, uint32_t reg, uint32_t val) {
    const uintptr_t addr = base + reg;
    __asm__ volatile("str %w0, [%1]\n\tdsb sy" :: "r"(val), "r"(addr) : "memory");
}

uint32_t geniIoRd(void *ctx, uint32_t reg) {
    return rd32(reinterpret_cast<uintptr_t>(ctx), reg);
}

void geniIoWr(void *ctx, uint32_t reg, uint32_t val) {
    wr32(reinterpret_cast<uintptr_t>(ctx), reg, val);
}

void setStage(int32_t st, int32_t err = 0) {
    if (err) zorn_audio_stats[1] = err;
    zorn_audio_stats[0] = st;
}

void cfgTlmmGpioOut(uintptr_t tlmm, unsigned pin, int level) {
    const uint32_t ctl = pin * 0x1000u;
    wr32(tlmm, ctl + 4u, level ? 2u : 0u);
    wr32(tlmm, ctl, (2u << 6) | (1u << 9));
    wr32(tlmm, ctl + 4u, level ? 2u : 0u);
}

bool setupClocksAndPins(const Region &gcc, const Region &tlmm) {
    wr32(tlmm.va, kPinI2cSda * 0x1000u, (1u << 2) | 3u);
    wr32(tlmm.va, kPinI2cScl * 0x1000u, (1u << 2) | 3u);
    for (unsigned pin : kTdmPins) {
        wr32(tlmm.va, pin * 0x1000u, (1u << 2) | (3u << 6));
    }
    cfgTlmmGpioOut(tlmm.va, kPinSpkSw, 0);
    cfgTlmmGpioOut(tlmm.va, kPinRstL, 0);
    cfgTlmmGpioOut(tlmm.va, kPinRstR, 0);
    IOSleep(2);

    wr32(gcc.va, kVote1Reg, rd32(gcc.va, kVote1Reg) | kVote1Bits);
    wr32(gcc.va, kVote2Reg, rd32(gcc.va, kVote2Reg) | kVote2BitS7);

    bool clksUp = false;
    for (unsigned i = 0; i < 500 && !clksUp; ++i) {
        clksUp = true;
        for (uint32_t reg : kHaltWrap1) {
            const uint32_t v = rd32(gcc.va, reg);
            if ((v & (1u << 31)) && !(v & 2u)) {
                clksUp = false;
                break;
            }
        }
        if (!clksUp) IODelay(100);
    }
    if (!clksUp) return false;

    if ((rd32(gcc.va, kS7RcgCmd) & (1u << 31)) && !(rd32(gcc.va, kS7DfsCmd) & 1u)) {
        wr32(gcc.va, kS7RcgCfg, 0u);
        wr32(gcc.va, kS7RcgCmd, 1u);
        for (unsigned i = 0; i < 100 && (rd32(gcc.va, kS7RcgCmd) & 1u); ++i) {
            IODelay(10);
        }
    }
    return true;
}

uint32_t findDfs19MHzLevel(uintptr_t gccBase, uint32_t rcgBase) {
    for (uint32_t l = 0; l < 8u; ++l) {
        const uint32_t cfg = rd32(gccBase, rcgBase + 0x1cu + 4u * l);
        const uint32_t m = rd32(gccBase, rcgBase + 0x5cu + 4u * l);
        const uint32_t n = rd32(gccBase, rcgBase + 0x9cu + 4u * l);
        const unsigned src = (cfg >> 8) & 7u;
        const unsigned mode = (cfg >> 12) & 3u;
        const unsigned hid = cfg & 0x1fu;
        uint64_t rate = (src == 0) ? 19200000ULL : (src == 1) ? 600000000ULL : (src == 6) ? 300000000ULL : 0ULL;
        if (hid) rate = (rate * 2ULL) / (hid + 1u);
        if (mode) {
            const uint32_t mv = m & 0xffffu;
            const uint32_t nv = ((~n) & 0xffffu) + mv;
            if (nv) rate = (rate * mv) / nv;
        }
        if (rate == 19200000ULL) return l;
    }
    return 0u;
}

bool prepareI2c(const Region &gcc, const Region &se, GeniI2c &geni) {
    const uint32_t seCfgVal = rd32(se.va, GENI_CLK_CFG);
    const uint32_t sclVal = rd32(se.va, GENI_SCL_COUNTERS);
    if (!(seCfgVal & 1u) || !sclVal) {
        const uint32_t level = findDfs19MHzLevel(gcc.va, kS7RcgCmd);
        wr32(se.va, 0x28u, rd32(se.va, 0x28u) | 0x7fu);
        wr32(se.va, 0xe30u, rd32(se.va, 0xe30u) | 0xfu);
        wr32(se.va, 0x24u, 0x7fu);
        wr32(se.va, 0x20u, 1u);
        wr32(se.va, 0xe18u, 0u);
        wr32(se.va, 0x7cu, level);
        wr32(se.va, GENI_CLK_CFG, kClkCfg400k);
        wr32(se.va, GENI_SCL_COUNTERS, kSclCounters400k);
    }
    const GeniIo io = { geniIoRd, geniIoWr, reinterpret_cast<void *>(se.va) };
    uint32_t preparedCfg = 0;
    const int rc = geni_i2c_prepare(&geni, &io, 0x6cu, &preparedCfg);
    zorn_audio_stats[2] = static_cast<int32_t>(preparedCfg);
    return rc == 0;
}

bool i2cReadReg8(GeniI2c *g, uint8_t addr, uint8_t reg, uint8_t *outVal) {
    g->address = addr;
    if (geni_i2c_start_read(g, reg) != 0) return false;
    int res = GeniPending;
    for (unsigned ms = 0; ms < 20 && res == GeniPending; ++ms) {
        IOSleep(1);
        res = geni_i2c_poll(g);
    }
    if (res == GeniPending) res = geni_i2c_timeout(g);
    if (res != GeniDone) {
        if (g->error_status) zorn_audio_stats[14] = static_cast<int32_t>(g->error_status);
        return false;
    }
    *outVal = g->data;
    return true;
}

bool i2cWriteBytes(GeniI2c *g, uint8_t addr, const uint8_t *bytes, unsigned count) {
    g->address = addr;
    if (geni_i2c_start_write_bytes(g, bytes, count) != 0) return false;
    int res = GeniPending;
    for (unsigned ms = 0; ms < 25 && res == GeniPending; ++ms) {
        IOSleep(1);
        res = geni_i2c_poll(g);
    }
    if (res == GeniPending) res = geni_i2c_timeout(g);
    if (res != GeniDone) {
        if (g->error_status) zorn_audio_stats[14] = static_cast<int32_t>(g->error_status);
        return false;
    }
    return true;
}

bool i2cWriteBytesNoSleep(GeniI2c *g, uint8_t addr, const uint8_t *bytes, unsigned count) {
    g->address = addr;
    if (geni_i2c_start_write_bytes(g, bytes, count) != 0) return false;
    int res = GeniPending;
    for (unsigned us = 0; us < 25000 && res == GeniPending; us += 50) {
        IODelay(50);
        res = geni_i2c_poll(g);
    }
    if (res == GeniPending) res = geni_i2c_timeout(g);
    return res == GeniDone;
}

bool sia9187Write16(GeniI2c *g, uint8_t addr, uint8_t reg, uint16_t val) {
    const uint8_t pkt[3] = { reg, static_cast<uint8_t>(val >> 8), static_cast<uint8_t>(val & 0xffu) };
    return i2cWriteBytes(g, addr, pkt, 3u);
}

bool sia9187Read16(GeniI2c *g, uint8_t addr, uint8_t reg, uint16_t *outVal) {
    g->address = addr;
    if (geni_i2c_start_read_bytes(g, &reg, 1u, 2u) != 0) return false;
    int res = GeniPending;
    for (unsigned ms = 0; ms < 25 && res == GeniPending; ++ms) {
        IOSleep(1);
        res = geni_i2c_poll(g);
    }
    if (res == GeniPending) res = geni_i2c_timeout(g);
    if (res != GeniDone) {
        if (g->error_status) zorn_audio_stats[14] = static_cast<int32_t>(g->error_status);
        return false;
    }
    const uint16_t hi = static_cast<uint16_t>(g->rx & 0xffu);
    const uint16_t lo = static_cast<uint16_t>((g->rx >> 8) & 0xffu);
    *outVal = static_cast<uint16_t>((hi << 8) | lo);
    return true;
}

bool sia9187PowerOn(GeniI2c *g, uint8_t addr, bool isRight) {
    if (__atomic_load_n(&gPaRebootMuted, __ATOMIC_ACQUIRE)) return false;
    struct RegVal { uint8_t reg; uint16_t val; };
    const RegVal scene0[] = {
        { 0x17u, 0x0418u }, { 0x18u, 0x1ab3u }, { 0x19u, 0x3e28u }, { 0x1au, 0x6c00u },
        { 0x1bu, 0x83eeu }, { 0x1du, 0xee80u }, { 0x1eu, 0x8000u }, { 0x20u, 0x8122u },
        { 0x23u, 0x0288u }, { 0x24u, 0x4800u }, { 0x25u, 0x0800u }, { 0x27u, 0x0004u },
        { 0x28u, 0x2408u }, { 0x29u, 0x6000u }, { 0x2au, 0x9664u },
        { 0x2bu, static_cast<uint16_t>(isRight ? 0x90f0u : 0x910au) },
        { 0x2cu, 0x0014u }, { 0x2du, 0x12fcu }, { 0x2eu, 0xc4bfu }, { 0x2fu, 0x0000u },
    };
    for (const auto &rv : scene0) {
        if (!sia9187Write16(g, addr, rv.reg, rv.val)) return false;
    }
    const RegVal startup[] = {
        { 0x09u, 0xffffu },
        { 0x14u, 0xa3c8u },
        { 0x15u, static_cast<uint16_t>(isRight ? 0x0b0bu : 0x0a0au) },
        { 0x16u, 0x101bu },
        { 0x12u, 0x9d60u },
        { 0x13u, 0x0384u },
        { 0x17u, 0x0418u },
    };
    for (const auto &rv : startup) {
        if (!sia9187Write16(g, addr, rv.reg, rv.val)) return false;
    }
    return true;
}

void sia9187PowerOff(GeniI2c *g, uint8_t addr) {
    (void)sia9187Write16(g, addr, 0x13u, 0x0381u);
    IOSleep(2);
}

uint32_t smmuIoRd(void *ctx, unsigned offset) {
    return rd32(reinterpret_cast<uintptr_t>(ctx), offset);
}

void smmuIoWr(void *ctx, unsigned offset, uint32_t value) {
    wr32(reinterpret_cast<uintptr_t>(ctx), offset, value);
}

extern "C" bool zorn_apps_config_begin(void);
extern "C" void zorn_apps_config_end(void);

bool setupAudioSmmuBypass(uint64_t dmaPa, uint32_t dmaBytes) {
    Region smmu{};
    if (!mapRegion(kAppsSmmuBase, kAppsSmmuSize, smmu)) return false;

    const struct smmu_io io = { reinterpret_cast<void *>(smmu.va), smmuIoRd, smmuIoWr };
    static constexpr uint16_t kAudioStreams[] = { 0x1001u, 0x1081u, 0x1061u };

    for (unsigned i = 0; i < 3u; ++i) {
        const struct smmu_plan plan = smmu_plan_bypass(&io, kAudioStreams[i], dmaPa, dmaBytes);
        const char *err = plan.error ? plan.error : smmu_configure_bypass(&io, &plan, kAudioStreams[i]);
        if (err) {
            zorn_audio_stats[4] = static_cast<int32_t>(0xbad00000u | (i << 16) | (plan.bank & 0xffu));
            return false;
        }
        if (i == 0u) {
            zorn_audio_stats[4] = static_cast<int32_t>(rd32(smmu.va, 0xc00u + 4u * plan.slot));
            zorn_audio_stats[5] = static_cast<int32_t>(rd32(smmu.va, 0x800u + 4u * plan.slot));
        }
    }
    return true;
}

int32_t dumpFirstNonZeroRegs(GeniI2c *g, uint8_t addr) {
    bool anyAck = false;
    uint32_t packed = 0;
    unsigned found = 0;
    for (uint8_t r = 0; r < 0x20u; ++r) {
        uint8_t v = 0;
        if (!i2cReadReg8(g, addr, r, &v)) {
            if (!anyAck) return -1;
            continue;
        }
        anyAck = true;
        if (v != 0 && found < 2u) {
            const uint32_t pair = (static_cast<uint32_t>(r) << 8) | v;
            packed |= pair << (found == 0u ? 16u : 0u);
            ++found;
        }
    }
    return anyAck ? static_cast<int32_t>(packed) : -1;
}

void probeSmartPas(const Region &tlmm, GeniI2c *geni) {
    cfgTlmmGpioOut(tlmm.va, kPinSpkSw, 0);
    cfgTlmmGpioOut(tlmm.va, kPinRstL, 0);
    cfgTlmmGpioOut(tlmm.va, kPinRstR, 0);
    IOSleep(5);

    const int32_t regsL = dumpFirstNonZeroRegs(geni, 0x6cu);
    const int32_t regsR = dumpFirstNonZeroRegs(geni, 0x6du);
    int32_t mask = 0;
    if (regsL != -1) mask |= (1 << 0);
    if (regsR != -1) mask |= (1 << 1);

    zorn_audio_stats[3] = mask;
    zorn_audio_stats[6] = regsL;
    zorn_audio_stats[7] = regsR;
}

struct SpfContext {
    IOLock *lock;
    GprSpfProbe spf;
    volatile int32_t online;
    volatile int32_t spfDone;
    uint32_t nextToken;
    uint32_t waitToken;
    uint32_t waitOpcode;
    bool waiting;
    bool gotReply;
    ArAnswer lastAns;
    volatile uint32_t writeDoneCount;
    uint64_t lastWriteDoneHost;
    uint32_t pacedStreak;
    uint64_t pacedMinTicks;
    volatile uint32_t wakeSeq;
    struct ReadDone { uint64_t address; uint32_t data_bytes, offset, status, token; };
    ReadDone reads[4];
    uint32_t readHead;
    uint32_t readTail;
};

SpfContext *gSpfCtx = nullptr;
HoujiAdspChannel *gAdspCh = nullptr;

void wakeAudioLoop() {
    SpfContext *sc = __atomic_load_n(&gSpfCtx, __ATOMIC_ACQUIRE);
    if (!sc) return;
    __atomic_fetch_add(&sc->wakeSeq, 1u, __ATOMIC_ACQ_REL);
    thread_wakeup(reinterpret_cast<event_t>(sc));
}

void onEndpointActiveCb(void *, uint32_t, bool) {
    wakeAudioLoop();
}

void adspStateCb(void *ctx, int up) {
    SpfContext *sc = static_cast<SpfContext *>(ctx);
    IOLockLock(sc->lock);
    sc->online = up ? 1 : 0;
    zorn_audio_stats[11] = sc->online;
    thread_wakeup(reinterpret_cast<event_t>(sc));
    IOLockUnlock(sc->lock);
}

void adspRecvCb(void *ctx, const uint8_t *data, uint32_t length) {
    const uint64_t rxHost = mach_absolute_time();
    SpfContext *sc = static_cast<SpfContext *>(ctx);
    bool doWake = false;
    IOLockLock(sc->lock);
    if (sc->spfDone == 0) {
        zorn_audio_stats[13] = zorn_audio_stats[13] + 1;
        const int r = gpr_spf_receive(&sc->spf, data, length);
        if (r == SpfIsReady || r == SpfDone) {
            sc->spfDone = (r == SpfIsReady) ? 1 : -1;
            zorn_audio_stats[12] = (r == SpfIsReady) ? 1 : 0;
            doWake = true;
        }
    } else if (sc->spfDone == 1) {
        ArAnswer ans{};
        if (ar_parse(data, length, &ans) >= ArUnknown) {
            zorn_audio_ar_diag[0] = zorn_audio_ar_diag[0] + 1u;
            zorn_audio_ar_diag[1] = ans.opcode;
            zorn_audio_ar_diag[2] = ans.token;
            zorn_audio_ar_diag[3] = ans.result_opcode;
            zorn_audio_ar_diag[4] = ans.status;
            if (ans.opcode == AR_OP_WRITE_DONE) {
                sc->writeDoneCount = sc->writeDoneCount + 1u;
                zorn_audio_stats[13] = static_cast<int32_t>(sc->writeDoneCount);
                if (sc->lastWriteDoneHost != 0ULL && rxHost >= sc->lastWriteDoneHost &&
                    (rxHost - sc->lastWriteDoneHost) >= sc->pacedMinTicks) {
                    if (sc->pacedStreak < 8u) ++sc->pacedStreak;
                } else if (sc->lastWriteDoneHost != 0ULL) {
                    sc->pacedStreak = 0u;
                }
                sc->lastWriteDoneHost = rxHost;
                doWake = true;
            } else if (ans.opcode == AR_OP_READ_DONE) {
                if (sc->readHead - sc->readTail < 4u) {
                    SpfContext::ReadDone &rd = sc->reads[sc->readHead % 4u];
                    rd.address = ans.address;
                    rd.data_bytes = ans.data_bytes;
                    rd.offset = ans.offset;
                    rd.status = ans.status;
                    rd.token = ans.token;
                    sc->readHead++;
                }
                doWake = true;
            }
            const bool matchTok = (ans.token == sc->waitToken);
            const bool matchBasic = (ans.opcode == GPR_OP_BASIC_RESULT && sc->waitOpcode != 0u && ans.result_opcode == sc->waitOpcode);
            const bool matchMap = (ans.opcode == AR_OP_MEM_MAP_DONE && sc->waitOpcode == AR_OP_MEM_MAP);
            const bool matchSpf = (ans.opcode == GPR_OP_APM_SPF_STATE && sc->waitOpcode == GPR_OP_APM_SPF_STATE);
            const bool matchPrm = ((ans.opcode == AR_OP_PRM_REQUEST_DONE && sc->waitOpcode == AR_OP_PRM_REQUEST) ||
                                   (ans.opcode == AR_OP_PRM_RELEASE_DONE && sc->waitOpcode == AR_OP_PRM_RELEASE));
            if (sc->waiting && (matchTok || matchBasic || matchMap || matchSpf || matchPrm)) {
                sc->lastAns = ans;
                sc->gotReply = true;
                sc->waiting = false;
                doWake = true;
            }
        }
    }
    if (doWake) thread_wakeup(reinterpret_cast<event_t>(sc));
    IOLockUnlock(sc->lock);
}

bool sendArCmd(HoujiAdspChannel *ch, SpfContext *sc, const uint8_t *pkt, uint32_t len,
               uint32_t token, uint32_t expectedOpcode, int expectedKind, ArAnswer *outAns,
               int32_t *outErr, uint32_t timeoutMs = 2000u) {
    if (!len) {
        if (outErr) *outErr = -EINVAL;
        return false;
    }
    zorn_audio_ar_diag[5] = token;
    IOLockLock(sc->lock);
    sc->waitToken = token;
    sc->waitOpcode = expectedOpcode;
    sc->gotReply = false;
    sc->waiting = true;
    IOLockUnlock(sc->lock);

    const int rc = houji_adsp_send(ch, pkt, len);
    if (rc != 0) {
        IOLockLock(sc->lock);
        sc->waiting = false;
        IOLockUnlock(sc->lock);
        if (outErr) *outErr = rc;
        return false;
    }

    ArAnswer ans{};
    bool got = false;
    const unsigned iters = (timeoutMs + 1u) / 2u;
    for (unsigned i = 0; i < iters; ++i) {
        IOLockLock(sc->lock);
        got = sc->gotReply;
        if (got) ans = sc->lastAns;
        IOLockUnlock(sc->lock);
        if (got) break;
        if ((i % 10u) == 0u) houji_adsp_kick_poll();
        IOSleep(2);
    }
    if (!got) {
        IOLockLock(sc->lock);
        sc->waiting = false;
        IOLockUnlock(sc->lock);
        houji_adsp_read_crash();
        uint32_t fifo[4] = {};
        houji_adsp_glink_fifo(fifo);
        static uint32_t toLogs = 0u;
        if (toLogs < 8u) {
            ++toLogs;
            audioLog("audio ar timeout: op=0x%x tok=%u st=%d irq=%d smp2p=0x%x rx=%d tx=%d ch=0x%x fifo=%x/%x:%x/%x diag=%u/%x/%u/%x/%x txt=%s",
                     expectedOpcode, token,
                     native_adsp_stats[0], native_adsp_stats[2], static_cast<unsigned>(native_adsp_stats[3]),
                     native_adsp_stats[9], native_adsp_stats[10], static_cast<unsigned>(native_adsp_stats[11]),
                     fifo[0], fifo[1], fifo[2], fifo[3],
                     zorn_audio_ar_diag[0], zorn_audio_ar_diag[1], zorn_audio_ar_diag[2],
                     zorn_audio_ar_diag[3], zorn_audio_ar_diag[4],
                     native_adsp_text[0] ? native_adsp_text : "-");
        }
        if (outErr) *outErr = -ETIMEDOUT;
        return false;
    }
    if (outAns) *outAns = ans;
    if (ans.opcode == GPR_OP_BASIC_RESULT) {
        if (ans.status != 0u) {
            if (outErr) *outErr = static_cast<int32_t>(ans.status);
            return false;
        }
        return expectedKind == ArBasicResult;
    }
    if (expectedKind == ArMapped && ans.opcode == AR_OP_MEM_MAP_DONE && ans.handle != 0u) {
        return true;
    }
    if (expectedKind == ArPrmDone &&
        (ans.opcode == AR_OP_PRM_REQUEST_DONE || ans.opcode == AR_OP_PRM_RELEASE_DONE)) {
        if (ans.status != 0u) {
            if (outErr) *outErr = static_cast<int32_t>(ans.status);
            return false;
        }
        return true;
    }
    if (expectedKind == ArFrameworkState && ans.opcode == GPR_OP_APM_SPF_STATE && ans.status == 1u) {
        return true;
    }
    if (outErr) *outErr = static_cast<int32_t>(ans.opcode ? ans.opcode : EPROTO);
    return false;
}

void adspRunnerThread(void *, wait_result_t) {
    houji_adsp_run();
    thread_terminate(current_thread());
}

void mirrorAdspStats() {
    zorn_audio_stats[9] = native_adsp_stats[0];
    zorn_audio_stats[10] = native_adsp_stats[1];
    zorn_audio_stats[15] = native_adsp_stats[8];
}

void bringupAdspAndSpf() {
    uint64_t blocks = 0;
    bool gotModem = false;
    for (unsigned i = 0; i < 60 && !gotModem; ++i) {
        if (zorn_modem_partition(&blocks)) gotModem = true;
        else IOSleep(250);
    }
    zorn_audio_stats[8] = static_cast<int32_t>(blocks);
    if (!gotModem) {
        unsigned mstage = 0;
        uint32_t mres = 0, msense = 0;
        zorn_modem_status(&mstage, &mres, &msense);
        const int32_t packedErr = static_cast<int32_t>((mstage << 24) | (mres & 0xffffffu));
        setStage(-5, packedErr ? packedErr : -ENOENT);
        return;
    }
    setStage(5);

    if (!houji_adsp_preflight()) {
        setStage(-6, -EIO);
        return;
    }
    thread_t adspTh = THREAD_NULL;
    if (kernel_thread_start_priority(adspRunnerThread, nullptr, MAXPRI_KERNEL, &adspTh) != KERN_SUCCESS) {
        setStage(-6, -ENOMEM);
        return;
    }
    thread_deallocate(adspTh);

    for (unsigned i = 0; i < 150; ++i) {
        mirrorAdspStats();
        if (native_adsp_stats[0] >= 11 || native_adsp_stats[0] < 0) break;
        IOSleep(100);
    }
    mirrorAdspStats();
    if (native_adsp_stats[0] < 11) {
        setStage(-6, native_adsp_stats[1] ? native_adsp_stats[1] : -ETIMEDOUT);
        return;
    }
    setStage(6);
    mirrorAdspStats();

    SpfContext *sc = gSpfCtx;
    HoujiAdspChannel *ch = gAdspCh;
    if (!sc || !ch) {
        setStage(-7, -ENOMEM);
        return;
    }

    for (unsigned i = 0; i < 80 && !sc->online; ++i) {
        IOSleep(100);
    }
    mirrorAdspStats();
    if (!sc->online) {
        zorn_audio_stats[11] = (native_adsp_stats[11] << 8);
        setStage(-7, -ETIMEDOUT);
        return;
    }
    setStage(7);
    mirrorAdspStats();
    IOSleep(300);

    uint8_t pkt[GPR_HEADER_BYTES];
    for (unsigned attempt = 0; attempt < 10 && sc->spfDone == 0; ++attempt) {
        IOLockLock(sc->lock);
        const uint32_t len = gpr_spf_next(&sc->spf, pkt);
        IOLockUnlock(sc->lock);
        if (len) {
            (void)houji_adsp_send(ch, pkt, len);
        }
        for (unsigned w = 0; w < 6 && sc->spfDone == 0; ++w) {
            IOSleep(50);
        }
        if (sc->spfDone == 0) {
            IOLockLock(sc->lock);
            const int tr = gpr_spf_timeout(&sc->spf);
            IOLockUnlock(sc->lock);
            if (tr == SpfDone) break;
        }
    }
    mirrorAdspStats();
    if (sc->spfDone != 1) {
        setStage(-8, static_cast<int32_t>(sc->spf.last_status ? sc->spf.last_status : ETIMEDOUT));
        return;
    }
    setStage(8);
}

static inline int32_t clampSafety30(int32_t s, int32_t maxAbs) {
    if (s > maxAbs) return maxAbs;
    if (s < -maxAbs) return -maxAbs;
    return s;
}

void runAudioServiceLoop(const Region &gcc, const Region &tlmm, const Region &se, GeniI2c *geni) {
    SpfContext *sc = gSpfCtx;
    HoujiAdspChannel *ch = gAdspCh;
    if (!sc || !ch || sc->spfDone != 1) return;

    // 48 KiB contiguous DMA window:
    //   0x0000..0x7800: 8 playback slots (3840 B each inside 0x0000..0x8000)
    //   0x8000..0xa000: 2 mic capture slots (4096 B each)
    //   0xa000..0xc000: 8 KiB OOB APM scratch
    constexpr uint64_t kAudioDmaPhys = 0xd0000000ULL;
    constexpr uint32_t kCapOffset = 32768u;
    constexpr uint32_t kOobOffset = 40960u;
    constexpr uint32_t kBufBytes = 49152u;
    constexpr unsigned kSlots = 8u;
    constexpr unsigned kInFlight = 6u;
    constexpr unsigned kPeriodFrames = ZORN_AUDIO_PERIOD_FRAMES; // 480 (10 ms @ 48 kHz)
    constexpr unsigned kPeriodBytes = kPeriodFrames * 2u * 4u;   // 3840 B (32-bit stereo TDM)
    constexpr uint16_t kSpeakerLaneMask = 2u;
    constexpr uint16_t kSpeakerSyncMode = 1u;
    constexpr uint16_t kSpeakerDataDelay = 1u;
    constexpr uint64_t kKeepMs = 5000ULL;
    constexpr uint64_t kLagFrames = 1440ULL;

    for (unsigned pin : kTdmPins) {
        wr32(tlmm.va, pin * 0x1000u, (1u << 2) | (3u << 6));
    }
    const bool leased = zorn_apps_config_begin();
    const bool mapped = leased && setupAudioSmmuBypass(kAudioDmaPhys, kBufBytes);
    if (leased) zorn_apps_config_end();
    if (!mapped) {
        setStage(-9, -EACCES);
        return;
    }

    Region dmaReg{};
    if (!mapRegionWc(kAudioDmaPhys, kBufBytes, dmaReg)) {
        setStage(-9, -ENOMEM);
        return;
    }
    volatile uint32_t *dmaWords = reinterpret_cast<volatile uint32_t *>(dmaReg.va);
    for (uint32_t i = 0; i < kBufBytes / 4u; ++i) dmaWords[i] = 0u;
    uint8_t *bufVa = reinterpret_cast<uint8_t *>(dmaReg.va);
    __asm__ volatile("dsb sy" ::: "memory");
    const uint64_t dspBase = (1ULL << 32) | kAudioDmaPhys;

    const ArFormat fmt = { ZORN_AUDIO_RATE, 32u, ZORN_AUDIO_OUT_CHANNELS };
    const ArFormat micFmt = { ZORN_AUDIO_RATE, 16u, 1u };
    uint8_t gpr[GPR_MAX_PACKET];
    ArAnswer ans{};
    int32_t cmdErr = 0;
    uint32_t tok = 100u;

    auto sendStep = [&](uint32_t len, int expect, uint32_t expectedOpcode) -> bool {
        return sendArCmd(ch, sc, gpr, len, tok++, expectedOpcode, expect, &ans, &cmdErr);
    };
    auto powerOffPAs = [&]() {
        sia9187PowerOff(geni, 0x6cu);
        sia9187PowerOff(geni, 0x6du);
        cfgTlmmGpioOut(tlmm.va, kPinSpkSw, 0);
    };
    auto applyPaRoute = [&](bool receiverOnly, int32_t *outErr) -> bool {
        sia9187PowerOff(geni, 0x6cu);
        sia9187PowerOff(geni, 0x6du);
        cfgTlmmGpioOut(tlmm.va, kPinSpkSw, receiverOnly ? 1 : 0);
        if (!sia9187PowerOn(geni, 0x6cu, false)) {
            if (outErr) *outErr = static_cast<int32_t>(geni->error_status ? geni->error_status : geni->error);
            powerOffPAs();
            return false;
        }
        if (!receiverOnly && !sia9187PowerOn(geni, 0x6du, true)) {
            if (outErr) *outErr = static_cast<int32_t>(geni->error_status ? geni->error_status : geni->error);
            powerOffPAs();
            return false;
        }
        return true;
    };

    gRebootSeVa = se.va;
    gRebootTlmmVa = tlmm.va;
    __atomic_store_n(&gPaRebootReady, 1, __ATOMIC_RELEASE);

    uint32_t memHandle = 0u;
    if (!sendStep(ar_map(gpr, sizeof(gpr), kAudioPort, tok, dspBase, kBufBytes), ArMapped, AR_OP_MEM_MAP)) {
        audioLog("audio map fail err=0x%x", static_cast<unsigned>(cmdErr));
        setStage(-9, static_cast<int32_t>((0x27u << 24) | (static_cast<uint32_t>(cmdErr) & 0xffffffu)));
        return;
    }
    memHandle = ans.handle;
    setStage(9);

    bool voiceTxPrmOk = false;
    bool voiceMicHwReady = false;
    uint64_t lastMicHwTryMs = 0ULL;
    Region swrReg{};
    uint8_t swrDev = 0u, swrCmdId = 0u;

    auto ensureVoiceTxPrm = [&]() -> bool {
        if (voiceTxPrmOk) return true;
        auto sendPrm = [&](uint32_t len, int32_t *outErr) -> bool {
            const bool ok = sendArCmd(ch, sc, gpr, len, tok++, AR_OP_PRM_REQUEST, ArPrmDone, &ans, outErr);
            if (outErr && ok) *outErr = 0;
            return ok;
        };
        int32_t macroErr = 0, dcodecErr = 0, clkErr = 0;
        const bool macroOk = sendPrm(ar_prm_vote(gpr, sizeof(gpr), AR_PRM_IID, tok, AR_HW_MACRO, 1), &macroErr);
        const bool dcodecOk = sendPrm(ar_prm_vote(gpr, sizeof(gpr), AR_PRM_IID, tok, AR_HW_DCODEC, 1), &dcodecErr);
        static const struct { uint32_t hz, attr; } kClks[] = {
            { 19200000u, 1u }, { 9600000u, 1u }, { 19200000u, 0u },
        };
        uint32_t takenClk = 0u;
        for (unsigned i = 0u; i < 3u && !takenClk; ++i) {
            if (sendPrm(ar_prm_clock_attr(gpr, sizeof(gpr), AR_PRM_IID, tok, AR_CLK_TX_CORE_MCLK, kClks[i].hz, kClks[i].attr), &clkErr)) {
                takenClk = i + 1u;
            }
        }
        voiceTxPrmOk = macroOk && dcodecOk;
        audioLog("mic prm: macro=%d/0x%x dcodec=%d/0x%x clk=%u/0x%x",
                 macroOk ? 0 : -1, static_cast<unsigned>(macroErr),
                 dcodecOk ? 0 : -1, static_cast<unsigned>(dcodecErr),
                 takenClk, static_cast<unsigned>(clkErr));
        return voiceTxPrmOk;
    };

    auto ensureVoiceMicHw = [&]() -> bool {
        if (voiceMicHwReady) return true;
        const uint64_t tNow = nowMs();
        if (lastMicHwTryMs && (tNow - lastMicHwTryMs) < 2000ULL) return false;
        lastMicHwTryMs = tNow;

        constexpr uint64_t kCmdDbPhys = 0x81c60000ULL;
        constexpr uint32_t kCmdDbSize = 0x20000u;
        constexpr uint64_t kRscDrvPhys = 0x17a20000ULL;
        constexpr uint32_t kRscTcsOff = 0xd00u;
        constexpr unsigned kWcdRstPin = 107u;
        constexpr uint64_t kLpassTlmm = 0x06e80000ULL;
        constexpr uint64_t kVaMacro   = 0x06d44000ULL;
        constexpr uint64_t kTxMacro   = 0x06ae0000ULL;
        constexpr uint64_t kSwrTx     = 0x06d30000ULL;

        uint32_t railsMask = 0u;
        int railRc = 0;
        {
            uint8_t *db = static_cast<uint8_t *>(IOMallocData(kCmdDbSize));
            Region dbw{}, rsc{};
            if (!db || !mapRegion(kCmdDbPhys, kCmdDbSize, dbw) || !mapRegion(kRscDrvPhys, 0x10000ULL, rsc)) {
                if (db) IOFreeData(db, kCmdDbSize);
                audioLog("mic hw: rpmh map failed");
                return false;
            }
            for (uint32_t i = 0u; i < kCmdDbSize; i += 4u) {
                const uint32_t w = rd32(dbw.va, i);
                memcpy(db + i, &w, 4u);
            }
            const QcomRscLayout layout = qcom_rsc_layout(rd32(rsc.va, 0u));
            struct MicRail { const char *name; uint32_t mv; uint32_t bit; };
            static constexpr MicRail kRails[] = {
                { "ldob15", 1800u, 1u << 0 },
                { "bobb1",  3296u, 1u << 1 },
                { "ldoc3",  1200u, 1u << 2 },
            };
            const bool shared = (zorn_tcs2_acquire && zorn_tcs2_release);
            if (shared && !zorn_tcs2_acquire()) {
                IOFreeData(db, kCmdDbSize);
                audioLog("mic hw: tcs2 busy");
                return false;
            }
            auto sendTcs = [&](uint32_t addr, uint32_t val) -> int {
                return zornPollTcs2(layout, &addr, &val, 1u,
                    [&](unsigned off) { return rd32(rsc.va, kRscTcsOff + off); },
                    [&](unsigned off, uint32_t data) { wr32(rsc.va, kRscTcsOff + off, data); },
                    [] { IOSleep(2); });
            };
            for (const auto &rail : kRails) {
                QcomRpmhResource res{};
                if (qcom_cmd_db_find(db, kCmdDbSize, rail.name, &res) == 0 && res.address) {
                    railsMask |= rail.bit;
                    if (!railRc) railRc = sendTcs(res.address + 8u, 7u);
                    if (!railRc) railRc = sendTcs(res.address, rail.mv);
                    if (!railRc) railRc = sendTcs(res.address + 4u, 1u);
                    if (railRc) break;
                }
            }
            if (shared) zorn_tcs2_release(railRc != -60);
            IOFreeData(db, kCmdDbSize);
            if (railRc) {
                audioLog("mic hw: rails failed mask=0x%x rc=%d", railsMask, railRc);
                return false;
            }
        }

        const uint32_t ctl = kWcdRstPin * 0x1000u;
        wr32(tlmm.va, ctl + 4u, 0u);
        wr32(tlmm.va, ctl, (7u << 6) | (1u << 9));
        IOSleep(20);
        wr32(tlmm.va, ctl + 4u, 2u);
        IOSleep(20);

        if (!ensureVoiceTxPrm()) return false;

        Region lpi{}, va{}, tx{};
        if (!mapRegion(kLpassTlmm, 0x10000ULL, lpi) ||
            !mapRegion(kVaMacro, 0x1000ULL, va) ||
            !mapRegion(kTxMacro, 0x1000ULL, tx) ||
            !mapRegion(kSwrTx, 0x10000ULL, swrReg)) {
            return false;
        }
        static constexpr struct { unsigned pin; uint32_t pull; } kSwrPins[] = {
            { 0u, 0u }, { 1u, 2u }, { 2u, 2u }, { 14u, 2u },
        };
        for (const auto &p : kSwrPins) {
            wr32(lpi.va, p.pin * 0x1000u, (1u << 11) | (1u << 6) | (1u << 2) | p.pull);
        }

        wr32(va.va, 0x0u, rd32(va.va, 0x0u) | 1u);
        wr32(va.va, 0x4u, rd32(va.va, 0x4u) | 3u);
        wr32(va.va, 0x4u, (rd32(va.va, 0x4u) & ~2u) | 1u);
        wr32(va.va, 0x80u, rd32(va.va, 0x80u) | 2u);
        for (uint32_t r = 0xd0u; r <= 0xd8u; r += 4u) {
            wr32(va.va, r, (rd32(va.va, r) & ~0xeeu) | 0xccu);
        }
        wr32(va.va, 0x8u, rd32(va.va, 0x8u) | 2u);
        wr32(va.va, 0x8u, rd32(va.va, 0x8u) | 1u);
        wr32(va.va, 0x8u, rd32(va.va, 0x8u) & ~2u);

        wr32(tx.va, 0x90u, rd32(tx.va, 0x90u) | 1u);
        wr32(tx.va, 0x0u, rd32(tx.va, 0x0u) | 1u);
        wr32(tx.va, 0x4u, rd32(tx.va, 0x4u) | 1u);
        wr32(tx.va, 0x8u, rd32(tx.va, 0x8u) | 2u);
        wr32(tx.va, 0x8u, rd32(tx.va, 0x8u) | 1u);
        wr32(tx.va, 0x8u, rd32(tx.va, 0x8u) & ~2u);

        const uintptr_t m = swrReg.va;
        const uint32_t swrVer = rd32(m, 0x00u);
        if ((swrVer >> 24) != 2u) {
            audioLog("mic hw: bad swr ver=0x%x", swrVer);
            return false;
        }
        wr32(m, 0x008u, 1u);
        IOSleep(1);
        wr32(m, 0x101cu, (1u << 3) | 7u);
        wr32(m, 0x500u, 1u);
        wr32(m, 0x1048u, (rd32(m, 0x1048u) & ~(0x1fu << 17)) | (0x1fu << 17));
        wr32(m, 0x018u, 1u);
        wr32(m, 0x5060u, 1u);
        wr32(m, 0x314u, 7u | (1u << 31));
        wr32(m, 0x004u, 1u);
        wr32(m, 0x004u, 2u);
        wr32(m, 0x5008u, 0xffffffffu);
        wr32(m, 0x5004u, 0x1ffffu);
        wr32(m, 0x004u, 3u);
        for (unsigned i = 0u; i < 500u && !(rd32(m, 0x5064u) & 1u); ++i) IOSleep(1);

        uint32_t slaves = 0u;
        for (unsigned i = 0u; i < 200u && !((slaves = rd32(m, 0x1090u)) & 0x3fffcu); ++i) IOSleep(5);
        if (!(slaves & 0x3fffcu)) {
            audioLog("mic hw: no swr slave");
            return false;
        }
        unsigned dev = 1u;
        while (dev < 11u && ((slaves >> (2u * dev)) & 3u) == 0u) ++dev;
        if (dev >= 11u) return false;
        swrDev = static_cast<uint8_t>(dev);

        auto nextSwrId = [&]() -> uint8_t {
            swrCmdId = (swrCmdId < 14u) ? static_cast<uint8_t>(swrCmdId + 1u) : 0u;
            return swrCmdId;
        };
        auto swrPack = [](uint8_t data, uint8_t d, uint8_t id, uint16_t reg) -> uint32_t {
            return static_cast<uint32_t>(reg) | (static_cast<uint32_t>(id) << 16) |
                   (static_cast<uint32_t>(d) << 20) | (static_cast<uint32_t>(data) << 24);
        };
        auto swrWrite = [&](uint16_t reg, uint8_t val) -> bool {
            for (unsigned i = 0u; i < 100u && ((rd32(m, 0x5050u) >> 8) & 0x1fu) >= 8u; ++i) IODelay(50);
            wr32(m, 0x5020u, swrPack(val, swrDev, nextSwrId(), reg));
            return true;
        };
        auto swrRead = [&](uint16_t reg, uint8_t *val) -> bool {
            const uint8_t id = nextSwrId();
            wr32(m, 0x5024u, swrPack(1u, swrDev, id, reg));
            for (unsigned i = 0u; i < 200u; ++i) {
                if ((rd32(m, 0x5050u) >> 16) & 0x1fu) {
                    const uint32_t v = rd32(m, 0x5040u);
                    if (((v >> 8) & 0xfu) == id) {
                        *val = static_cast<uint8_t>(v);
                        return true;
                    }
                    wr32(m, 0x308u, 1u);
                    break;
                }
                IODelay(50);
            }
            return false;
        };
        auto swrUpdate = [&](uint16_t reg, uint8_t mask, uint8_t val) -> bool {
            uint8_t v = 0u;
            if (!swrRead(reg, &v)) return false;
            return swrWrite(reg, static_cast<uint8_t>((v & ~mask) | (val & mask)));
        };

        bool ok = swrUpdate(0x3103u, 0x0eu, 0x0eu) && swrUpdate(0x3103u, 0x80u, 0x80u);
        IOSleep(1);
        ok = ok && swrUpdate(0x3103u, 0x40u, 0x40u);
        IOSleep(1);
        ok = ok && swrUpdate(0x3029u, 0xf0u, 0x80u) && swrUpdate(0x3001u, 0x80u, 0x80u) &&
             swrUpdate(0x3001u, 0x40u, 0x40u);
        IOSleep(10);
        ok = ok && swrUpdate(0x3001u, 0x40u, 0x00u) && swrUpdate(0x345bu, 0x02u, 0x02u) &&
             swrUpdate(0x31e1u, 0xffu, 0x14u) && swrUpdate(0x31dfu, 0x1fu, 0x08u);
        static constexpr uint8_t kFb[5] = { 0x55u, 0x44u, 0x11u, 0x00u, 0x00u };
        for (unsigned i = 0u; i < 5u && ok; ++i) ok = swrWrite(static_cast<uint16_t>(0x34d0u + i), kFb[i]);
        static constexpr uint16_t kMicbTestRegs[4] = { 0x306bu, 0x306eu, 0x3071u, 0x3074u };
        for (uint16_t r : kMicbTestRegs) ok = ok && swrUpdate(r, 0xe0u, 0xe0u);
        ok = ok && swrUpdate(0x308fu, 0x01u, 0x00u);
        static constexpr uint16_t kMicbTestCtl2Regs[4] = { 0x306cu, 0x306fu, 0x3072u, 0x3075u };
        for (uint16_t r : kMicbTestCtl2Regs) ok = ok && swrUpdate(r, 0x07u, 0x01u);
        ok = ok && swrUpdate(0x3022u, 0x3fu, 0x23u) && swrUpdate(0x3025u, 0x3fu, 0x23u) &&
             swrUpdate(0x3409u, 0xf0u, 0xf0u) && swrUpdate(0x3408u, 0x18u, 0x18u) &&
             swrUpdate(0x3417u, 0x07u, 0x07u) &&
             swrUpdate(0x3022u, 0xc0u, 0x40u) && swrUpdate(0x3025u, 0xc0u, 0x40u);
        IOSleep(2);
        ok = ok && swrUpdate(0x3127u, 0x38u, 0x18u) && swrUpdate(0x3457u, 0x03u, 0x02u) &&
             swrUpdate(0x300fu, 0x20u, 0x20u) && swrUpdate(0x3410u, 0xf0u, 0x30u) &&
             swrUpdate(0x3409u, 0x20u, 0x20u) && swrUpdate(0x300fu, 0x20u, 0x00u) &&
             swrUpdate(0x300fu, 0x1fu, 18u);

        for (uint16_t bank = 0u; bank <= 0x10u && ok; bank += 0x10u) {
            ok = swrWrite(static_cast<uint16_t>(0x122u + bank), 1u) &&
                 swrWrite(static_cast<uint16_t>(0x123u + bank), 0u) &&
                 swrWrite(static_cast<uint16_t>(0x124u + bank), 0u) &&
                 swrWrite(static_cast<uint16_t>(0x125u + bank), 0u) &&
                 swrWrite(static_cast<uint16_t>(0x126u + bank), 0xffu) &&
                 swrWrite(static_cast<uint16_t>(0x128u + bank), 2u);
        }
        ok = ok && swrWrite(0x102u, 0u) && swrWrite(0x103u, 0u) && swrWrite(0x105u, 0x02u);
        for (uint16_t bank = 0u; bank <= 0x10u && ok; bank += 0x10u) {
            ok = swrWrite(static_cast<uint16_t>(0x120u + bank), 0x02u);
        }
        if (!ok) {
            audioLog("mic hw: wcd9395 config failed");
            return false;
        }
        for (uint32_t bank = 0u; bank < 2u; ++bank) {
            wr32(m, 0x1224u + 0x40u * bank, 0x01u | (0x02u << 24));
            wr32(m, 0x1228u + 0x40u * bank, 0x02u);
            wr32(m, 0x1234u + 0x40u * bank, 0xf0u);
        }
        wr32(m, 0x122cu, 0u);

        wr32(tx.va, 0x800u, 0u);
        wr32(tx.va, 0x100u, (rd32(tx.va, 0x100u) & ~0xfu) | 2u);
        wr32(tx.va, 0x104u, (rd32(tx.va, 0x104u) & ~3u) | 1u);
        wr32(tx.va, 0x404u, (rd32(tx.va, 0x404u) & ~((3u << 5) | (3u << 1) | (1u << 7))) | (2u << 5));
        wr32(tx.va, 0x40cu, 0x60u);
        wr32(tx.va, 0x400u, (rd32(tx.va, 0x400u) & ~0x3fu) | 4u | 0x10u);
        wr32(tx.va, 0x400u, rd32(tx.va, 0x400u) | 0x20u);
        IOSleep(300);
        wr32(tx.va, 0x400u, rd32(tx.va, 0x400u) & ~0x10u);

        voiceMicHwReady = true;
        audioLog("mic hw ready: rails=0x%x swr=0x%x dev=%u", railsMask, swrVer, dev);
        return true;
    };

    // Pre-init WCD9395 mic hardware while ADSP is fresh so startMic() is instantaneous.
    (void)ensureVoiceMicHw();

    // Publish pure-kernel IOAudio2Device endpoints (zero userspace HAL plugins).
    const uint64_t tbHz = detectTimebaseHz();
    NativeIOA2Config cfg = {};
    native_ioa2_config_init_defaults(&cfg);
    if (tbHz < 22000000ULL) {
        native_ioa2_config_set_slew_19_2mhz(&cfg);
    }
    cfg.initial_route = NATIVE_IOA2_ROUTE_SPEAKER;
    cfg.endpoint_mask = NATIVE_IOA2_EP_SPEAKER | NATIVE_IOA2_EP_RECEIVER | NATIVE_IOA2_EP_MIC;
    cfg.speaker_channels = 2u;
    cfg.receiver_channels = 1u;
    cfg.mic_channels = 1u;
    cfg.out_safety_frames = 192u;
    cfg.out_latency_frames = static_cast<uint32_t>(kLagFrames + kInFlight * kPeriodFrames);
    cfg.in_latency_frames = 960u;
    cfg.in_safety_frames = 1920u;
    cfg.enable_actuator = true;
    cfg.actuator_ops = &kNoopActuatorOps;
    cfg.publish_ahs_ready = true;
    cfg.manufacturer = "Apple";
    cfg.service_counters = zorn_audio_svc_stats;
    cfg.on_endpoint_active = onEndpointActiveCb;
    cfg.on_endpoint_active_ctx = nullptr;

    const int pubRc = native_ioa2_audio_publish(&cfg);
    if (pubRc != 0) {
        audioLog("NativeIOA2 publish failed rc=%d", pubRc);
        setStage(-10, pubRc);
        return;
    }
    NativeIOA2SharedState *ioa2 = native_ioa2_audio_state();
    mach_timebase_info_data_t mti = {};
    clock_timebase_info(&mti);
    NativeIOA2Timebase tb = {};
    (void)native_ioa2_timebase_init(NATIVE_IOA2_RATE, mti.numer, mti.denom, &tb);
    NativeIOA2Slew slew = {};
    slew.enabled = cfg.enable_zts_slew;
    slew.cum_extra[0] = cfg.zts_slew_cum_extra[0];
    slew.cum_extra[1] = cfg.zts_slew_cum_extra[1];
    slew.cum_extra[2] = cfg.zts_slew_cum_extra[2];

    setStage(11);
    audioLog("NativeIOA2 ready: tbHz=%llu slew=%u pa_mask=0x%x cap_max=%d",
             static_cast<unsigned long long>(tbHz), unsigned(cfg.enable_zts_slew),
             zorn_audio_stats[3], ZORN_AUDIO_MAX_SAMPLE_S16);

    // Log registered IOAudio2Device and AHSFirmwareReadyNotifier services in IORegistry.
    if (OSDictionary *match = IOService::serviceMatching("IOAudio2Device")) {
        char uids[128];
        uids[0] = '\0';
        unsigned count = 0u;
        if (OSIterator *it = IOService::getMatchingServices(match)) {
            while (OSObject *obj = it->getNextObject()) {
                IOService *svc = OSDynamicCast(IOService, obj);
                if (!svc) continue;
                OSString *uid = OSDynamicCast(OSString, svc->getProperty("device UID"));
                const char *u = (uid && uid->getCStringNoCopy()) ? uid->getCStringNoCopy() : "?";
                const char *cls = svc->getMetaClass() ? svc->getMetaClass()->getClassName() : "?";
                if (count > 0u) strlcat(uids, ",", sizeof(uids));
                strlcat(uids, u, sizeof(uids));
                strlcat(uids, "(", sizeof(uids));
                strlcat(uids, cls, sizeof(uids));
                strlcat(uids, ")", sizeof(uids));
                ++count;
            }
            it->release();
        }
        match->release();
        audioLog("IOAudio2 registry count=%u uids=%s", count, uids[0] ? uids : "none");
    }
    if (OSDictionary *match = IOService::serviceMatching("AHSFirmwareReadyNotifier")) {
        unsigned ahsCount = 0u;
        if (OSIterator *it = IOService::getMatchingServices(match)) {
            while (it->getNextObject()) ++ahsCount;
            it->release();
        }
        match->release();
        audioLog("AHSFirmwareReadyNotifier registry count=%u", ahsCount);
    }

    bool graphsOpened = false;
    bool running = false;
    bool activeReceiverRoute = false;
    uint32_t activeRoute = NATIVE_IOA2_ROUTE_SPEAKER;
    uint32_t lastOutputEpoch = 0u;
    uint64_t stopAskedMs = 0u;
    uint64_t anchorHost = 0u;
    uint64_t readPos = 0ULL;
    bool dmaLatched = false;
    bool fadeInPending = true;
    bool fadeOutPending = false;
    uint32_t resyncCount = 0u;
    uint64_t playedPeriods = 0u;
    uint32_t baseDone = 0u;
    uint32_t inFlight = 0u;
    uint32_t idleLoops = 0u;
    uint32_t nextSlot = 0u;
    bool statusRead = false;
    uint32_t nzPeriods = 0u;
    uint32_t holePeriods = 0u;
    int32_t rawPeak = 0;
    int64_t minLead = INT64_MAX;
    int64_t maxLead = INT64_MIN;
    bool stat100Logged = false;

    bool micActive = false;
    bool micOpen = false;
    bool capOpen = false;
    uint32_t lastInputEpoch = 0u;
    uint64_t inAnchorHost = 0ULL;
    uint64_t micWritePos = 0u;
    uint64_t micEpochFrames = 0ULL;
    uint32_t micReads = 0u;
    int32_t micPeak = 0;
    uint32_t micNz = 0u;
    bool micFirstNzLogged = false;

    auto currentHwFrames = [&](uint64_t aHost) -> uint64_t {
        const uint64_t now = mach_absolute_time();
        if (!aHost || now <= aHost) return 0ULL;
        return native_ioa2_ticks_to_frames(now - aHost, &tb);
    };

    auto currentTargetInSample = [&]() -> uint64_t {
        return native_ioa2_slew_hw_to_sample_frames(currentHwFrames(inAnchorHost), &slew);
    };

    auto readAndLogPaStatus = [&]() {
        if (statusRead) return;
        uint16_t stL = 0, stR = 0, r02 = 0, r03 = 0;
        const bool okL = sia9187Read16(geni, 0x6cu, 0x01u, &stL);
        const bool okR = !activeReceiverRoute && sia9187Read16(geni, 0x6du, 0x01u, &stR);
        const bool ok2 = sia9187Read16(geni, 0x6cu, 0x02u, &r02);
        const bool ok3 = sia9187Read16(geni, 0x6cu, 0x03u, &r03);
        zorn_audio_stats[4] = okL ? static_cast<int32_t>(stL) : -1;
        zorn_audio_stats[5] = activeReceiverRoute ? 0 : (okR ? static_cast<int32_t>(stR) : -1);
        zorn_audio_stats[6] = ok2 ? static_cast<int32_t>(r02) : -1;
        zorn_audio_stats[7] = ok3 ? static_cast<int32_t>(r03) : -1;
        audioLog("audio pa status rcv=%u 6c=%x/%x/%x 6d=%x",
                 unsigned(activeReceiverRoute),
                 okL ? unsigned(stL) : 0xffffu,
                 ok2 ? unsigned(r02) : 0xffffu,
                 ok3 ? unsigned(r03) : 0xffffu,
                 activeReceiverRoute ? 0u : (okR ? unsigned(stR) : 0xffffu));
        statusRead = true;
    };

    auto resetOutputSync = [&](bool alreadyRunning, uint32_t epoch) {
        if (nzPeriods > 0u) {
            audioLog("audio epoch: rcv=%u nz=%u holes=%u raw=%d pk=%d lead=%lld/%lld resync=%u",
                     unsigned(activeReceiverRoute), nzPeriods, holePeriods, rawPeak,
                     zorn_audio_svc_stats[7],
                     static_cast<long long>(minLead == INT64_MAX ? 0LL : minLead),
                     static_cast<long long>(maxLead == INT64_MIN ? 0LL : maxLead),
                     resyncCount);
        }
        lastOutputEpoch = epoch;
        anchorHost = __atomic_load_n(activeReceiverRoute ? &ioa2->receiver_anchor_host : &ioa2->speaker_anchor_host, __ATOMIC_ACQUIRE);
        if (!anchorHost) anchorHost = mach_absolute_time();
        readPos = 0ULL;
        dmaLatched = false;
        fadeInPending = true;
        fadeOutPending = false;
        resyncCount = 0u;
        nzPeriods = 0u;
        holePeriods = 0u;
        rawPeak = 0;
        minLead = INT64_MAX;
        maxLead = INT64_MIN;
        stat100Logged = false;
        IOLockLock(sc->lock);
        sc->lastWriteDoneHost = 0ULL;
        sc->pacedStreak = alreadyRunning ? 2u : 0u;
        IOLockUnlock(sc->lock);
    };

    auto submitOnePeriod = [&](bool emitSilence, bool fadeIn, bool fadeOut) -> bool {
        const uint32_t slot = nextSlot % kSlots;
        const uint32_t off = slot * kPeriodBytes;
        volatile uint32_t *dst = reinterpret_cast<volatile uint32_t *>(bufVa + off);

        if (emitSilence) {
            for (unsigned f = 0; f < kPeriodFrames; ++f) {
                dst[2u * f] = 0u;
                dst[2u * f + 1u] = 0u;
            }
            ++nextSlot;
            __asm__ volatile("dsb sy" ::: "memory");
            const uint32_t len = ar_write(gpr, sizeof(gpr), kAudioPort, tok++, dspBase + off, memHandle, kPeriodBytes);
            if (!len || houji_adsp_send(ch, gpr, len) != 0) return false;
            ++inFlight;
            return true;
        }

        const uint64_t cposLead = native_ioa2_client_output_pos(activeRoute);
        if (cposLead > 0ULL) {
            const int64_t lead = static_cast<int64_t>(cposLead) - static_cast<int64_t>(readPos);
            if (lead < minLead) minLead = lead;
            if (lead > maxLead) maxLead = lead;
        }

        __atomic_thread_fence(__ATOMIC_ACQUIRE);

        const uint32_t vol = activeReceiverRoute
            ? __atomic_load_n(&ioa2->receiver_volume, __ATOMIC_ACQUIRE)
            : __atomic_load_n(&ioa2->speaker_volume, __ATOMIC_ACQUIRE);
        const int32_t volQ15 = static_cast<int32_t>(native_ioa2_volume_q15(vol));
        int32_t peak = 0;

        for (unsigned f = 0; f < kPeriodFrames; ++f) {
            const uint32_t idx = static_cast<uint32_t>((readPos + f) % NATIVE_IOA2_RING_FRAMES);
            int32_t sL = 0, sR = 0;
            if (activeReceiverRoute) {
                if (ioa2->receiver_ring) {
                    sL = ioa2->receiver_ring[idx];
                    ioa2->receiver_ring[idx] = 0;
                }
                sR = 0;
            } else {
                if (ioa2->speaker_ring) {
                    sL = ioa2->speaker_ring[idx * 2u];
                    sR = ioa2->speaker_ring[idx * 2u + 1u];
                    ioa2->speaker_ring[idx * 2u] = 0;
                    ioa2->speaker_ring[idx * 2u + 1u] = 0;
                }
            }

            const int32_t rAL = (sL < 0) ? -sL : sL;
            const int32_t rAR = (sR < 0) ? -sR : sR;
            if (rAL > rawPeak) rawPeak = rAL;
            if (rAR > rawPeak) rawPeak = rAR;

            if (fadeIn) {
                const int32_t num = static_cast<int32_t>(f);
                sL = (sL * num) / static_cast<int32_t>(kPeriodFrames);
                sR = (sR * num) / static_cast<int32_t>(kPeriodFrames);
            } else if (fadeOut) {
                const int32_t rem = static_cast<int32_t>(kPeriodFrames - 1u - f);
                sL = (sL * rem) / static_cast<int32_t>(kPeriodFrames);
                sR = (sR * rem) / static_cast<int32_t>(kPeriodFrames);
            }

            // Apply volume curve AND HARD <= 30.0% SAFETY CEILING ([-9830, +9830]).
            sL = (sL * volQ15) >> 15;
            sL = (sL * 30) / 100;
            sL = clampSafety30(sL, activeReceiverRoute ? ZORN_AUDIO_MAX_RECEIVER_S16 : ZORN_AUDIO_MAX_SAMPLE_S16);

            if (activeReceiverRoute) {
                sR = 0;
            } else {
                sR = (sR * volQ15) >> 15;
                sR = (sR * 30) / 100;
                sR = clampSafety30(sR, ZORN_AUDIO_MAX_SAMPLE_S16);
            }

            const int32_t aL = (sL < 0) ? -sL : sL;
            const int32_t aR = (sR < 0) ? -sR : sR;
            if (aL > peak) peak = aL;
            if (aR > peak) peak = aR;

            dst[2u * f] = static_cast<uint32_t>(sL) << 16u;
            dst[2u * f + 1u] = static_cast<uint32_t>(sR) << 16u;
        }
        readPos += kPeriodFrames;
        if (peak > 0) {
            ++nzPeriods;
        } else if (nzPeriods > 0u) {
            ++holePeriods;
        }
        if (peak > zorn_audio_svc_stats[7]) {
            zorn_audio_svc_stats[7] = peak;
        }
        ++nextSlot;

        __asm__ volatile("dsb sy" ::: "memory");
        const uint32_t len = ar_write(gpr, sizeof(gpr), kAudioPort, tok++, dspBase + off, memHandle, kPeriodBytes);
        if (!len || houji_adsp_send(ch, gpr, len) != 0) return false;
        ++inFlight;
        return true;
    };

    auto pumpOutput = [&](bool wantAudio) {
        while (running && inFlight < kInFlight) {
            if (!wantAudio) {
                if (fadeOutPending && dmaLatched) {
                    if (!submitOnePeriod(false, false, true)) break;
                    fadeOutPending = false;
                    dmaLatched = false;
                } else {
                    if (!submitOnePeriod(true, false, false)) break;
                }
                continue;
            }
            IOLockLock(sc->lock);
            const uint64_t lastDoneHost = sc->lastWriteDoneHost;
            const uint32_t streak = sc->pacedStreak;
            IOLockUnlock(sc->lock);
            const uint64_t submitHost = (inFlight + 1u == kInFlight && lastDoneHost)
                ? lastDoneHost : mach_absolute_time();
            const uint64_t elapsedHw = (anchorHost && submitHost > anchorHost)
                ? native_ioa2_ticks_to_frames(submitHost - anchorHost, &tb) : 0ULL;
            const uint64_t elapsed = native_ioa2_slew_hw_to_sample_frames(elapsedHw, &slew);
            if (!dmaLatched) {
                if (elapsed < kLagFrames || (streak < 2u && elapsed < 19200ULL)) {
                    if (!submitOnePeriod(true, false, false)) break;
                    continue;
                }
                readPos = (elapsed <= kLagFrames + 960ULL) ? 0ULL : (elapsed - kLagFrames);
                dmaLatched = true;
                fadeInPending = true;
            } else if (elapsed > kLagFrames) {
                const uint64_t targetPos = elapsed - kLagFrames;
                const uint64_t drift = (targetPos >= readPos) ? (targetPos - readPos) : (readPos - targetPos);
                if (drift > 1920ULL) {
                    readPos = targetPos;
                    fadeInPending = true;
                    ++resyncCount;
                }
            }
            if (!submitOnePeriod(false, fadeInPending, false)) break;
            fadeInPending = false;
            fadeOutPending = true;
            native_ioa2_on_output_dma(activeRoute, readPos + (kLagFrames - kPeriodFrames), submitHost);
        }
    };

    auto startOutput = [&](bool receiverOnly, uint32_t epoch) {
        if (running) return;
        for (unsigned pin : kTdmPins) {
            wr32(tlmm.va, pin * 0x1000u, (1u << 2) | (3u << 6));
        }
        auto failStart = [&](unsigned step, int32_t code) {
            audioLog("audio start fail step=0x%x err=0x%x rcv=%u",
                     step, static_cast<unsigned>(code), unsigned(receiverOnly));
            zorn_audio_stats[1] = static_cast<int32_t>((step << 24) | (static_cast<uint32_t>(code) & 0xffffffu));
            mirrorAdspStats();
            powerOffPAs();
            IOSleep(200);
        };
        if (!graphsOpened) {
            if (!sendStep(ar_open_speaker_tdm(gpr, sizeof(gpr), kAudioPort, tok), ArBasicResult, AR_OP_GRAPH_OPEN)) { failStart(0x11u, cmdErr); return; }
            if (!sendStep(ar_config_speaker_tdm(gpr, sizeof(gpr), kAudioPort, tok, &fmt, kSpeakerLaneMask, kSpeakerSyncMode, kSpeakerDataDelay), ArBasicResult, AR_OP_SET_CFG)) { failStart(0x12u, cmdErr); return; }
            if (!sendStep(ar_open_playback_stream(gpr, sizeof(gpr), kAudioPort, tok), ArBasicResult, AR_OP_GRAPH_OPEN)) { failStart(0x13u, cmdErr); return; }
            if (!sendStep(ar_config_playback_stream(gpr, sizeof(gpr), kAudioPort, tok, &fmt), ArBasicResult, AR_OP_SET_CFG)) { failStart(0x14u, cmdErr); return; }
            if (!sendStep(ar_config_playback_shmem(gpr, sizeof(gpr), kAudioPort, tok, &fmt), ArBasicResult, AR_OP_SET_CFG)) { failStart(0x15u, cmdErr); return; }
            graphsOpened = true;
        }
        if (!sendStep(ar_graph_command(gpr, sizeof(gpr), kAudioPort, tok, AR_OP_GRAPH_PREPARE, AR_SG_SPEAKER), ArBasicResult, AR_OP_GRAPH_PREPARE)) { failStart(0x21u, cmdErr); return; }
        if (!sendStep(ar_graph_command(gpr, sizeof(gpr), kAudioPort, tok, AR_OP_GRAPH_PREPARE, AR_SG_PLAY), ArBasicResult, AR_OP_GRAPH_PREPARE)) { failStart(0x22u, cmdErr); return; }
        if (!sendStep(ar_graph_command(gpr, sizeof(gpr), kAudioPort, tok, AR_OP_GRAPH_START, AR_SG_SPEAKER), ArBasicResult, AR_OP_GRAPH_START)) { failStart(0x23u, cmdErr); return; }
        if (!sendStep(ar_graph_command(gpr, sizeof(gpr), kAudioPort, tok, AR_OP_GRAPH_START, AR_SG_PLAY), ArBasicResult, AR_OP_GRAPH_START)) { failStart(0x24u, cmdErr); return; }
        (void)setupClocksAndPins(gcc, tlmm);
        (void)prepareI2c(gcc, se, *geni);
        int32_t paErr = 0;
        if (!applyPaRoute(receiverOnly, &paErr)) {
            const uint32_t outSgs[2] = { AR_SG_PLAY, AR_SG_SPEAKER };
            (void)sendStep(ar_graph_command_list(gpr, sizeof(gpr), kAudioPort, tok, AR_OP_GRAPH_STOP, outSgs, 2u), ArBasicResult, AR_OP_GRAPH_STOP);
            (void)sendStep(ar_graph_command_list(gpr, sizeof(gpr), kAudioPort, tok, AR_OP_GRAPH_CLOSE, outSgs, 2u), ArBasicResult, AR_OP_GRAPH_CLOSE);
            graphsOpened = false;
            failStart(receiverOnly ? 0x28u : 0x25u, paErr);
            return;
        }
        activeReceiverRoute = receiverOnly;
        activeRoute = receiverOnly ? NATIVE_IOA2_ROUTE_RECEIVER : NATIVE_IOA2_ROUTE_SPEAKER;
        __atomic_store_n(&ioa2->active_route, activeRoute, __ATOMIC_RELEASE);
        playedPeriods = 0ULL;
        nextSlot = 0u;
        IOLockLock(sc->lock);
        baseDone = sc->writeDoneCount;
        IOLockUnlock(sc->lock);
        inFlight = 0u;
        idleLoops = 0u;
        statusRead = false;
        nzPeriods = 0u;
        resetOutputSync(false, epoch);
        running = true;
        pumpOutput(true);
        zorn_audio_stats[1] = 0;
        setStage(12);
        audioLog("audio start ok rcv=%u", unsigned(receiverOnly));
    };

    auto stopOutput = [&]() {
        if (!running) return;
        const bool wasRcv = activeReceiverRoute;
        if (!statusRead) readAndLogPaStatus();
        running = false;
        activeReceiverRoute = false;
        powerOffPAs();
        const uint32_t outSgs[2] = { AR_SG_PLAY, AR_SG_SPEAKER };
        int32_t stopErr = 0, closeErr = 0;
        const bool stopOk = sendStep(ar_graph_command_list(gpr, sizeof(gpr), kAudioPort, tok, AR_OP_GRAPH_STOP, outSgs, 2u), ArBasicResult, AR_OP_GRAPH_STOP);
        stopErr = stopOk ? 0 : cmdErr;
        const bool closeOk = sendStep(ar_graph_command_list(gpr, sizeof(gpr), kAudioPort, tok, AR_OP_GRAPH_CLOSE, outSgs, 2u), ArBasicResult, AR_OP_GRAPH_CLOSE);
        closeErr = closeOk ? 0 : cmdErr;
        graphsOpened = false;
        inFlight = 0u;
        audioLog("audio stop rcv=%u played=%llu peak=%d resync=%u stop=%u/0x%x close=%u/0x%x nz=%u holes=%u raw=%d lead=%lld/%lld",
                 unsigned(wasRcv),
                 static_cast<unsigned long long>(playedPeriods),
                 zorn_audio_svc_stats[7],
                 resyncCount,
                 unsigned(stopOk), static_cast<unsigned>(stopErr),
                 unsigned(closeOk), static_cast<unsigned>(closeErr),
                 nzPeriods, holePeriods, rawPeak,
                 static_cast<long long>(minLead == INT64_MAX ? 0LL : minLead),
                 static_cast<long long>(maxLead == INT64_MIN ? 0LL : maxLead));
        setStage(11);
    };

    auto submitCap = [&](uint32_t slot) -> bool {
        const uint32_t len = ar_read(gpr, sizeof(gpr), kAudioPort, tok++,
                                     dspBase + kCapOffset + slot * 4096u, memHandle, 960u);
        return len && houji_adsp_send(ch, gpr, len) == 0;
    };

    auto startMic = [&]() {
        if (micActive) return;
        if (!ensureVoiceMicHw()) {
            IOSleep(250);
            return;
        }
        uint32_t failStep = 0x51u;
        if (sendStep(ar_open_mic_device(gpr, sizeof(gpr), kAudioPort, tok), ArBasicResult, AR_OP_GRAPH_OPEN)) {
            micOpen = true;
            failStep = 0x52u;
            if (sendStep(ar_config_mic_device(gpr, sizeof(gpr), kAudioPort, tok, &micFmt, 1u), ArBasicResult, AR_OP_SET_CFG)) {
                failStep = 0x53u;
                if (sendStep(ar_open_capture_stream(gpr, sizeof(gpr), kAudioPort, tok), ArBasicResult, AR_OP_GRAPH_OPEN)) {
                    capOpen = true;
                    failStep = 0x54u;
                    if (sendStep(ar_config_capture_stream(gpr, sizeof(gpr), kAudioPort, tok, &micFmt), ArBasicResult, AR_OP_SET_CFG)) {
                        failStep = 0x55u;
                        if (sendStep(ar_graph_command(gpr, sizeof(gpr), kAudioPort, tok, AR_OP_GRAPH_PREPARE, AR_SG_MIC), ArBasicResult, AR_OP_GRAPH_PREPARE) &&
                            sendStep(ar_graph_command(gpr, sizeof(gpr), kAudioPort, tok, AR_OP_GRAPH_PREPARE, AR_SG_CAPTURE), ArBasicResult, AR_OP_GRAPH_PREPARE) &&
                            sendStep(ar_graph_command(gpr, sizeof(gpr), kAudioPort, tok, AR_OP_GRAPH_START, AR_SG_MIC), ArBasicResult, AR_OP_GRAPH_START) &&
                            sendStep(ar_graph_command(gpr, sizeof(gpr), kAudioPort, tok, AR_OP_GRAPH_START, AR_SG_CAPTURE), ArBasicResult, AR_OP_GRAPH_START)) {
                            if (ioa2->mic_ring) {
                                bzero(ioa2->mic_ring, NATIVE_IOA2_RING_FRAMES * sizeof(int16_t));
                            }
                            lastInputEpoch = __atomic_load_n(&ioa2->input_epoch, __ATOMIC_ACQUIRE);
                            inAnchorHost = __atomic_load_n(&ioa2->mic_anchor_host, __ATOMIC_ACQUIRE);
                            if (!inAnchorHost) inAnchorHost = mach_absolute_time();
                            micWritePos = currentTargetInSample();
                            micEpochFrames = 0ULL;
                            micReads = 0u;
                            micPeak = 0;
                            micNz = 0u;
                            micFirstNzLogged = false;
                            IOLockLock(sc->lock);
                            sc->readTail = sc->readHead;
                            IOLockUnlock(sc->lock);
                            (void)submitCap(0u);
                            (void)submitCap(1u);
                            micActive = true;
                            audioLog("mic start ok");
                            return;
                        }
                    }
                }
            }
        }
        audioLog("mic start fail step=0x%x err=0x%x", failStep, static_cast<unsigned>(cmdErr));
        uint32_t closeList[2];
        uint32_t closeCount = 0u;
        if (capOpen) closeList[closeCount++] = AR_SG_CAPTURE;
        if (micOpen) closeList[closeCount++] = AR_SG_MIC;
        if (closeCount) {
            (void)sendStep(ar_graph_command_list(gpr, sizeof(gpr), kAudioPort, tok, AR_OP_GRAPH_CLOSE, closeList, closeCount), ArBasicResult, AR_OP_GRAPH_CLOSE);
        }
        capOpen = false;
        micOpen = false;
        IOSleep(250);
    };

    auto stopMic = [&]() {
        if (!micActive) return;
        const uint32_t micDown[2] = { AR_SG_CAPTURE, AR_SG_MIC };
        (void)sendStep(ar_graph_command_list(gpr, sizeof(gpr), kAudioPort, tok, AR_OP_GRAPH_STOP, micDown, 2u), ArBasicResult, AR_OP_GRAPH_STOP);
        (void)sendStep(ar_graph_command_list(gpr, sizeof(gpr), kAudioPort, tok, AR_OP_GRAPH_CLOSE, micDown, 2u), ArBasicResult, AR_OP_GRAPH_CLOSE);
        IOLockLock(sc->lock);
        sc->readTail = sc->readHead;
        IOLockUnlock(sc->lock);
        micActive = false;
        capOpen = false;
        micOpen = false;
        audioLog("mic stop rd=%u frames=%llu peak=%d nz=%u",
                 micReads, static_cast<unsigned long long>(micWritePos), micPeak, micNz);
    };

    bool voiceDevOpened = false;
    bool voiceStrmOpened = false;
    bool voiceTxDevOpened = false;
    bool voiceTxOpened = false;
    bool voiceStarted = false;
    bool voiceTxStarted = false;
    bool voiceActive = false;
    bool voiceWantRcv = true;
    bool voicePaLogged = false;
    uint32_t voiceSub = 0u;
    uint64_t voiceStartMs = 0ULL;

    auto stopVoiceRx = [&]() {
        powerOffPAs();
        if (voiceStarted) {
            uint32_t stopSgs[6];
            uint32_t stopCount = 0u;
            if (voiceTxStarted) {
                stopSgs[stopCount++] = AR_SG_VOICE_TX_STRM;
                stopSgs[stopCount++] = AR_SG_VOICE_TX_PP;
                stopSgs[stopCount++] = AR_SG_VOICE_TX_DEV;
            }
            stopSgs[stopCount++] = AR_SG_VOICE_RX_STRM;
            stopSgs[stopCount++] = AR_SG_VOICE_RX_PP;
            stopSgs[stopCount++] = AR_SG_VOICE_RX_DEV;
            if (!sendStep(ar_graph_command_list(gpr, sizeof(gpr), kAudioPort, tok, AR_OP_GRAPH_STOP, stopSgs, stopCount), ArBasicResult, AR_OP_GRAPH_STOP)) {
                audioLog("ZORN voice stop warn err=0x%x", static_cast<unsigned>(cmdErr));
            }
            voiceStarted = false;
            voiceTxStarted = false;
        }
        uint32_t closeSgs[6];
        uint32_t closeCount = 0u;
        if (voiceTxOpened) {
            closeSgs[closeCount++] = AR_SG_VOICE_TX_STRM;
            closeSgs[closeCount++] = AR_SG_VOICE_TX_PP;
        }
        if (voiceTxDevOpened) closeSgs[closeCount++] = AR_SG_VOICE_TX_DEV;
        if (voiceStrmOpened) {
            closeSgs[closeCount++] = AR_SG_VOICE_RX_STRM;
            closeSgs[closeCount++] = AR_SG_VOICE_RX_PP;
        }
        if (voiceDevOpened) closeSgs[closeCount++] = AR_SG_VOICE_RX_DEV;
        if (closeCount) {
            if (!sendStep(ar_graph_command_list(gpr, sizeof(gpr), kAudioPort, tok, AR_OP_GRAPH_CLOSE, closeSgs, closeCount), ArBasicResult, AR_OP_GRAPH_CLOSE)) {
                audioLog("ZORN voice close warn err=0x%x", static_cast<unsigned>(cmdErr));
            }
            voiceTxOpened = false;
            voiceTxDevOpened = false;
            voiceStrmOpened = false;
            voiceDevOpened = false;
        }
        IOLockLock(sc->lock);
        sc->readTail = sc->readHead;
        IOLockUnlock(sc->lock);
        voiceActive = false;
        activeReceiverRoute = false;
        voicePaLogged = false;
        audioLog("ZORN voice stop");
    };

    auto startVoiceRx = [&](uint32_t sub, bool enablePa, bool receiverOnly, uint32_t *outStep, int32_t *outErr) -> bool {
        if (outStep) *outStep = 0u;
        if (outErr) *outErr = 0;
        if (micActive) stopMic();
        if (running) stopOutput();

        for (unsigned pin : kTdmPins) {
            wr32(tlmm.va, pin * 0x1000u, (1u << 2) | (3u << 6));
        }

        auto failVoice = [&](uint32_t step) -> bool {
            houji_adsp_read_crash();
            audioLog("ZORN voice fail step=0x%x err=0x%x", step, static_cast<unsigned>(cmdErr));
            if (outStep) *outStep = step;
            if (outErr) *outErr = cmdErr;
            stopVoiceRx();
            return false;
        };

        const uint32_t vsid = (sub == 1u) ? AR_VSID_SIM2 : AR_VSID_SIM1;
        if (!sendStep(ar_open_voice_rx_dev(gpr, sizeof(gpr), kAudioPort, tok), ArBasicResult, AR_OP_GRAPH_OPEN)) {
            return failVoice(0x31u);
        }
        voiceDevOpened = true;
        if (!sendStep(ar_config_voice_rx_dev(gpr, sizeof(gpr), kAudioPort, tok, &fmt, kSpeakerLaneMask, kSpeakerSyncMode, kSpeakerDataDelay), ArBasicResult, AR_OP_SET_CFG)) {
            return failVoice(0x32u);
        }

        const uint32_t oobLen = ar_build_voice_rx_stream_payload(bufVa + kOobOffset, 4096u, vsid);
        if (!oobLen) {
            cmdErr = -ENOMEM;
            return failVoice(0x33u);
        }
        __asm__ volatile("dsb sy" ::: "memory");
        if (!sendStep(ar_open_oob(gpr, sizeof(gpr), kAudioPort, tok, dspBase + kOobOffset, memHandle, oobLen), ArBasicResult, AR_OP_GRAPH_OPEN)) {
            return failVoice(0x34u);
        }
        voiceStrmOpened = true;

        // Hard <= 30% safety ceiling on Voice RX.
        if (!sendStep(ar_config_voice_rx_stream(gpr, sizeof(gpr), kAudioPort, tok, &fmt, AR_GAIN_Q13_30PCT), ArBasicResult, AR_OP_SET_CFG)) {
            return failVoice(0x35u);
        }

        auto dropVoiceTx = [&](uint32_t txStep) {
            audioLog("ZORN voice tx warn step=0x%x err=0x%x", txStep, static_cast<unsigned>(cmdErr));
            uint32_t txClose[3];
            uint32_t txCloseCount = 0u;
            if (voiceTxOpened) {
                txClose[txCloseCount++] = AR_SG_VOICE_TX_STRM;
                txClose[txCloseCount++] = AR_SG_VOICE_TX_PP;
            }
            if (voiceTxDevOpened) txClose[txCloseCount++] = AR_SG_VOICE_TX_DEV;
            if (txCloseCount) {
                (void)sendStep(ar_graph_command_list(gpr, sizeof(gpr), kAudioPort, tok, AR_OP_GRAPH_CLOSE, txClose, txCloseCount), ArBasicResult, AR_OP_GRAPH_CLOSE);
            }
            voiceTxOpened = false;
            voiceTxDevOpened = false;
            voiceTxStarted = false;
        };
        if (ensureVoiceTxPrm()) {
            (void)ensureVoiceMicHw();
        }
        const ArFormat txFmt = { 16000u, 16u, 1u };
        if (!sendStep(ar_open_voice_tx_dev(gpr, sizeof(gpr), kAudioPort, tok), ArBasicResult, AR_OP_GRAPH_OPEN)) {
            dropVoiceTx(0x40u);
        } else {
            voiceTxDevOpened = true;
            if (!sendStep(ar_config_mic_device(gpr, sizeof(gpr), kAudioPort, tok, &micFmt, 1u), ArBasicResult, AR_OP_SET_CFG)) {
                dropVoiceTx(0x41u);
            } else {
                const uint32_t txOobLen = ar_build_voice_tx_stream_payload(bufVa + kOobOffset, 4096u, vsid);
                if (!txOobLen) {
                    cmdErr = -ENOMEM;
                    dropVoiceTx(0x42u);
                } else {
                    __asm__ volatile("dsb sy" ::: "memory");
                    if (!sendStep(ar_open_oob(gpr, sizeof(gpr), kAudioPort, tok, dspBase + kOobOffset, memHandle, txOobLen), ArBasicResult, AR_OP_GRAPH_OPEN)) {
                        dropVoiceTx(0x42u);
                    } else {
                        voiceTxOpened = true;
                        if (!sendStep(ar_config_voice_tx_stream(gpr, sizeof(gpr), kAudioPort, tok, &txFmt), ArBasicResult, AR_OP_SET_CFG)) {
                            dropVoiceTx(0x43u);
                        }
                    }
                }
            }
        }

        if (!sendStep(ar_config_voice_vcpm(gpr, sizeof(gpr), kAudioPort, tok, vsid), ArBasicResult, AR_OP_SET_CFG)) {
            audioLog("ZORN voice vcpm cfg warn err=0x%x", static_cast<unsigned>(cmdErr));
        }

        uint32_t startSgs[6] = { AR_SG_VOICE_RX_DEV, AR_SG_VOICE_RX_PP, AR_SG_VOICE_RX_STRM,
                                 AR_SG_VOICE_TX_DEV, AR_SG_VOICE_TX_PP, AR_SG_VOICE_TX_STRM };
        uint32_t startCount = (voiceTxDevOpened && voiceTxOpened) ? 6u : 3u;
        if (!sendStep(ar_graph_command_list(gpr, sizeof(gpr), kAudioPort, tok, AR_OP_GRAPH_PREPARE, startSgs, startCount), ArBasicResult, AR_OP_GRAPH_PREPARE)) {
            if (startCount == 6u) {
                dropVoiceTx(0x45u);
                startCount = 3u;
                if (!sendStep(ar_graph_command_list(gpr, sizeof(gpr), kAudioPort, tok, AR_OP_GRAPH_PREPARE, startSgs, startCount), ArBasicResult, AR_OP_GRAPH_PREPARE)) {
                    return failVoice(0x36u);
                }
            } else {
                return failVoice(0x36u);
            }
        }
        if (!sendStep(ar_graph_command_list(gpr, sizeof(gpr), kAudioPort, tok, AR_OP_GRAPH_START, startSgs, startCount), ArBasicResult, AR_OP_GRAPH_START)) {
            if (startCount == 6u) {
                dropVoiceTx(0x46u);
                startCount = 3u;
                if (!sendStep(ar_graph_command_list(gpr, sizeof(gpr), kAudioPort, tok, AR_OP_GRAPH_PREPARE, startSgs, startCount), ArBasicResult, AR_OP_GRAPH_PREPARE)) {
                    return failVoice(0x36u);
                }
                if (!sendStep(ar_graph_command_list(gpr, sizeof(gpr), kAudioPort, tok, AR_OP_GRAPH_START, startSgs, startCount), ArBasicResult, AR_OP_GRAPH_START)) {
                    return failVoice(0x37u);
                }
            } else {
                return failVoice(0x37u);
            }
        }
        voiceStarted = true;
        voiceTxStarted = (startCount == 6u);

        if (enablePa) {
            (void)setupClocksAndPins(gcc, tlmm);
            (void)prepareI2c(gcc, se, *geni);
            int32_t paErr = 0;
            if (!applyPaRoute(receiverOnly, &paErr)) {
                cmdErr = paErr;
                return failVoice(0x38u);
            }
            activeReceiverRoute = receiverOnly;
            activeRoute = receiverOnly ? NATIVE_IOA2_ROUTE_RECEIVER : NATIVE_IOA2_ROUTE_SPEAKER;
            __atomic_store_n(&ioa2->active_route, activeRoute, __ATOMIC_RELEASE);
        }
        voiceSub = sub;
        voiceActive = true;
        voiceStartMs = nowMs();
        voicePaLogged = false;
        audioLog("ZORN voice active: sub=%u vsid=0x%x tx=%u pa=%u rcv=%u gain=0x%x",
                 sub, vsid, unsigned(voiceTxStarted), unsigned(enablePa),
                 unsigned(receiverOnly), AR_GAIN_Q13_30PCT);
        return true;
    };

    // One-shot muted Voice RX/TX boot self-test before entering the service loop.
    {
        uint32_t stStep = 0u;
        int32_t stErr = 0;
        const bool ok = startVoiceRx(0u, false, true, &stStep, &stErr);
        const unsigned txOk = ok ? unsigned(voiceTxStarted) : 0u;
        if (ok) {
            IOSleep(50);
            stopVoiceRx();
        }
        audioLog("ZORN voice selftest: rc=%d step=0x%x err=0x%x tx=%u",
                 ok ? 0 : -1, stStep, static_cast<unsigned>(stErr), txOk);
    }

    uint64_t lastPingMs = nowMs();
    uint32_t pingOk = 0u, pingFail = 0u;

    for (;;) {
        const uint32_t seenWake = __atomic_load_n(&sc->wakeSeq, __ATOMIC_ACQUIRE);
        if (__atomic_load_n(&gPaRebootMuted, __ATOMIC_ACQUIRE)) {
            if (voiceActive) stopVoiceRx();
            if (micActive) stopMic();
            if (running) stopOutput();
            IOSleep(20);
            continue;
        }

        const bool spkRun = __atomic_load_n(&ioa2->speaker_running, __ATOMIC_ACQUIRE) != 0u;
        const bool rcvRun = __atomic_load_n(&ioa2->receiver_running, __ATOMIC_ACQUIRE) != 0u;
        const bool micRun = __atomic_load_n(&ioa2->mic_running, __ATOMIC_ACQUIRE) != 0u;
        const bool wantOut = spkRun || rcvRun;
        const uint32_t wanted = __atomic_load_n(&ioa2->wanted_route, __ATOMIC_ACQUIRE);
        const bool wantReceiverOnly = rcvRun && (!spkRun || wanted == NATIVE_IOA2_ROUTE_RECEIVER);
        const uint32_t epoch = __atomic_load_n(&ioa2->output_epoch, __ATOMIC_ACQUIRE);

        const bool wantVoice = __atomic_load_n(&gVoiceWant, __ATOMIC_ACQUIRE) != 0u;
        const uint32_t wantVoiceSub = __atomic_load_n(&gVoiceSub, __ATOMIC_ACQUIRE);
        if (wantVoice) {
            if (!voiceActive || voiceSub != wantVoiceSub) {
                if (voiceActive) stopVoiceRx();
                voiceWantRcv = !(spkRun && !rcvRun);
                uint32_t vStep = 0u;
                int32_t vErr = 0;
                if (!startVoiceRx(wantVoiceSub, true, voiceWantRcv, &vStep, &vErr)) {
                    IOSleep(250);
                } else {
                    setStage(12);
                }
            } else {
                if (spkRun && !rcvRun) voiceWantRcv = false;
                else if (rcvRun && !spkRun) voiceWantRcv = true;
                else if (spkRun && rcvRun) voiceWantRcv = (wanted == NATIVE_IOA2_ROUTE_RECEIVER);
                if (activeReceiverRoute != voiceWantRcv) {
                    int32_t paErr = 0;
                    if (applyPaRoute(voiceWantRcv, &paErr)) {
                        activeReceiverRoute = voiceWantRcv;
                        activeRoute = voiceWantRcv ? NATIVE_IOA2_ROUTE_RECEIVER : NATIVE_IOA2_ROUTE_SPEAKER;
                        __atomic_store_n(&ioa2->active_route, activeRoute, __ATOMIC_RELEASE);
                        voiceStartMs = nowMs();
                        voicePaLogged = false;
                        audioLog("ZORN voice route switch: rcv=%u", unsigned(voiceWantRcv));
                    } else {
                        audioLog("ZORN voice route switch fail err=0x%x", static_cast<unsigned>(paErr));
                        stopVoiceRx();
                    }
                }
            }
            if (voiceActive && !voicePaLogged && (nowMs() - voiceStartMs >= 250ULL)) {
                readAndLogPaStatus();
                voicePaLogged = true;
            }
            native_ioa2_audio_tick();
            IOSleep(10);
            continue;
        }
        if (voiceActive) {
            stopVoiceRx();
            voiceWantRcv = true;
            setStage(11);
        }

        if (wantOut) {
            stopAskedMs = 0u;
            if (!running) {
                startOutput(wantReceiverOnly, epoch);
            } else if (activeReceiverRoute != wantReceiverOnly || epoch != lastOutputEpoch) {
                if (activeReceiverRoute != wantReceiverOnly) {
                    int32_t paErr = 0;
                    if (!applyPaRoute(wantReceiverOnly, &paErr)) {
                        zorn_audio_stats[1] = static_cast<int32_t>((0x29u << 24) | (static_cast<uint32_t>(paErr) & 0xffffffu));
                        stopOutput();
                    } else {
                        activeReceiverRoute = wantReceiverOnly;
                        activeRoute = wantReceiverOnly ? NATIVE_IOA2_ROUTE_RECEIVER : NATIVE_IOA2_ROUTE_SPEAKER;
                        __atomic_store_n(&ioa2->active_route, activeRoute, __ATOMIC_RELEASE);
                        audioLog("audio route switch rcv=%u", unsigned(wantReceiverOnly));
                    }
                }
                if (running) {
                    resetOutputSync(true, epoch);
                }
            }
            if (running) {
                pumpOutput(true);
            }
        } else if (running) {
            if (!stopAskedMs) {
                stopAskedMs = nowMs();
                if (!statusRead && playedPeriods >= 10u) readAndLogPaStatus();
                pumpOutput(false);
            } else if (nowMs() - stopAskedMs >= kKeepMs) {
                stopAskedMs = 0u;
                stopOutput();
            } else {
                pumpOutput(false);
            }
        }

        if (micRun && !micActive) {
            startMic();
        } else if (!micRun && micActive) {
            stopMic();
        }

        if (micActive) {
            const uint32_t curInEpoch = __atomic_load_n(&ioa2->input_epoch, __ATOMIC_ACQUIRE);
            if (curInEpoch != lastInputEpoch) {
                if (ioa2->mic_ring) {
                    bzero(ioa2->mic_ring, NATIVE_IOA2_RING_FRAMES * sizeof(int16_t));
                }
                lastInputEpoch = curInEpoch;
                inAnchorHost = __atomic_load_n(&ioa2->mic_anchor_host, __ATOMIC_ACQUIRE);
                if (!inAnchorHost) inAnchorHost = mach_absolute_time();
                micWritePos = currentTargetInSample();
                micEpochFrames = 0ULL;
            }
            SpfContext::ReadDone batch[4];
            uint32_t count = 0u;
            IOLockLock(sc->lock);
            while (sc->readTail != sc->readHead && count < 4u) {
                batch[count++] = sc->reads[sc->readTail % 4u];
                sc->readTail++;
            }
            IOLockUnlock(sc->lock);
            for (uint32_t i = 0u; i < count; ++i) {
                const SpfContext::ReadDone &r = batch[i];
                const uint64_t baseOff = dspBase + kCapOffset;
                const uint32_t slotOff = (r.address >= baseOff && r.address - baseOff < 8192ULL)
                    ? static_cast<uint32_t>(r.address - baseOff)
                    : 0xffffffffu;
                if (r.status == 0u && (slotOff == 0u || slotOff == 4096u) && r.offset <= 4096u) {
                    __asm__ volatile("dsb sy" ::: "memory");
                    const uint32_t avail = (r.data_bytes <= 4096u - r.offset) ? r.data_bytes : 0u;
                    const uint32_t frames = avail / 2u;
                    const uint8_t *src = bufVa + kCapOffset + slotOff + r.offset;
                    if (ioa2->mic_ring && frames > 0u) {
                        const uint64_t targetIn = currentTargetInSample();
                        if (micWritePos + 1920ULL < targetIn || micWritePos > targetIn + 1920ULL) {
                            if (targetIn > micWritePos && (targetIn - micWritePos) < NATIVE_IOA2_RING_FRAMES) {
                                const uint64_t gap = targetIn - micWritePos;
                                for (uint64_t g = 0; g < gap; ++g) {
                                    ioa2->mic_ring[static_cast<uint32_t>((micWritePos + g) % NATIVE_IOA2_RING_FRAMES)] = 0;
                                }
                            }
                            micWritePos = targetIn;
                        }
                        for (uint32_t k = 0u; k < frames; ++k) {
                            int16_t s = 0;
                            memcpy(&s, src + k * 2u, 2u);
                            const int32_t a = (s < 0) ? -static_cast<int32_t>(s) : static_cast<int32_t>(s);
                            if (a > micPeak) micPeak = a;
                            if (s != 0) ++micNz;
                            ioa2->mic_ring[(micWritePos + k) % NATIVE_IOA2_RING_FRAMES] = s;
                        }
                        micWritePos += frames;
                        micEpochFrames += frames;
                        ++micReads;
                        if (!micFirstNzLogged && micNz > 0u) {
                            micFirstNzLogged = true;
                            audioLog("mic first nz: rd=%u bytes=%u peak=%d nz=%u",
                                     micReads, r.data_bytes, micPeak, micNz);
                        }
                        const uint64_t micNow = mach_absolute_time();
                        if (inAnchorHost && micNow > inAnchorHost) {
                            native_ioa2_on_input_dma(micEpochFrames, micNow);
                        }
                    }
                }
                const uint32_t nextCapSlot = (slotOff == 4096u) ? 1u : 0u;
                (void)submitCap(nextCapSlot);
            }
        }

        uint32_t lastSeenDone = 0u;
        if (running) {
            IOLockLock(sc->lock);
            const uint32_t doneNow = sc->writeDoneCount;
            IOLockUnlock(sc->lock);
            lastSeenDone = doneNow;
            const uint64_t targetDone = static_cast<uint64_t>(doneNow - baseDone);
            bool progressed = false;
            while (playedPeriods < targetDone) {
                progressed = true;
                if (inFlight) --inFlight;
                ++playedPeriods;
                if (!stat100Logged && playedPeriods == 100u && nzPeriods > 0u) {
                    stat100Logged = true;
                    audioLog("audio diag: played=%llu nz=%u holes=%u raw=%d pk=%d lead=%lld/%lld resync=%u",
                             static_cast<unsigned long long>(playedPeriods),
                             nzPeriods, holePeriods, rawPeak, zorn_audio_svc_stats[7],
                             static_cast<long long>(minLead == INT64_MAX ? 0LL : minLead),
                             static_cast<long long>(maxLead == INT64_MIN ? 0LL : maxLead),
                             resyncCount);
                }
                pumpOutput(wantOut);
            }
            if (progressed) {
                idleLoops = 0u;
            } else {
                ++idleLoops;
                if (inFlight > 0u && (idleLoops % 5u) == 0u) houji_adsp_kick_poll();
            }
            native_ioa2_audio_tick();
            uint64_t deadline = 0ULL;
            clock_interval_to_deadline(10u, kMillisecondScale, &deadline);
            assert_wait_deadline(reinterpret_cast<event_t>(sc), THREAD_UNINT, deadline);
            IOLockLock(sc->lock);
            const bool pending = (sc->writeDoneCount != lastSeenDone) ||
                                 (sc->readTail != sc->readHead) ||
                                 (__atomic_load_n(&sc->wakeSeq, __ATOMIC_ACQUIRE) != seenWake);
            IOLockUnlock(sc->lock);
            if (pending) clear_wait(current_thread(), THREAD_AWAKENED);
            else (void)thread_block(THREAD_CONTINUE_NULL);
        } else if (micActive) {
            houji_adsp_kick_poll();
            native_ioa2_audio_tick();
            IOLockLock(sc->lock);
            lastSeenDone = sc->writeDoneCount;
            IOLockUnlock(sc->lock);
            uint64_t deadline = 0ULL;
            clock_interval_to_deadline(10u, kMillisecondScale, &deadline);
            assert_wait_deadline(reinterpret_cast<event_t>(sc), THREAD_UNINT, deadline);
            IOLockLock(sc->lock);
            const bool pending = (sc->writeDoneCount != lastSeenDone) ||
                                 (sc->readTail != sc->readHead) ||
                                 (__atomic_load_n(&sc->wakeSeq, __ATOMIC_ACQUIRE) != seenWake);
            IOLockUnlock(sc->lock);
            if (pending) clear_wait(current_thread(), THREAD_AWAKENED);
            else (void)thread_block(THREAD_CONTINUE_NULL);
        } else {
            const uint64_t pingPeriodMs = (pingFail >= 4u) ? 5000ULL : 1000ULL;
            if (!wantOut && (nowMs() - lastPingMs >= pingPeriodMs)) {
                GprPacket q{};
                q.dst_domain = GPR_DOMAIN_ADSP;
                q.src_domain = GPR_DOMAIN_APPS;
                q.src_port = kAudioPort;
                q.dst_port = GPR_PORT_APM;
                q.token = tok;
                q.opcode = GPR_OP_APM_GET_SPF_STATE;
                const uint32_t plen = gpr_encode(gpr, sizeof(gpr), &q, nullptr, 0);
                if (sendArCmd(ch, sc, gpr, plen, tok++, GPR_OP_APM_SPF_STATE, ArFrameworkState, &ans, &cmdErr, 500u)) {
                    ++pingOk;
                } else {
                    ++pingFail;
                    houji_adsp_read_crash();
                }
                zorn_audio_ar_diag[6] = (pingOk & 0xffffu) | ((pingFail & 0xffffu) << 16);
                lastPingMs = nowMs();
            }
            IOLockLock(sc->lock);
            lastSeenDone = sc->writeDoneCount;
            IOLockUnlock(sc->lock);
            uint64_t deadline = 0ULL;
            clock_interval_to_deadline(20u, kMillisecondScale, &deadline);
            assert_wait_deadline(reinterpret_cast<event_t>(sc), THREAD_UNINT, deadline);
            IOLockLock(sc->lock);
            const bool pending = (sc->writeDoneCount != lastSeenDone) ||
                                 (sc->readTail != sc->readHead) ||
                                 (__atomic_load_n(&sc->wakeSeq, __ATOMIC_ACQUIRE) != seenWake);
            IOLockUnlock(sc->lock);
            if (pending) clear_wait(current_thread(), THREAD_AWAKENED);
            else (void)thread_block(THREAD_CONTINUE_NULL);
        }
    }
}

void audioWorkerThread(void *, wait_result_t) {
    setStage(1);
    // Publish Actuator ('pact') and AHSFirmwareReadyNotifier early inside V57AP VirtualAudio's ~8s window.
    NativeIOA2Config actCfg = {};
    native_ioa2_config_init_defaults(&actCfg);
    if (detectTimebaseHz() < 22000000ULL) {
        native_ioa2_config_set_slew_19_2mhz(&actCfg);
    }
    actCfg.endpoint_mask = NATIVE_IOA2_EP_ACTUATOR;
    actCfg.enable_actuator = true;
    actCfg.actuator_ops = &kNoopActuatorOps;
    actCfg.publish_ahs_ready = true;
    actCfg.manufacturer = "Apple";
    actCfg.service_counters = zorn_audio_svc_stats;
    int actRc = -1;
    for (unsigned i = 0; i < 6u; ++i) {
        actRc = native_ioa2_audio_publish_actuator(&actCfg);
        if (actRc == 0) break;
        IOSleep(500);
    }
    audioLog("NativeIOA2 early actuator rc=%d", actRc);

    // Wait until GPU addon is mounted and GPU bring-up (incl. ZAP PAS 13 SCM) has finished.
    for (unsigned i = 0; i < 600u; ++i) {
        if (&native_gpu_addon_stage && native_gpu_addon_stage >= 1) break;
        IOSleep(100);
    }
    for (unsigned i = 0; i < 200u; ++i) {
        if (!&zorn_gpu27_done || __atomic_load_n(&zorn_gpu27_done, __ATOMIC_ACQUIRE) != 0) break;
        IOSleep(100);
    }
    audioLog("gpu27 wait done=%d",
             &zorn_gpu27_done ? (int)__atomic_load_n(&zorn_gpu27_done, __ATOMIC_ACQUIRE) : -1);
    IOSleep(500);

    Region gcc{}, tlmm{}, se{};
    if (!mapRegion(kGccBase, kGccSize, gcc) ||
        !mapRegion(kTlmmBase, kTlmmSize, tlmm) ||
        !mapRegion(kQup1Se7Base, kQup1Se7Size, se)) {
        setStage(-2, -ENOMEM);
        thread_terminate(current_thread());
        return;
    }

    if (!setupClocksAndPins(gcc, tlmm)) {
        setStage(-2, -ETIMEDOUT);
        thread_terminate(current_thread());
        return;
    }
    setStage(2);

    GeniI2c geni{};
    if (!prepareI2c(gcc, se, geni)) {
        setStage(-3, -ENXIO);
        thread_terminate(current_thread());
        return;
    }
    setStage(3);

    probeSmartPas(tlmm, &geni);
    setStage(4);

    bringupAdspAndSpf();
    if (zorn_audio_stats[0] == 8) {
        runAudioServiceLoop(gcc, tlmm, se, &geni);
    }
    thread_terminate(current_thread());
}

}  // namespace

extern "C" void zorn_audio_register_adsp_channel(void) {
    if (gAdspCh) return;
    SpfContext *sc = static_cast<SpfContext *>(IOMalloc(sizeof(SpfContext)));
    if (!sc) return;
    bzero(sc, sizeof(*sc));
    sc->lock = IOLockAlloc();
    if (!sc->lock) {
        IOFree(sc, sizeof(*sc));
        return;
    }
    nanoseconds_to_absolutetime(7000000ULL, &sc->pacedMinTicks);
    gpr_spf_init(&sc->spf, kAudioPort, 10u);
    const HoujiAdspClient client = { adspStateCb, adspRecvCb };
    HoujiAdspChannel *ch = houji_adsp_channel("adsp_apps", 512u, 20u, 0, &client, sc);
    if (!ch) {
        IOLockFree(sc->lock);
        IOFree(sc, sizeof(*sc));
        return;
    }
    gSpfCtx = sc;
    gAdspCh = ch;
}

extern "C" void zorn_audio_modem_call_list(const uint32_t *entries, uint32_t count) {
    uint32_t active = 0u, selSub = 0u, selId = 0u, selState = 0u;
    if (entries) {
        for (uint32_t i = 0u; i < count; ++i) {
            const uint32_t enc = entries[i * 3u];
            const uint32_t state = entries[i * 3u + 1u];
            const uint32_t dir = entries[i * 3u + 2u];
            if (state == 3u || (dir == 1u && state == 5u)) {
                active = 1u;
                selId = enc & 0xffu;
                selSub = (enc >> 8) & 1u;
                selState = state;
                break;
            }
        }
    }
    __atomic_store_n(&gVoiceSub, selSub, __ATOMIC_RELEASE);
    __atomic_store_n(&gVoiceCallId, selId, __ATOMIC_RELEASE);
    __atomic_store_n(&gVoiceCallState, selState, __ATOMIC_RELEASE);
    __atomic_store_n(&gVoiceWant, active, __ATOMIC_RELEASE);
    SpfContext *sc = __atomic_load_n(&gSpfCtx, __ATOMIC_ACQUIRE);
    if (sc) {
        __atomic_fetch_add(&sc->wakeSeq, 1u, __ATOMIC_RELEASE);
        thread_wakeup(reinterpret_cast<event_t>(sc));
    }
}

extern "C" void zorn_audio_pa_mute_for_reboot(void) {
    if (__atomic_exchange_n(&gPaRebootMuted, 1, __ATOMIC_ACQ_REL) != 0) return;
    if (!__atomic_load_n(&gPaRebootReady, __ATOMIC_ACQUIRE)) return;
    const uintptr_t seVa = gRebootSeVa;
    const uintptr_t tlmmVa = gRebootTlmmVa;
    if (!seVa || !tlmmVa) return;

    const GeniIo io = { geniIoRd, geniIoWr, reinterpret_cast<void *>(seVa) };
    GeniI2c rebootGeni{};
    if (geni_i2c_prepare(&rebootGeni, &io, 0x6cu, nullptr) == 0) {
        static const uint8_t kSoftOff[3] = { 0x13u, 0x03u, 0x81u };
        (void)i2cWriteBytesNoSleep(&rebootGeni, 0x6cu, kSoftOff, sizeof(kSoftOff));
        (void)i2cWriteBytesNoSleep(&rebootGeni, 0x6du, kSoftOff, sizeof(kSoftOff));
        IODelay(2000);
    }
    cfgTlmmGpioOut(tlmmVa, kPinSpkSw, 0);
}

extern "C" void zorn_audio_probe27(void) {
    uint32_t enabled = 0u;
    if (!PE_parse_boot_argn("audio", &enabled, sizeof(enabled)) || enabled == 0u) {
        return;
    }
    int32_t zero = 0;
    if (!__atomic_compare_exchange_n(&gScheduled, &zero, 1, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        return;
    }
    thread_t thread = THREAD_NULL;
    if (kernel_thread_start_priority(audioWorkerThread, nullptr, MAXPRI_KERNEL, &thread) == KERN_SUCCESS && thread != THREAD_NULL) {
        thread_deallocate(thread);
    } else {
        setStage(-1, -ENOMEM);
    }
}
