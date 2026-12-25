// SPDX-License-Identifier: BSD-2-Clause-Patent
/*
 * Milestone 2A audio bringup probe for K80 (SM8650-AB):
 *   1. Read-only GENI I2C Smart PA probe on QUP1 SE7 (0x00a9c000) with output disabled.
 *   2. ADSP boot + GLINK "adsp_apps" + AudioReach SPF readiness check.
 */
#include <IOKit/IOLib.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <kern/clock.h>
#include <pexpert/pexpert.h>
#include <kern/thread.h>
#include <libkern/c++/OSSharedPtr.h>
#include <string.h>
#include <sys/errno.h>

extern "C" {
#include "GeniI2c.h"
#include "ShengGpr.h"
#include "ShengAudioReach.h"
#include "SmmuBypass.h"
#include "ZornAudioAbi.h"

void zorn_audio_service_start(void);
extern volatile int32_t zorn_audio_svc_stats[8];

void zorn_mpss_preflight(void);
int zorn_modem_partition(uint64_t *blocks);
void zorn_modem_status(unsigned *stage, uint32_t *result, uint32_t *sense);
int houji_adsp_preflight(void);
void houji_adsp_run(void);
bool zorn26_wait_persistent_start_gpu(unsigned timeoutMs);
extern volatile int32_t native_adsp_stats[16];

typedef struct HoujiAdspChannel HoujiAdspChannel;
typedef struct {
    void (*state)(void *context, int up);
    void (*receive)(void *context, const uint8_t *data, uint32_t length);
} HoujiAdspClient;

HoujiAdspChannel *houji_adsp_channel(const char *name, uint32_t intent_size,
    uint32_t intent_count, int initiator, const HoujiAdspClient *client, void *context);
int houji_adsp_send(HoujiAdspChannel *channel, const void *data, uint32_t length);
void houji_adsp_kick_poll(void);
void houji_adsp_read_crash(void);
}

// [0] stage (1=started, 2=clocks/pins, 3=i2c_ready, 4=pa_probed, 5=modem_ok,
//            6=adsp_running, 7=glink_online, 8=spf_ready; negative on failure)
// [1] last error, [2] se_cfg, [3] pa_mask (bit0=0x6c, 1=0x6d, 2=0x34, 3=0x35),
// [4] id_6c, [5] id_6d, [6] id_34, [7] id_35, [8] modem_blocks,
// [9] adsp_stage, [10] adsp_err, [11] glink_online, [12] spf_ready,
// [13] spf_replies, [14] i2c_err_status, [15] adsp_ready_ms
extern "C" volatile int32_t zorn_audio_stats[16] = {
    0, 0, 0, 0, -1, -1, -1, -1, 0, 0, 0, 0, 0, 0, 0, 0
};
// [0] recv_count_after_spf, [1] last_op, [2] last_tok, [3] last_result_op,
// [4] last_status, [5] last_wait_tok, [6] ping_ok | (ping_fail << 16), [7] start_attempts,
// [8] alive_ms (ms from st=11 to last successful SPF ping)
extern "C" volatile uint32_t zorn_audio_ar_diag[9] = { 0, 0, 0, 0, 0, 0, 0, 0, 0 };

namespace {
constexpr uint64_t kGccBase    = 0x00100000ULL;
constexpr uint64_t kGccSize    = 0x00060000ULL;
constexpr uint64_t kTlmmBase   = 0x0f100000ULL;
constexpr uint64_t kTlmmSize   = 0x00100000ULL;
constexpr uint64_t kQup1Se7Base = 0x00a9c000ULL;
constexpr uint64_t kQup1Se7Size = 0x00004000ULL;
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
uintptr_t gRebootSeVa = 0;
uintptr_t gRebootTlmmVa = 0;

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

uint32_t rd32(uintptr_t base, uint32_t reg) {
    return *reinterpret_cast<volatile uint32_t *>(base + reg);
}

void wr32(uintptr_t base, uint32_t reg, uint32_t val) {
    *reinterpret_cast<volatile uint32_t *>(base + reg) = val;
    __asm__ volatile("dsb sy" ::: "memory");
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
    // 6mA drive strength (2 << 6) | OE (1 << 9), matching FDT sia91xx_gpio
    wr32(tlmm, ctl, (2u << 6) | (1u << 9));
    wr32(tlmm, ctl + 4u, level ? 2u : 0u);
}

bool setupClocksAndPins(const Region &gcc, const Region &tlmm) {
    // I2C SE7 (func=1, pull-up, 2mA) and TDM1 (func=1, no-pull, 8mA)
    wr32(tlmm.va, kPinI2cSda * 0x1000u, (1u << 2) | 3u);
    wr32(tlmm.va, kPinI2cScl * 0x1000u, (1u << 2) | 3u);
    for (unsigned pin : kTdmPins) {
        wr32(tlmm.va, pin * 0x1000u, (1u << 2) | (3u << 6));
    }
    // Keep speaker switch disabled (LOW) throughout read-only probing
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

bool i2cWriteBytes(GeniI2c *g, uint8_t addr, const uint8_t *bytes, uint32_t len) {
    g->address = addr;
    if (geni_i2c_start_write_bytes(g, bytes, len) != 0) return false;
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

bool i2cWriteBytesNoSleep(GeniI2c *g, uint8_t addr, const uint8_t *bytes, uint32_t len) {
    g->address = addr;
    if (geni_i2c_start_write_bytes(g, bytes, len) != 0) return false;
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
    // Keep speaker switch disabled and both SIA9187 PAs enabled (reset=0) for read-only check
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
};

SpfContext *gSpfCtx = nullptr;
HoujiAdspChannel *gAdspCh = nullptr;

// Shared memory & streaming state exposed to ZornAudioService.cpp / ZornAudio.driver
struct StreamingState {
    OSSharedPtr<IOBufferMemoryDescriptor> controlBuf;
    OSSharedPtr<IOBufferMemoryDescriptor> outRingBuf;
    ZornAudioControl *ctl = nullptr;
    int16_t *outRing = nullptr;
    volatile uint32_t serving = 0;
    volatile uint32_t want = 0;
};

StreamingState gStream{};

uint64_t nowMs() {
    uint64_t ns = 0;
    absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
    return ns / 1000000ULL;
}

uint64_t framesNow() {
    if (!gStream.ctl || !gStream.ctl->ticks_per_frame_q32) return 0;
    const uint64_t now = mach_absolute_time();
    const uint64_t anchor = gStream.ctl->out_anchor_host;
    return (now > anchor)
        ? static_cast<uint64_t>((static_cast<__uint128_t>(now - anchor) << 32) / gStream.ctl->ticks_per_frame_q32)
        : 0ULL;
}

bool setupSharedRings() {
    constexpr uint32_t kControlBytes = 4096u;
    constexpr uint32_t kOutRingBytes = ZORN_AUDIO_RING_FRAMES * ZORN_AUDIO_OUT_CHANNELS * 2u;
    gStream.controlBuf = OSSharedPtr<IOBufferMemoryDescriptor>(
        IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task, kIOMemoryKernelUserShared, kControlBytes),
        OSNoRetain);
    gStream.outRingBuf = OSSharedPtr<IOBufferMemoryDescriptor>(
        IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task, kIOMemoryKernelUserShared, kOutRingBytes),
        OSNoRetain);
    if (!gStream.controlBuf || !gStream.outRingBuf) return false;
    gStream.ctl = static_cast<ZornAudioControl *>(gStream.controlBuf->getBytesNoCopy());
    gStream.outRing = static_cast<int16_t *>(gStream.outRingBuf->getBytesNoCopy());
    if (!gStream.ctl || !gStream.outRing) return false;

    bzero(gStream.ctl, kControlBytes);
    bzero(gStream.outRing, kOutRingBytes);

    mach_timebase_info_data_t tb{};
    clock_timebase_info(&tb);
    ZornAudioControl *c = gStream.ctl;
    c->rate = ZORN_AUDIO_RATE;
    c->out_channels = ZORN_AUDIO_OUT_CHANNELS;
    c->period_frames = ZORN_AUDIO_PERIOD_FRAMES;
    c->ring_frames = ZORN_AUDIO_RING_FRAMES;
    c->lead_frames = 14400u; // 300 ms initial lead
    c->ticks_per_frame_q32 = static_cast<uint64_t>(
        (static_cast<__uint128_t>(1000000000ULL) * tb.denom << 32) /
        (static_cast<uint64_t>(ZORN_AUDIO_RATE) * tb.numer));
    c->out_anchor_host = mach_absolute_time();
    c->version = ZORN_AUDIO_VERSION;
    __atomic_store_n(&c->magic, ZORN_AUDIO_MAGIC, __ATOMIC_RELEASE);
    return true;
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
    SpfContext *sc = static_cast<SpfContext *>(ctx);
    IOLockLock(sc->lock);
    if (sc->spfDone == 0) {
        zorn_audio_stats[13] = zorn_audio_stats[13] + 1;
        const int r = gpr_spf_receive(&sc->spf, data, length);
        if (r == SpfIsReady || r == SpfDone) {
            sc->spfDone = (r == SpfIsReady) ? 1 : -1;
            zorn_audio_stats[12] = (r == SpfIsReady) ? 1 : 0;
            thread_wakeup(reinterpret_cast<event_t>(sc));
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
            }
            const bool matchTok = (ans.token == sc->waitToken);
            const bool matchBasic = (ans.opcode == GPR_OP_BASIC_RESULT && sc->waitOpcode != 0u && ans.result_opcode == sc->waitOpcode);
            const bool matchMap = (ans.opcode == AR_OP_MEM_MAP_DONE && sc->waitOpcode == AR_OP_MEM_MAP);
            const bool matchSpf = (ans.opcode == GPR_OP_APM_SPF_STATE && sc->waitOpcode == GPR_OP_APM_SPF_STATE);
            if (sc->waiting && (matchTok || matchBasic || matchMap || matchSpf)) {
                sc->lastAns = ans;
                sc->gotReply = true;
                sc->waiting = false;
            }
        }
    }
    IOLockUnlock(sc->lock);
}

bool sendArCmd(HoujiAdspChannel *ch, SpfContext *sc, const uint8_t *pkt, uint32_t len,
               uint32_t token, uint32_t expectedOpcode, int expectedKind, ArAnswer *outAns, int32_t *outErr,
               uint32_t timeoutMs = 2000u) {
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
    if (expectedKind == ArFrameworkState && ans.opcode == GPR_OP_APM_SPF_STATE && ans.status == 1u) {
        return true;
    }
    if (outErr) *outErr = static_cast<int32_t>(ans.opcode ? ans.opcode : EPROTO);
    return false;
}

void fillTonePeriod(volatile uint32_t *dst, unsigned periodIdx, unsigned totalPeriods, unsigned frames, uint32_t freqHz) {
    (void)totalPeriods;
    // 64-entry Q15 quarter-sine LUT, scaled to peak +/-6550 (-14.0 dB, 20.0% << 30% safety cap)
    static constexpr int16_t kQuarterSin[65] = {
           0,   49,   98,  147,  196,  245,  294,  343,  391,  439,  487,  535,  583,  630,  676,  722,
         768,  813,  858,  902,  945,  988, 1030, 1072, 1113, 1153, 1192, 1231, 1269, 1306, 1342, 1378,
        1414, 1448, 1482, 1515, 1546, 1577, 1607, 1637, 1665, 1692, 1719, 1744, 1769, 1793, 1815, 1837,
        1858, 1877, 1896, 1913, 1929, 1945, 1959, 1972, 1984, 1994, 2000, 2000, 2000, 2000, 2000, 2000,
        2000
    };
    auto sin256 = [](uint32_t ph) -> int32_t {
        const uint32_t q = ph & 255u;
        const uint32_t s = q & 63u;
        int32_t v = 0;
        if (q < 64u) v = kQuarterSin[s];
        else if (q < 128u) v = (s == 0u) ? 2000 : kQuarterSin[64u - s];
        else if (q < 192u) v = -kQuarterSin[s];
        else v = (s == 0u) ? -2000 : -kQuarterSin[64u - s];
        return v;
    };
    // 3 beeps x 60 periods (0.35 s tone + 0.25 s silence = 0.60 s per beep, 1.8 s total)
    const unsigned localPeriod = periodIdx % 60u;
    if (localPeriod >= 35u) {
        for (unsigned f = 0; f < frames; ++f) {
            dst[2u * f] = 0u;
            dst[2u * f + 1u] = 0u;
        }
        return;
    }
    const uint64_t beepBaseFrame = static_cast<uint64_t>(localPeriod) * frames;
    const uint64_t beepTotalFrames = 35ULL * frames;
    const uint64_t fadeFrames = 2ULL * frames; // 20 ms fade-in & fade-out per beep
    const uint64_t phaseScale = static_cast<uint64_t>(freqHz) * 256ULL;
    for (unsigned f = 0; f < frames; ++f) {
        const uint64_t bFrame = beepBaseFrame + f;
        const uint32_t phase = static_cast<uint32_t>((bFrame * phaseScale) / 48000ULL) & 255u;
        int32_t sample = (sin256(phase) * 6550) / 2000;
        if (bFrame < fadeFrames) {
            sample = static_cast<int32_t>((static_cast<int64_t>(sample) * static_cast<int64_t>(bFrame)) / static_cast<int64_t>(fadeFrames));
        } else if (bFrame + fadeFrames >= beepTotalFrames) {
            const uint64_t rem = (beepTotalFrames > bFrame) ? (beepTotalFrames - bFrame) : 0ULL;
            sample = static_cast<int32_t>((static_cast<int64_t>(sample) * static_cast<int64_t>(rem)) / static_cast<int64_t>(fadeFrames));
        }
        if (sample > 6550) sample = 6550;
        if (sample < -6550) sample = -6550;
        const uint32_t s32 = static_cast<uint32_t>(sample) << 16u;
        dst[2u * f] = s32;
        dst[2u * f + 1u] = s32;
    }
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

    // Serialize with ADSP reads through the shared FAT block cache.
    int probe = 0;
    if (PE_parse_boot_argn("zorn_mpss_probe", &probe, sizeof(probe)) && probe == 1)
        zorn_mpss_preflight();

    if (!houji_adsp_preflight()) {
        setStage(-6, -EIO);
        return;
    }
    thread_t adspTh = THREAD_NULL;
    if (kernel_thread_start(adspRunnerThread, nullptr, &adspTh) != KERN_SUCCESS) {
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

void runAudioServiceLoop(const Region &gcc, const Region &tlmm, const Region &se, GeniI2c *geni) {
    SpfContext *sc = gSpfCtx;
    HoujiAdspChannel *ch = gAdspCh;
    if (!sc || !ch || sc->spfDone != 1) return;

    constexpr uint64_t kAudioDmaPhys = 0xd0000000ULL;
    constexpr uint32_t kBufBytes = 16384u;
    constexpr unsigned kPeriods = 4u;
    constexpr unsigned kPeriodFrames = ZORN_AUDIO_PERIOD_FRAMES;
    constexpr unsigned kPeriodBytes = kPeriodFrames * 2u * 4u; // 3840 bytes (32-bit stereo TDM)
    constexpr uint16_t kSpeakerLaneMask = 2u; // gpio124 = tdm1_dout
    constexpr uint16_t kSpeakerSyncMode = 1u; // TDM_LONG_SYNC_MODE (from K80 ACDB)
    constexpr uint16_t kSpeakerDataDelay = 1u;
    constexpr uint64_t kKeepMs = 5000ULL;     // keep PA up 5 s after StopOutput for short UI sounds
    constexpr int64_t kDriftLimit = 3 * static_cast<int64_t>(kPeriodFrames);

    if (!setupSharedRings()) {
        setStage(-9, -ENOMEM);
        return;
    }

    // Re-assert TDM1 pinmux (gpio121..124, func=1, 8mA) and Apps SMMU bypass
    for (unsigned pin : kTdmPins) {
        wr32(tlmm.va, pin * 0x1000u, (1u << 2) | (3u << 6));
    }
    if (!setupAudioSmmuBypass(kAudioDmaPhys, kBufBytes)) {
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
    uint8_t gpr[GPR_MAX_PACKET];
    ArAnswer ans{};
    int32_t cmdErr = 0;
    uint32_t tok = 100u;

    auto sendStep = [&](uint32_t len, int expect, uint32_t expectedOpcode) -> bool {
        return sendArCmd(ch, sc, gpr, len, tok++, expectedOpcode, expect, &ans, &cmdErr);
    };
    auto failGraph = [&](unsigned step) {
        const int32_t err = static_cast<int32_t>((step << 24) | (static_cast<uint32_t>(cmdErr) & 0xffffffu));
        setStage(-9, err);
    };
    auto powerOffPAs = [&]() {
        sia9187PowerOff(geni, 0x6cu);
        sia9187PowerOff(geni, 0x6du);
        cfgTlmmGpioOut(tlmm.va, kPinSpkSw, 0);
    };
    auto applyPaRoute = [&](bool receiverOnly, int32_t *outErr) -> bool {
        // Always mute both PAs before flipping kPinSpkSw (GPIO 70) to prevent pops.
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

    // Defer AudioReach graph open/config and ar_map to first startOutput (matching r218)
    bool graphsOpened = false;
    uint32_t memHandle = 0u;
    setStage(9);

    // Publish ZornAudio IOService to audiomxd / mediaserverd
    __atomic_store_n(&gStream.ctl->state, ZornAudioOutputReady, __ATOMIC_RELEASE);
    __atomic_store_n(&gStream.serving, 1u, __ATOMIC_RELEASE);
    zorn_audio_service_start();
    setStage(11);

    const uint64_t readyMs = nowMs();
    uint32_t pingOk = 0, pingFail = 0;
    uint64_t lastPingMs = 0;
    auto sendSpfPing = [&]() {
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
            zorn_audio_ar_diag[8] = static_cast<uint32_t>(nowMs() - readyMs);
        } else {
            ++pingFail;
            houji_adsp_read_crash();
        }
        zorn_audio_ar_diag[6] = (pingOk & 0xffffu) | ((pingFail & 0xffffu) << 16);
        lastPingMs = nowMs();
    };
    sendSpfPing();

    bool running = false;
    bool activeReceiverRoute = false;
    uint64_t stopAskedMs = 0;
    uint64_t firstPeriod = 0, nextPeriod = 0, donePeriod = 0;
    uint32_t baseDone = 0;
    uint32_t inFlight = 0;
    int64_t baseLead = 0;
    bool statusRead = false;
    uint32_t idleLoops = 0;

    auto submitPeriod = [&](uint64_t n) -> bool {
        const uint32_t slot = static_cast<uint32_t>(n % kPeriods);
        const uint32_t off = slot * kPeriodBytes;
        volatile uint32_t *dst = reinterpret_cast<volatile uint32_t *>(bufVa + off);
        const uint32_t at = static_cast<uint32_t>((n * kPeriodFrames) % ZORN_AUDIO_RING_FRAMES);
        int32_t peak = 0;

        for (unsigned f = 0; f < kPeriodFrames; ++f) {
            const uint32_t idx = ((at + f) % ZORN_AUDIO_RING_FRAMES) * 2u;
            int32_t sL = gStream.outRing[idx];
            int32_t sR = gStream.outRing[idx + 1u];
            gStream.outRing[idx] = 0;
            gStream.outRing[idx + 1u] = 0;

            if (activeReceiverRoute) {
                // HARD KERNEL EARPIECE SAFETY CAP: <= 15.0% full scale ([-4915, +4915]), right PA off.
                if (sL > ZORN_AUDIO_MAX_RECEIVER_S16) sL = ZORN_AUDIO_MAX_RECEIVER_S16;
                else if (sL < -ZORN_AUDIO_MAX_RECEIVER_S16) sL = -ZORN_AUDIO_MAX_RECEIVER_S16;
                sR = 0;
            } else {
                // HARD KERNEL SPEAKER SAFETY CAP: <= 30.0% full scale ([-9830, +9830])
                if (sL > ZORN_AUDIO_MAX_SAMPLE_S16) sL = ZORN_AUDIO_MAX_SAMPLE_S16;
                else if (sL < -ZORN_AUDIO_MAX_SAMPLE_S16) sL = -ZORN_AUDIO_MAX_SAMPLE_S16;
                if (sR > ZORN_AUDIO_MAX_SAMPLE_S16) sR = ZORN_AUDIO_MAX_SAMPLE_S16;
                else if (sR < -ZORN_AUDIO_MAX_SAMPLE_S16) sR = -ZORN_AUDIO_MAX_SAMPLE_S16;
            }

            const int32_t aL = (sL < 0) ? -sL : sL;
            const int32_t aR = (sR < 0) ? -sR : sR;
            if (aL > peak) peak = aL;
            if (aR > peak) peak = aR;

            dst[2u * f] = static_cast<uint32_t>(sL) << 16u;
            dst[2u * f + 1u] = static_cast<uint32_t>(sR) << 16u;
        }
        if (peak > zorn_audio_svc_stats[7]) zorn_audio_svc_stats[7] = peak;

        uint64_t recent = 0;
        nanoseconds_to_absolutetime(100000000ULL, &recent);
        if ((__atomic_load_n(&gStream.want, __ATOMIC_ACQUIRE) & (ZornAudioOutputRunning | ZornAudioReceiverActive)) &&
            mach_absolute_time() - gStream.ctl->out_written_host < recent &&
            gStream.ctl->out_written < (n + 1ULL) * kPeriodFrames) {
            gStream.ctl->out_late = gStream.ctl->out_late + 1u;
        }

        __asm__ volatile("dsb sy" ::: "memory");
        const uint32_t len = ar_write(gpr, sizeof(gpr), kAudioPort, tok++, dspBase + off, memHandle, kPeriodBytes);
        if (!len || houji_adsp_send(ch, gpr, len) != 0) return false;
        ++inFlight;
        return true;
    };

    auto startOutput = [&](bool receiverOnly) {
        if (running) return;
        zorn_audio_ar_diag[7] = zorn_audio_ar_diag[7] + 1u;
        for (unsigned pin : kTdmPins) {
            wr32(tlmm.va, pin * 0x1000u, (1u << 2) | (3u << 6));
        }
        auto failStart = [&](unsigned step, int32_t code) {
            houji_adsp_read_crash();
            zorn_audio_stats[1] = static_cast<int32_t>((step << 24) | (static_cast<uint32_t>(code) & 0xffffffu));
            mirrorAdspStats();
            IOSleep(200);
        };
        if (!graphsOpened) {
            if (!sendStep(ar_open_speaker_tdm(gpr, sizeof(gpr), kAudioPort, tok), ArBasicResult, AR_OP_GRAPH_OPEN)) { failStart(0x11u, cmdErr); powerOffPAs(); return; }
            if (!sendStep(ar_config_speaker_tdm(gpr, sizeof(gpr), kAudioPort, tok, &fmt, kSpeakerLaneMask, kSpeakerSyncMode, kSpeakerDataDelay), ArBasicResult, AR_OP_SET_CFG)) { failStart(0x12u, cmdErr); powerOffPAs(); return; }
            if (!sendStep(ar_open_playback_stream(gpr, sizeof(gpr), kAudioPort, tok), ArBasicResult, AR_OP_GRAPH_OPEN)) { failStart(0x13u, cmdErr); powerOffPAs(); return; }
            if (!sendStep(ar_config_playback_stream(gpr, sizeof(gpr), kAudioPort, tok, &fmt), ArBasicResult, AR_OP_SET_CFG)) { failStart(0x14u, cmdErr); powerOffPAs(); return; }
            if (!sendStep(ar_config_playback_shmem(gpr, sizeof(gpr), kAudioPort, tok, &fmt), ArBasicResult, AR_OP_SET_CFG)) { failStart(0x15u, cmdErr); powerOffPAs(); return; }
            graphsOpened = true;
        }
        if (!sendStep(ar_graph_command(gpr, sizeof(gpr), kAudioPort, tok, AR_OP_GRAPH_PREPARE, AR_SG_SPEAKER), ArBasicResult, AR_OP_GRAPH_PREPARE)) {
            failStart(0x21u, cmdErr); powerOffPAs(); return;
        }
        if (!sendStep(ar_graph_command(gpr, sizeof(gpr), kAudioPort, tok, AR_OP_GRAPH_PREPARE, AR_SG_PLAY), ArBasicResult, AR_OP_GRAPH_PREPARE)) {
            failStart(0x22u, cmdErr); powerOffPAs(); return;
        }
        if (!sendStep(ar_graph_command(gpr, sizeof(gpr), kAudioPort, tok, AR_OP_GRAPH_START, AR_SG_SPEAKER), ArBasicResult, AR_OP_GRAPH_START)) {
            failStart(0x23u, cmdErr); powerOffPAs(); return;
        }
        if (!sendStep(ar_graph_command(gpr, sizeof(gpr), kAudioPort, tok, AR_OP_GRAPH_START, AR_SG_PLAY), ArBasicResult, AR_OP_GRAPH_START)) {
            failStart(0x24u, cmdErr); powerOffPAs(); return;
        }
        if (memHandle == 0u) {
            if (!sendStep(ar_map(gpr, sizeof(gpr), kAudioPort, tok, dspBase, kBufBytes), ArMapped, AR_OP_MEM_MAP)) {
                failStart(0x27u, cmdErr);
                (void)sendStep(ar_graph_command(gpr, sizeof(gpr), kAudioPort, tok, AR_OP_GRAPH_STOP, AR_SG_PLAY), ArBasicResult, AR_OP_GRAPH_STOP);
                (void)sendStep(ar_graph_command(gpr, sizeof(gpr), kAudioPort, tok, AR_OP_GRAPH_STOP, AR_SG_SPEAKER), ArBasicResult, AR_OP_GRAPH_STOP);
                powerOffPAs();
                return;
            }
            memHandle = ans.handle;
        }
        (void)setupClocksAndPins(gcc, tlmm);
        (void)prepareI2c(gcc, se, *geni);
        int32_t paErr = 0;
        if (!applyPaRoute(receiverOnly, &paErr)) {
            failStart(receiverOnly ? 0x28u : 0x25u, paErr);
            (void)sendStep(ar_graph_command(gpr, sizeof(gpr), kAudioPort, tok, AR_OP_GRAPH_STOP, AR_SG_PLAY), ArBasicResult, AR_OP_GRAPH_STOP);
            (void)sendStep(ar_graph_command(gpr, sizeof(gpr), kAudioPort, tok, AR_OP_GRAPH_STOP, AR_SG_SPEAKER), ArBasicResult, AR_OP_GRAPH_STOP);
            powerOffPAs();
            return;
        }
        activeReceiverRoute = receiverOnly;
        zorn_audio_stats[1] = 0;

        firstPeriod = (framesNow() + kPeriodFrames - 1ULL) / kPeriodFrames;
        nextPeriod = firstPeriod;
        donePeriod = firstPeriod;
        gStream.ctl->out_frames = 0;
        IOLockLock(sc->lock);
        baseDone = sc->writeDoneCount;
        IOLockUnlock(sc->lock);
        inFlight = 0;
        baseLead = 0;
        statusRead = false;
        idleLoops = 0;
        running = true;

        while (inFlight < kPeriods && submitPeriod(nextPeriod)) ++nextPeriod;
        if (activeReceiverRoute) {
            __atomic_or_fetch(&gStream.ctl->state, ZornAudioOutputRunning | ZornAudioReceiverActive, __ATOMIC_ACQ_REL);
        } else {
            __atomic_and_fetch(&gStream.ctl->state, ~ZornAudioReceiverActive, __ATOMIC_ACQ_REL);
            __atomic_or_fetch(&gStream.ctl->state, ZornAudioOutputRunning, __ATOMIC_ACQ_REL);
        }
        setStage(12);
        mirrorAdspStats();
    };

    auto stopOutput = [&]() {
        if (!running) return;
        running = false;
        activeReceiverRoute = false;
        powerOffPAs();
        (void)sendStep(ar_graph_command(gpr, sizeof(gpr), kAudioPort, tok, AR_OP_GRAPH_STOP, AR_SG_PLAY), ArBasicResult, AR_OP_GRAPH_STOP);
        (void)sendStep(ar_graph_command(gpr, sizeof(gpr), kAudioPort, tok, AR_OP_GRAPH_STOP, AR_SG_SPEAKER), ArBasicResult, AR_OP_GRAPH_STOP);
        bzero(gStream.outRing, ZORN_AUDIO_RING_FRAMES * ZORN_AUDIO_OUT_CHANNELS * 2u);
        __atomic_and_fetch(&gStream.ctl->state, ~(ZornAudioOutputRunning | ZornAudioReceiverActive), __ATOMIC_ACQ_REL);
        setStage(11);
    };

    for (;;) {
        if (__atomic_load_n(&gPaRebootMuted, __ATOMIC_ACQUIRE)) {
            if (running) {
                running = false;
                (void)sendStep(ar_graph_command(gpr, sizeof(gpr), kAudioPort, tok, AR_OP_GRAPH_STOP, AR_SG_PLAY), ArBasicResult, AR_OP_GRAPH_STOP);
                (void)sendStep(ar_graph_command(gpr, sizeof(gpr), kAudioPort, tok, AR_OP_GRAPH_STOP, AR_SG_SPEAKER), ArBasicResult, AR_OP_GRAPH_STOP);
                bzero(gStream.outRing, ZORN_AUDIO_RING_FRAMES * ZORN_AUDIO_OUT_CHANNELS * 2u);
                __atomic_and_fetch(&gStream.ctl->state, ~ZornAudioOutputRunning, __ATOMIC_ACQ_REL);
                setStage(11);
            }
            IOSleep(20);
            continue;
        }
        const uint32_t want = __atomic_load_n(&gStream.want, __ATOMIC_ACQUIRE);
        const bool wantRun = (want & (ZornAudioOutputRunning | ZornAudioReceiverActive)) != 0u;
        const bool wantReceiverOnly = (want & ZornAudioReceiverActive) && !(want & ZornAudioOutputRunning);
        if (wantRun) {
            stopAskedMs = 0;
            if (!running) {
                startOutput(wantReceiverOnly);
            } else if (activeReceiverRoute != wantReceiverOnly) {
                int32_t paErr = 0;
                if (applyPaRoute(wantReceiverOnly, &paErr)) {
                    activeReceiverRoute = wantReceiverOnly;
                    if (wantReceiverOnly) {
                        __atomic_or_fetch(&gStream.ctl->state, ZornAudioReceiverActive, __ATOMIC_ACQ_REL);
                    } else {
                        __atomic_and_fetch(&gStream.ctl->state, ~ZornAudioReceiverActive, __ATOMIC_ACQ_REL);
                    }
                    printf("ZORN audio route switch: receiver=%u\n", unsigned(wantReceiverOnly));
                } else {
                    zorn_audio_stats[1] = static_cast<int32_t>((0x29u << 24) | (static_cast<uint32_t>(paErr) & 0xffffffu));
                    stopOutput();
                }
            }
        } else if (running) {
            if (!stopAskedMs) stopAskedMs = nowMs();
            else if (nowMs() - stopAskedMs >= kKeepMs) {
                stopAskedMs = 0;
                stopOutput();
            }
        }

        if (running) {
            IOLockLock(sc->lock);
            const uint32_t doneNow = sc->writeDoneCount;
            IOLockUnlock(sc->lock);
            const uint64_t targetDone = firstPeriod + static_cast<uint64_t>(doneNow - baseDone);
            bool progressed = false;
            while (donePeriod < targetDone) {
                progressed = true;
                if (inFlight) --inFlight;
                ++donePeriod;
                const uint64_t played = donePeriod - firstPeriod;
                gStream.ctl->out_frames = played * kPeriodFrames;

                if (played >= 2u * kPeriods) {
                    const uint64_t nowF = framesNow();
                    const int64_t lead = static_cast<int64_t>(nextPeriod * kPeriodFrames) - static_cast<int64_t>(nowF);
                    if (played == 2u * kPeriods) {
                        baseLead = lead;
                        const int64_t wantLead = lead + 2 * static_cast<int64_t>(kPeriodFrames);
                        gStream.ctl->lead_frames = static_cast<uint32_t>(
                            wantLead < 4800 ? 4800 : wantLead > 24000 ? 24000 : wantLead);
                    } else {
                        const int64_t drift = lead - baseLead;
                        if (drift > kDriftLimit || drift < -kDriftLimit) {
                            nextPeriod = static_cast<uint64_t>(static_cast<int64_t>(nowF) + baseLead + static_cast<int64_t>(kPeriodFrames / 2u)) / kPeriodFrames;
                        }
                    }
                }
                if (!statusRead && played == 10u) {
                    uint16_t stL = 0, stR = 0, r02 = 0, r03 = 0;
                    zorn_audio_stats[4] = sia9187Read16(geni, 0x6cu, 0x01u, &stL) ? static_cast<int32_t>(stL) : -1;
                    zorn_audio_stats[5] = sia9187Read16(geni, 0x6du, 0x01u, &stR) ? static_cast<int32_t>(stR) : -1;
                    zorn_audio_stats[6] = sia9187Read16(geni, 0x6cu, 0x02u, &r02) ? static_cast<int32_t>(r02) : -1;
                    zorn_audio_stats[7] = sia9187Read16(geni, 0x6cu, 0x03u, &r03) ? static_cast<int32_t>(r03) : -1;
                    statusRead = true;
                    mirrorAdspStats();
                }
                while (inFlight < kPeriods && submitPeriod(nextPeriod)) ++nextPeriod;
            }
            if (progressed) {
                idleLoops = 0;
            } else {
                ++idleLoops;
                if (inFlight > 0u && (idleLoops % 5u) == 0u) houji_adsp_kick_poll();
            }
            IOSleep(2);
        } else {
            const uint64_t pingPeriodMs = (pingFail >= 4u) ? 5000ULL : 250ULL;
            if (!wantRun && (nowMs() - lastPingMs >= pingPeriodMs)) {
                sendSpfPing();
            }
            IOSleep(20);
        }
    }
}

void audioWorkerThread(void *, wait_result_t) {
    setStage(1);
    // Keep audio completely idle until GPU reaches state=2 (point=6/6) and settles.
    (void)zorn26_wait_persistent_start_gpu(90000);
    IOSleep(8000);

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

extern "C" const ZornAudioDiag *zorn_audio_diag(void) {
    return gStream.ctl
        ? reinterpret_cast<const ZornAudioDiag *>(reinterpret_cast<const uint8_t *>(gStream.ctl) + ZORN_AUDIO_DIAG_OFFSET)
        : nullptr;
}

extern "C" IOBufferMemoryDescriptor *zorn_audio_memory(uint32_t type) {
    if (!__atomic_load_n(&gStream.serving, __ATOMIC_ACQUIRE)) return nullptr;
    IOBufferMemoryDescriptor *m = (type == ZornAudioMemoryControl) ? gStream.controlBuf.get()
                                : (type == ZornAudioMemoryOutput) ? gStream.outRingBuf.get()
                                : nullptr;
    if (m) m->retain();
    return m;
}

extern "C" int zorn_audio_request(uint32_t selector) {
    if (!__atomic_load_n(&gStream.serving, __ATOMIC_ACQUIRE)) return -1;
    switch (selector) {
    case ZornAudioStartOutput:
        __atomic_or_fetch(&gStream.want, ZornAudioOutputRunning, __ATOMIC_ACQ_REL);
        return 0;
    case ZornAudioStopOutput:
        __atomic_and_fetch(&gStream.want, ~ZornAudioOutputRunning, __ATOMIC_ACQ_REL);
        return 0;
    case ZornAudioStartReceiver:
        __atomic_or_fetch(&gStream.want, ZornAudioReceiverActive, __ATOMIC_ACQ_REL);
        return 0;
    case ZornAudioStopReceiver:
        __atomic_and_fetch(&gStream.want, ~ZornAudioReceiverActive, __ATOMIC_ACQ_REL);
        return 0;
    default:
        return -1;
    }
}

extern "C" void zorn_audio_modem_call_list(const uint32_t *entries, uint32_t count) {
    static uint32_t lastCount = 0xffffffffu;
    static uint32_t lastState0 = 0xffffffffu;
    const uint32_t state0 = (entries && count) ? entries[1] : 0u;
    if (count != lastCount || state0 != lastState0) {
        lastCount = count;
        lastState0 = state0;
        printf("ZORN audio modem calls: count=%u state0=%u\n", count, state0);
    }
}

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

extern "C" void zorn26_audio_schedule(void) {
    static volatile int32_t scheduled = 0;
    if (__atomic_exchange_n(&scheduled, 1, __ATOMIC_ACQ_REL) != 0) return;

    thread_t thread = THREAD_NULL;
    if (kernel_thread_start(audioWorkerThread, nullptr, &thread) == KERN_SUCCESS) {
        thread_deallocate(thread);
    } else {
        setStage(-1, -ENOMEM);
    }
}
