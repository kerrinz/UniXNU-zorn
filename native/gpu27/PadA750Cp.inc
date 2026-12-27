// SPDX-License-Identifier: BSD-2-Clause-Patent
#if defined(XNU_PAD_A750_GMU_FIRMWARE)
#include "PadA750CpSource.h"
#include "NativeAdrenoCpInit.h"
#include "NativeAdrenoPwrup.h"
#include <kern/clock.h>

static char padA750CpReport[360];
static unsigned padA750CpReady;
static unsigned padA750CpPhase;
static uint32_t padA750CpGxClock, padA750CpGxGmuClock;
static uint32_t padA750CpCgcStatus;
static uint32_t padA750GbifCxBefore, padA750GbifCxAfter, padA750GbifQsb0Before, padA750GbifQsb0After;
static int32_t padA750CpScmInit, padA750CpScmAvailability, padA750CpScmAperture;
static uint32_t padA750CpScmApertureSupported;
static NativeAdrenoRing padA750CpRing;
static void padStartA750Zap();

// Adreno 750 IFPC (Inter-Frame Power Collapse) shared state & CX-domain helpers.
static constexpr uint32_t kPadGmuRegPwrCntEnable = 0x1f840u;
static constexpr uint32_t kPadGmuRegPwrCntSel1 = 0x1f842u;
static constexpr uint32_t kPadGmuRegPwrCntXo4Low = 0x1f84cu;
static constexpr uint32_t kPadGmuRegAlwaysOnLow = 0x1f888u;
static constexpr uint32_t kPadGmuRegAlwaysOnHigh = 0x1f889u;
static constexpr uint32_t kPadGmuRegPwrColKeepalive = 0x1f8c3u;
static constexpr uint32_t kPadGmuRegGfxPwrClkStatus = 0x1f8d0u;
static constexpr uint32_t kPadGmuRegCxBusyStatus = 0x23b0cu;
static constexpr uint32_t kPadGmuRegAhbFenceStatusClr = 0x23b14u;
static uint32_t padA750IfpcState, padA750IfpcHfiError, padA750IfpcActive, padA750IfpcPaused;
static uint64_t padA750IfpcCount;
static uint32_t padA750GfxPwrClkStatus;
static IOSimpleLock *padA750KeepaliveLock;
static uint32_t padA750KeepaliveRef;
extern "C" volatile uint32_t native_adreno_wptr_fence[4];

static int padReadA750GmuCoreReg(uint32_t reg, uint32_t &value)
{
    auto &io = padA750GmuDevice.io;
    return io.read32(io.cookie, ShengGmuCore, reg * 4u - SHENG_GMU_CORE_GPU_DELTA, &value);
}

static int padWriteA750GmuCoreReg(uint32_t reg, uint32_t value)
{
    auto &io = padA750GmuDevice.io;
    return io.write32(io.cookie, ShengGmuCore, reg * 4u - SHENG_GMU_CORE_GPU_DELTA, value) ||
           io.barrier(io.cookie);
}

static void padA750KeepaliveSet(bool on)
{
    if (!__atomic_load_n(&padA750IfpcActive, __ATOMIC_ACQUIRE)) return;
    if (padA750KeepaliveLock) {
        const auto flags = IOSimpleLockLockDisableInterrupt(padA750KeepaliveLock);
        if (on) {
            if (padA750KeepaliveRef++ == 0u)
                (void)padWriteA750GmuCoreReg(kPadGmuRegPwrColKeepalive, 1u);
        } else if (padA750KeepaliveRef && --padA750KeepaliveRef == 0u) {
            (void)padWriteA750GmuCoreReg(kPadGmuRegPwrColKeepalive, 0u);
        }
        IOSimpleLockUnlockEnableInterrupt(padA750KeepaliveLock, flags);
    } else {
        (void)padWriteA750GmuCoreReg(kPadGmuRegPwrColKeepalive, on ? 1u : 0u);
    }
}

__attribute__((unused)) static bool padA750GxAwakeRaw()
{
    uint32_t fenceCtrl = 1u, pwrClk = 3u;
    if (padReadA750GmuCoreReg(REG_GMU_AO_AHB_FENCE_CTRL, fenceCtrl) || fenceCtrl != 0u)
        return false;
    if (padReadA750GmuCoreReg(kPadGmuRegGfxPwrClkStatus, pwrClk))
        return false;
    // Stock KGSL adreno_gen7_gmu.c: GX_GDSC_POWER_OFF=BIT(0), GX_CLK_OFF=BIT(1).
    return (pwrClk & 3u) == 0u;
}

__attribute__((unused)) static bool padA750GxAwake()
{
    if (!__atomic_load_n(&padA750IfpcActive, __ATOMIC_ACQUIRE)) return true;
    return padA750GxAwakeRaw();
}

static bool padA750OobGpuSet()
{
    constexpr uint32_t kOobGpuSet = 1u << 30;
    constexpr uint32_t kOobGpuAck = 1u << 31;
    if (padWriteA750GmuCoreReg(REG_GMU_HOST2GMU_INTR_SET, kOobGpuSet))
        return false;
    bool ok = false;
    for (unsigned poll = 0; poll < 200; ++poll) {
        uint32_t intr = 0;
        if (padReadA750GmuCoreReg(REG_GMU_GMU2HOST_INTR_INFO, intr))
            break;
        if (intr & kOobGpuAck) {
            ok = true;
            break;
        }
        IODelay(100);
    }
    (void)padWriteA750GmuCoreReg(REG_GMU_GMU2HOST_INTR_CLR, kOobGpuAck);
    if (ok) {
        for (unsigned poll = 0; poll < 1000; ++poll) {
            if (padA750GxAwakeRaw())
                return true;
            IODelay(10);
        }
        return false;
    }
    return false;
}

__attribute__((unused)) static void padA750OobGpuClear()
{
    constexpr uint32_t kOobGpuAck = 1u << 31;
    (void)padWriteA750GmuCoreReg(REG_GMU_HOST2GMU_INTR_SET, kOobGpuAck);
}

static int padA750FenceStatus(void *cookie, int clear, uint32_t *status)
{
    const auto *io = static_cast<const ShengGmuIo *>(cookie);
    if (!io || !io->read32 || !io->write32 || !status) return 1;
    if (clear) {
        // The dropped CP_RB_WPTR write already triggered GMU's fenced-write IFPC wake
        // (~200-400 us). Poll AHB_FENCE_CTRL up to 500 us until GMU opens the fence (0),
        // and ONLY THEN write GMU_AHB_FENCE_STATUS_CLR (0x7) to clear the sticky
        // WRITEDROPPED0 bit without ever racing GMU CM3 while the fence is closed.
        uint32_t fenceCtrl = 1u;
        for (unsigned poll = 0; poll < 50u; ++poll) {
            if (!io->read32(io->cookie, ShengGmuCore,
                            REG_GMU_AO_AHB_FENCE_CTRL * 4u - SHENG_GMU_CORE_GPU_DELTA, &fenceCtrl) &&
                fenceCtrl == 0u) {
                break;
            }
            IODelay(10);
        }
        if (fenceCtrl == 0u) {
            (void)io->write32(io->cookie, ShengGmuCore,
                              kPadGmuRegAhbFenceStatusClr * 4u - SHENG_GMU_CORE_GPU_DELTA, 0x7u);
            if (io->barrier) (void)io->barrier(io->cookie);
        }
        return 0;
    }
    uint32_t fenceStatus = 0, fenceCtrl = 0;
    if (io->read32(io->cookie, ShengGmuCore, REG_GMU_AHB_FENCE_STATUS * 4u - SHENG_GMU_CORE_GPU_DELTA, &fenceStatus) ||
        io->read32(io->cookie, ShengGmuCore, REG_GMU_AO_AHB_FENCE_CTRL * 4u - SHENG_GMU_CORE_GPU_DELTA, &fenceCtrl))
        return 1;
    // Require BOTH WRITEDROPPED0 == 0 AND AHB_FENCE_CTRL == ALLOW (0) before accepting WPTR.
    *status = fenceStatus | (fenceCtrl ? 1u : 0u);
    return 0;
}

static int padReadA750GmuTimer(void *, uint32_t offset, uint32_t *value)
{
    if (!value) return 1;
    // Map NativeAdrenoTimer's GMU counter offsets to OPD2404's SM8650 CX GMU window.
    const uint32_t reg = (offset == 0x14220u) ? kPadGmuRegAlwaysOnLow :
                         (offset == 0x14224u) ? kPadGmuRegAlwaysOnHigh : 0u;
    if (!reg) return 1;
    return padReadA750GmuCoreReg(reg, *value);
}

static int padReadA750Cp(void *cookie, uint32_t reg, uint32_t *value)
{
    const auto &io = *static_cast<const ShengGmuIo *>(cookie);
    if (__atomic_load_n(&padA750IfpcActive, __ATOMIC_ACQUIRE)) {
        // When IFPC is active, read CP_RB_RPTR from the CP's DDR shadow (fence page word 0)
        // so NativeAdrenoRing::readRptr() never touches a fenced GX register before WPTR wakeup.
        if (reg == PAD_CP_CP_RB_RPTR && padA750GpuBuffers[2].cpu) {
            __asm__ volatile("dmb oshld" ::: "memory");
            *value = static_cast<const volatile uint32_t *>(padA750GpuBuffers[2].cpu)[0];
            return 0;
        }
        // Match stock OnePlus gen7_hw_isidle(): read CX-domain GMU_AO_GPU_CX_BUSY_STATUS
        // (bit 23 == GPUBUSYIGNAHB) instead of GX-domain RBBM_STATUS (0x210) under IFPC.
        if (reg == PAD_CP_RBBM_STATUS) {
            return padReadA750GmuCoreReg(kPadGmuRegCxBusyStatus, *value);
        }
        // Hold keepalive and re-verify GX is awake across ALL diagnostic/GBIF GX reads
        // (progressState / bvProgressState / stallState / drainBus, including RBBM_INT_0_STATUS)
        // so GX can never collapse mid-read and trigger FENCE_ERR + 0xdeadbeef.
        padA750KeepaliveSet(true);
        int rc = 0;
        if (padA750GxAwake()) {
            rc = io.read32(io.cookie, ShengGmuGpu, reg * 4, value);
        } else {
            *value = 0u;
        }
        padA750KeepaliveSet(false);
        return rc;
    }
    return io.read32(io.cookie, ShengGmuGpu, reg * 4, value);
}

#if defined(XNU_PAD_A750_GRAPHICS)
// In normal operation CP_RB_RPTR comes from its memory shadow and
// RBBM_STATUS from the always-on busy alias. A stopped job needs exact
// GX positions to locate the packet. Never force a collapsed GX on here.
static struct {
    uint32_t fence, ifpc, valid, busy, shadow, scratch;
} padStallSource;
extern "C" void opd2404_cp_stall_cursor(uint32_t fence, uint32_t *words, unsigned count)
{
    if (!words || count<17) return;
    const bool ifpc=__atomic_load_n(&padA750IfpcActive,__ATOMIC_ACQUIRE)!=0;
    padStallSource={fence,ifpc,0,words[0],words[8],0};
    if (ifpc) padA750KeepaliveSet(true);
    auto &io=padA750GmuDevice.io;
    uint32_t status=0,br=0,bv=0,wp=0,scratch=0;
    auto read=[&](uint32_t reg,uint32_t &v) {
        return !io.read32(io.cookie,ShengGmuGpu,reg*4,&v);
    };
    if (padA750GxAwake() && read(PAD_CP_RBBM_STATUS,status) &&
        read(PAD_CP_CP_RB_RPTR,br) && read(0x0a66u,bv) && read(PAD_CP_CP_RB_WPTR,wp) &&
        read(0x0885u,scratch) && padA750GxAwake() &&
        (br|bv|wp)<padA750GpuExtents[1].bytes/4 &&
        status!=0xdeadbeefu && status!=UINT32_MAX) {
        words[0]=status;
        words[8]=br;
        words[9]=wp;
        words[16]=bv;
        padStallSource.valid=1;
        padStallSource.scratch=scratch;
    }
    if (ifpc) padA750KeepaliveSet(false);
}
#endif

#if defined(XNU_PAD_A750_GRAPHICS)
static void padNotifyGpuSubmit();
#endif

static int padWriteA750Cp(void *cookie, uint32_t reg, uint32_t value)
{
    const auto &io = *static_cast<const ShengGmuIo *>(cookie);
    if (__atomic_load_n(&padA750IfpcActive, __ATOMIC_ACQUIRE) &&
        reg != PAD_CP_CP_RB_WPTR &&
        reg != PAD_CP_RBBM_INT_CLEAR_CMD &&
        reg != PAD_CP_RBBM_INT_0_MASK) {
        // Guard non-fenced GX writes (e.g. drainBus GBIF_HALT) under keepalive + awake check
        // so they never hit a closed AHB fence and fire FENCE_ERR.
        padA750KeepaliveSet(true);
        int rc = 0;
        if (padA750GxAwake()) {
            rc = io.write32(io.cookie, ShengGmuGpu, reg * 4, value);
        }
        padA750KeepaliveSet(false);
        return rc;
    }
    const int rc = io.write32(io.cookie, ShengGmuGpu, reg * 4, value);
#if defined(XNU_PAD_A750_GRAPHICS)
    if (!rc && reg == PAD_CP_CP_RB_WPTR) {
        padNotifyGpuSubmit();
    }
#endif
    return rc;
}

struct PadA750CpObservation {
    unsigned phase;
    uint32_t rp, wp, rbbm, status3, interrupts, fault, protect;
};

static void padA750CpCheckpoint(unsigned phase)
{
    __atomic_store_n(&padA750CpPhase, phase, __ATOMIC_RELEASE);
    // The CP path is opt-in. Let the independent Boot writer persist the next
    // phase before GPU register access can stop the host on a bus fault.
    IOSleep(400);
}

static IOReturn padA750CpPlatform()
{
    const auto clocks = padMapA750Mmio(kPadA750GpuCc, kPadA750GpuCcBytes);
    if (!clocks)
        return kIOReturnNoResources;
    const uintptr_t base = clocks->getVirtualAddress();
    padA750CpGxClock = read32(base, 0x90a8);
    padA750CpGxGmuClock = read32(base, 0x90bc);
    // Mainline and the board's original driver use GPU_INIT_REGS for
    // always-on and thermal sensor registers. BCL remains disabled here.
    const auto init = padA750ScmCall(0x42002801, 1, (1u << 0) | (1u << 3));
    padA750CpScmInit = static_cast<int32_t>(init.transport);
    if (init.transport && init.transport != -4)
        return kIOReturnIOError;
    // SCM configures the CP aperture for the already verified GPU bank 0.
    const auto available = padA750ScmCall(0x42000601, 1, 0x02000c1b);
    padA750CpScmAvailability = static_cast<int32_t>(available.transport);
    padA750CpScmApertureSupported = !available.transport && available.result;
    if (padA750CpScmApertureSupported) {
        const auto aperture = padA750ScmCall(0x42000c1b, 4, 0xffff0000, UINT32_MAX, UINT32_MAX, UINT32_MAX);
        padA750CpScmAperture = static_cast<int32_t>(aperture.transport);
        if (aperture.transport)
            return kIOReturnIOError;
    }
    return kIOReturnSuccess;
}

static IOReturn padEnableA750CpClockGating(const ShengGmuIo &io)
{
    const auto gmuWrite = [&](uint32_t reg, uint32_t value) {
        return io.write32(io.cookie, ShengGmuCore, reg * 4 - SHENG_GMU_CORE_GPU_DELTA, value);
    };
    const auto gpuWrite = [&](uint32_t reg, uint32_t value) {
        return io.write32(io.cookie, ShengGmuGpu, reg * 4, value);
    };
    // The A750 profile has no per-block HWCG table. Both KGSL and MSM
    // load the A7xx hardware clock-gating state through the P2S handshake.
    if (gmuWrite(REG_GPU_GMU_AO_GMU_CGC_MODE_CNTL, PAD_CP_A750_GMU_CGC_MODE) ||
        gmuWrite(REG_GPU_GMU_AO_GMU_CGC_DELAY_CNTL, 0x10111) ||
        gmuWrite(REG_GPU_GMU_AO_GMU_CGC_HYST_CNTL, 0x5555) ||
        gpuWrite(PAD_CP_RBBM_CLOCK_CNTL_GLOBAL, 1) || gpuWrite(PAD_CP_RBBM_CGC_GLOBAL_LOAD_CMD, 1) ||
        gpuWrite(PAD_CP_RBBM_CGC_P2S_TRIG_CMD, 1) || io.barrier(io.cookie))
        return kIOReturnIOError;
    uint32_t status;
    for (unsigned poll = 0; poll < 10; ++poll) {
        IODelay(1);
        if (io.read32(io.cookie, ShengGmuGpu, PAD_CP_RBBM_CGC_P2S_STATUS * 4, &status) ||
            status == UINT32_MAX)
            return kIOReturnIOError;
        __atomic_store_n(&padA750CpCgcStatus, status, __ATOMIC_RELAXED);
        if (status & 1)
            return gpuWrite(PAD_CP_RBBM_CLOCK_CNTL_GLOBAL, 0) || io.barrier(io.cookie) ?
                kIOReturnIOError : kIOReturnSuccess;
    }
    return kIOReturnTimeout;
}

// Stock pineapple_data assigns SCID 9 to graphics and SCID 11 to GPU
// page-table walks. Each slice's capacity is split across the four banks.
struct PadGpuCacheState {
    unsigned stage;
    uint32_t version, banks, config, ways, wrscEn, writeMask, before, after, route[2], bank, offset, observed;
};
static PadGpuCacheState padGpuCache, padGpuHtwCache;
enum class PadGpuSlice : unsigned { Graphics = 9, TableWalk = 11 };

static void padActivateGpuSlice(PadGpuCacheState &s, PadGpuSlice client)
{
    constexpr unsigned base = 0x25000000, broadcast = 0x25800000;
    const unsigned slice = static_cast<unsigned>(client);
    const bool walk = client == PadGpuSlice::TableWalk;
    const unsigned capacityKiB = walk ? 512 : 3096;
    const unsigned attr = (capacityKiB * 1024 / 4 / 64) << 16 | (1u << 4) | (walk ? 1u << 3 : 0);
    s.stage = 1;
    auto common = padMapA750Mmio(base + 0x34000, 0x1000);
    if (!common) return;
    s.version = read32(common->getVirtualAddress(), 0);
    s.banks = read32(common->getVirtualAddress(), 0xc) >> 28;
    if (s.version >> 24 != 5 || s.banks != 4) return;
    OSSharedPtr<IOMemoryMap> states[4], configs[4];
    bool active = true;
    unsigned emptyBanks = 0;
    // The settings are per-SCID bitmaps shared with other LLCC clients.
    // Program their GPU bit only on an unconfigured, inactive slice.
    const unsigned bit = 1u << slice;
    constexpr unsigned regs[] = {0xf00, 0xf0c, 0xf10, 0xf14, 0xf18, 0xf1c,
                                 0xf20, 0xf24, 0xf28, 0xf30, 0xf2c};
    constexpr unsigned count = sizeof(regs) / sizeof(regs[0]);
    uint32_t original[count]{}, wanted[count]{};
    for (unsigned i = 0; i < 4; ++i) {
        s.bank = i;
        configs[i] = padMapA750Mmio(base + i * 0x200000 + 0x21000, 0x1000);
        states[i] = padMapA750Mmio(base + i * 0x200000 + slice * 4096, 0x1000);
        if (!configs[i] || !states[i]) return;
        const auto cfg = configs[i]->getVirtualAddress();
        s.config = read32(cfg, 4 + slice * 8);
        s.ways = read32(cfg, 0x100 + slice * 4);
        s.before = read32(states[i]->getVirtualAddress(), 4);
        s.offset = slice * 8;
        s.observed = read32(cfg, s.offset);
        if (s.observed || ((s.before & 3) != 1 && (s.before & 3) != 2)) return;
        const bool empty = !s.config && !s.ways && (s.before & 3) == 2;
        if (empty) ++emptyBanks;
        else if (s.config != attr || s.ways != 0xffffff) return;
        for (unsigned j = 0; j < count; ++j) {
            s.offset = regs[j];
            s.observed = read32(cfg, regs[j]);
            // VICT_PRIO is a 32-SCID bitmap. On the stock 5.0 controller
            // it reads with every bit set before Linux configures the slices.
            // Require all four banks and the broadcast copy to agree before
            // changing the GPU bit, then check that every other bit survived.
            if ((s.observed == UINT32_MAX && regs[j] != 0xf30) ||
                (i && original[j] != s.observed)) return;
            original[j] = s.observed;
            // Stock sm8650_data[] (llcc-qcom.c) enables BOTH write_scid_en (0xf20)
            // and write_scid_cacheable_en (0xf2c) for LLCC_GPU (SCID 9).
            wanted[j] = !walk && (regs[j] == 0xf20 || regs[j] == 0xf2c) ? s.observed | bit : s.observed & ~bit;
            if (!empty && s.observed != wanted[j]) return;
        }
        s.wrscEn = original[6];
        s.writeMask = original[count - 1];
        active &= (s.before & 3) == 1;
    }
    if (emptyBanks) {
        if (emptyBanks != 4) return;
        auto config = padMapA750Mmio(broadcast + 0x21000, 0x1000, true);
        if (!config) return;
        const auto cfg = config->getVirtualAddress();
        for (unsigned j = 0; j < count; ++j) {
            s.offset = regs[j]; s.observed = read32(cfg, regs[j]);
            if (s.observed != original[j]) return;
        }
        write32(cfg, 4 + slice * 8, attr);
        write32(cfg, 0x100 + slice * 4, 0xffffff);
        for (unsigned j = 0; j < count; ++j)
            if (original[j] != wanted[j]) write32(cfg, regs[j], wanted[j]);
        __asm__ volatile("dsb sy" ::: "memory");
        bool verified = true;
        for (auto &bank : configs) {
            const auto at = bank->getVirtualAddress();
            s.config = read32(at, 4 + slice * 8);
            s.ways = read32(at, 0x100 + slice * 4);
            s.wrscEn = read32(at, 0xf20);
            s.writeMask = read32(at, 0xf2c);
            verified &= s.config == attr && s.ways == 0xffffff;
            for (unsigned j = 0; j < count; ++j) {
                s.offset = regs[j]; s.observed = read32(at, regs[j]);
                if (s.observed != wanted[j]) { verified = false; break; }
            }
            if (!verified) break;
        }
        if (!verified) {
            for (unsigned j = 0; j < count; ++j)
                if (original[j] != wanted[j]) write32(cfg, regs[j], original[j]);
            write32(cfg, 0x100 + slice * 4, 0);
            write32(cfg, 4 + slice * 8, 0);
            __asm__ volatile("dsb sy" ::: "memory");
            return;
        }
    }
    s.stage = 2;
    if (!active) {
        auto control = padMapA750Mmio(broadcast + slice * 4096, 0x1000, true);
        if (!control) return;
        const auto address = control->getVirtualAddress();
        write32(address, 0, 3);
        __asm__ volatile("dsb sy" ::: "memory");
        write32(address, 0, 2);
        __asm__ volatile("dsb sy" ::: "memory");
        for (unsigned us = 0; us < 100; ++us) {
            active = true;
            for (auto &state : states) {
                s.after = read32(state->getVirtualAddress(), 4);
                active &= (s.after & 0x13) == 0x11;
            }
            if (active) break;
            IODelay(1);
        }
        if (!active) return;
        write32(address, 8, 1);
        __asm__ volatile("dsb sy" ::: "memory");
    }
    s.stage = 3;
}

static void padConfigureGpuCache()
{
    unsigned requested = 0;
    if (!PE_get_default("opd2404-gpu-system-cache", &requested, sizeof(requested)) || requested != 1) return;
    auto &s = padGpuCache;
    padActivateGpuSlice(s, PadGpuSlice::Graphics);
    if (s.stage != 3) return;
    constexpr auto slice = static_cast<unsigned>(PadGpuSlice::Graphics);
    auto &io = padA750GmuDevice.io;
    const unsigned route0 = (slice << 10) | (1u << 8), route1 = slice * 0x2108421u;
    uint32_t previous0 = 0, previous1 = 0;
    if (padReadA750Cp(&io, PAD_CP_GBIF_SCACHE_CNTL0, &previous0) ||
        padReadA750Cp(&io, PAD_CP_GBIF_SCACHE_CNTL1, &previous1) ||
        previous0 == UINT32_MAX || previous1 == UINT32_MAX) return;
    if (padWriteA750Cp(&io, PAD_CP_GBIF_SCACHE_CNTL1, route1) ||
        padWriteA750Cp(&io, PAD_CP_GBIF_SCACHE_CNTL0, route0) || io.barrier(io.cookie) ||
        padReadA750Cp(&io, PAD_CP_GBIF_SCACHE_CNTL0, &s.route[0]) ||
        padReadA750Cp(&io, PAD_CP_GBIF_SCACHE_CNTL1, &s.route[1]) ||
        s.route[0] != route0 || s.route[1] != route1) {
        (void)padWriteA750Cp(&io, PAD_CP_GBIF_SCACHE_CNTL0, previous0);
        (void)padWriteA750Cp(&io, PAD_CP_GBIF_SCACHE_CNTL1, previous1);
        (void)io.barrier(io.cookie);
        return;
    }
    s.stage = 4;
    // On this coherent QSMMUv500, KGSL activates the HTW slice without a
    // second GBIF route or a change of the live context-bank cache policy.
    padActivateGpuSlice(padGpuHtwCache, PadGpuSlice::TableWalk);
}

static IOReturn padInitializeA750Cp(PadA750CpObservation &seen, bool restarting = false, uint32_t completed = 0)
{
    auto &io = padA750GmuDevice.io;
    const auto wr = [&](uint32_t reg, uint32_t value) { return padWriteA750Cp(&io, reg, value); };
    const auto rd = [&](uint32_t reg, uint32_t &value) { return padReadA750Cp(&io, reg, &value); };
    const auto wr64 = [&](uint32_t reg, uint64_t value) {
        return wr(reg, static_cast<uint32_t>(value)) || wr(reg + 1, static_cast<uint32_t>(value >> 32));
    };
    const auto faulted = [] {
        return __atomic_load_n(&padA750GpuContextFault, __ATOMIC_ACQUIRE) ||
            __atomic_load_n(&padA750SmmuGlobalFault, __ATOMIC_ACQUIRE);
    };
    const auto checkpoint = [restarting](unsigned phase) {
        if (!restarting)
            padA750CpCheckpoint(phase);
    };
    if (faulted())
        return kIOReturnNotReady;
    seen.phase = 1;
    checkpoint(1);
    if (!restarting) {
        if (const IOReturn platform = padA750CpPlatform())
            return platform;
    }
    // Core values are from the selected A750 A7xx init path. Keep this
    // single ring idle and in its initial secure state during CP_ME_INIT.
    constexpr uint64_t kUcheTrapBase = 0x1fffffffff000ull;
    constexpr uint64_t kGmemBase = 16u << 20;
    constexpr uint64_t kGmemBytes = 3u << 20;
    // Stock OnePlus gen7_9_1 (adreno-gpulist.h gen7_0_0_gbif_regs + adreno_gen7.c:702,856):
    // program GBIF_QSB_SIDE0..3 = 0x00071620 and GBIF_CX_CONFIG[31:29] = 1.
    constexpr uint32_t kGbifCxConfig = 0x3c00u;
    constexpr uint32_t kGbifQsbSide0 = 0x3c03u;
    constexpr uint32_t kGbifQsbSideVal = 0x00071620u;
    uint32_t qsbBefore = 0, qsbAfter = 0, cxBefore = 0, cxAfter = 0;
    if (rd(kGbifQsbSide0, qsbBefore) ||
        wr(kGbifQsbSide0 + 0u, kGbifQsbSideVal) || wr(kGbifQsbSide0 + 1u, kGbifQsbSideVal) ||
        wr(kGbifQsbSide0 + 2u, kGbifQsbSideVal) || wr(kGbifQsbSide0 + 3u, kGbifQsbSideVal) ||
        rd(kGbifQsbSide0, qsbAfter) ||
        rd(kGbifCxConfig, cxBefore) ||
        wr(kGbifCxConfig, (cxBefore & ~(7u << 29)) | (1u << 29)) ||
        rd(kGbifCxConfig, cxAfter))
        return kIOReturnIOError;
    __atomic_store_n(&padA750GbifQsb0Before, qsbBefore, __ATOMIC_RELEASE);
    __atomic_store_n(&padA750GbifQsb0After, qsbAfter, __ATOMIC_RELEASE);
    __atomic_store_n(&padA750GbifCxBefore, cxBefore, __ATOMIC_RELEASE);
    __atomic_store_n(&padA750GbifCxAfter, cxAfter, __ATOMIC_RELEASE);
    if (wr(PAD_CP_RBBM_INT_0_MASK, 0) || wr(PAD_CP_GBIF_HALT, 0) || wr(PAD_CP_RBBM_GBIF_HALT, 0) ||
        wr(PAD_CP_RBBM_GBIF_CLIENT_QOS_CNTL, 0x02120212) || wr(PAD_CP_UCHE_GBIF_GX_CONFIG, 0x010240e0) ||
        wr(PAD_CP_RBBM_PERFCTR_GPU_BUSY_MASKED, UINT32_MAX) ||
        wr64(PAD_CP_UCHE_TRAP_BASE, kUcheTrapBase) || wr64(PAD_CP_UCHE_WRITE_THRU_BASE, kUcheTrapBase) ||
        wr64(PAD_CP_UCHE_GMEM_RANGE_MIN, kGmemBase) ||
        wr64(PAD_CP_UCHE_GMEM_RANGE_MAX, kGmemBase + kGmemBytes - 1) ||
        wr(PAD_CP_UCHE_CACHE_WAYS, 1u << 23) || wr(PAD_CP_CP_AHB_CNTL, 1) ||
        wr(PAD_CP_RBBM_PERFCTR_CNTL, 1) || wr(PAD_CP_RBBM_INTERFACE_HANG_INT_CNTL, 0x40cfffff) ||
        wr(PAD_CP_UCHE_CLIENT_PF, 0x81) || wr(PAD_CP_UCHE_CMDQ_CONFIG, 0x6690e))
        return kIOReturnIOError;
    uint32_t eco;
    if (rd(PAD_CP_RB_CMP_DBG_ECO_CNTL, eco) || wr(PAD_CP_RB_CMP_DBG_ECO_CNTL, eco | (1u << 19)) ||
        wr(PAD_CP_TPL1_DBG_ECO_CNTL1, 0xc0700))
        return kIOReturnIOError;
    unsigned rendering = 0;
    if (PE_parse_boot_argn("gpu-metal", &rendering, sizeof(rendering)) && rendering == 1) {
        // Pineapple uses UBWC 4.0 encoding, swizzle levels 2/3 and bank
        // bit 16. A7xx sets the GRAS mode for both BR and BV pipes.
        if (wr(PAD_CP_RB_NC_MODE_CNTL, (1u << 11) | (1u << 4) | (3u << 1)) ||
            wr(PAD_CP_TPL1_NC_MODE_CNTL, 3u << 1) ||
            wr(0xb609u, 0x3fe05ff4u) || wr(0xb60au, 0x3fa0ebeeu) ||
            wr(0xb60bu, 0x3f5193edu) || wr(0xb60cu, 0x3f0243f0u) ||
            wr(PAD_CP_SP_NC_MODE_CNTL, (2u << 4) | (3u << 1)) ||
            wr(PAD_CP_UCHE_MODE_CNTL, 3u << 21) || wr(PAD_CP_RBBM_NC_MODE_CNTL, 1))
            return kIOReturnIOError;
        for (unsigned pipe = 1; pipe <= 2; ++pipe) {
            if (wr(PAD_CP_CP_APERTURE_CNTL_HOST, pipe << 12) || wr(PAD_CP_GRAS_NC_MODE_CNTL, 3u << 5))
                return kIOReturnIOError;
        }
        if (wr(PAD_CP_CP_APERTURE_CNTL_HOST, 0))
            return kIOReturnIOError;
        padConfigureGpuCache();
    }
    checkpoint(2);
    if (wr(PAD_CP_CP_PROTECT_CNTL, 0x0b))
        return kIOReturnIOError;
    for (unsigned index = 0; index < sizeof(pad_a750_cp_protect) / sizeof(pad_a750_cp_protect[0]); ++index) {
        const uint32_t value = pad_a750_cp_protect[index];
        uint32_t readback;
        if (value && (wr(PAD_CP_CP_PROTECT + index, value) ||
            rd(PAD_CP_CP_PROTECT + index, readback) || readback != value))
            return kIOReturnIOError;
    }
    if (const IOReturn gating = padEnableA750CpClockGating(io))
        return gating;
    // Complete A750 IFPC + Preemption + Dynamic BR/BV aperture power-up restore list
    // matching stock OnePlus gen7_ifpc_pwrup_reglist + gen7_9_x_ifpc_pwrup_reglist +
    // Linux v7.0 a750_ifpc_reglist + a7xx_dyn_pwrup_reglist so CP SQE restores every
    // GX register cleanly across IFPC power collapse.
    static const uint32_t kA750IfpcRegs[] = {
        0xb608u, 0xb609u, 0xb60au, 0xb60bu, 0xb60cu, // TPL1_BICUBIC_WEIGHTS_TABLE_0..4
        PAD_CP_RBBM_PERFCTR_CNTL,
        PAD_CP_TPL1_NC_MODE_CNTL,
        PAD_CP_SP_NC_MODE_CNTL,
        PAD_CP_UCHE_CMDQ_CONFIG,
        0x843u, // CP_DBG_ECO_CNTL
        PAD_CP_CP_PROTECT_CNTL,
        0xb09u, // CP_LPAC_PROTECT_CNTL
        0x850u, 0x851u, 0x852u, 0x853u, 0x854u, 0x855u, 0x856u, 0x857u,
        0x858u, 0x859u, 0x85au, 0x85bu, 0x85cu, 0x85du, 0x85eu, 0x85fu,
        0x860u, 0x861u, 0x862u, 0x863u, 0x864u, 0x865u, 0x866u, 0x867u,
        0x868u, 0x869u, 0x86au, 0x86bu, 0x86cu, 0x86du, 0x86eu, 0x86fu,
        0x870u, 0x871u, 0x872u, 0x873u, 0x874u, 0x875u, 0x876u, 0x877u,
        0x878u, 0x879u, 0x87au, 0x87bu, 0x87cu, 0x87du, 0x87eu, 0x87fu,
        PAD_CP_CP_AHB_CNTL,
    };
    uint32_t ifpcValues[sizeof(kA750IfpcRegs) / sizeof(kA750IfpcRegs[0])];
    for (unsigned index = 0; index < sizeof(ifpcValues) / sizeof(ifpcValues[0]); ++index) {
        if (rd(kA750IfpcRegs[index], ifpcValues[index]))
            return kIOReturnIOError;
    }
    uint32_t values[sizeof(pad_a750_cp_powerup) / sizeof(pad_a750_cp_powerup[0])];
    for (unsigned index = 0; index < sizeof(values) / sizeof(values[0]); ++index) {
        if (rd(pad_a750_cp_powerup[index], values[index]))
            return kIOReturnIOError;
    }
    uint32_t dynTriplets[6]{};
    uint32_t dynCount = 0;
    if (rendering == 1) {
        for (unsigned pipe = 1; pipe <= 2; ++pipe) {
            uint32_t grasVal = 0;
            if (wr(PAD_CP_CP_APERTURE_CNTL_HOST, pipe << 12) || rd(PAD_CP_GRAS_NC_MODE_CNTL, grasVal))
                return kIOReturnIOError;
            dynTriplets[dynCount * 3 + 0] = pipe << 12;
            dynTriplets[dynCount * 3 + 1] = PAD_CP_GRAS_NC_MODE_CNTL;
            dynTriplets[dynCount * 3 + 2] = grasVal;
            ++dynCount;
        }
        if (wr(PAD_CP_CP_APERTURE_CNTL_HOST, 0))
            return kIOReturnIOError;
    }
    size_t written;
    const NativeAdrenoPwrupCounts counts{
        sizeof(ifpcValues) / sizeof(ifpcValues[0]),
        sizeof(values) / sizeof(values[0]),
        dynCount
    };
    auto status = NativeAdrenoPwrupList::pack(counts, kA750IfpcRegs, ifpcValues, pad_a750_cp_powerup, values,
        dynCount ? dynTriplets : nullptr,
        static_cast<uint8_t *>(padA750GpuBuffers[3].cpu), padA750GpuExtents[3].bytes, &written);
    if (status)
        return status;

    seen.phase = 2;
    checkpoint(3);
    const auto &sqe = padA750GpuExtents[0];
    const auto &ring = padA750GpuExtents[1];
    const auto &fence = padA750GpuExtents[2];
    // Standard A7xx APRIV CP fetches, register data reads and writes.
    // The bring-up does not start the auxiliary LPAC ring.
    if (wr(PAD_CP_CP_APRIV_CNTL, 0x6f) || wr(PAD_CP_CP_BV_APRIV_CNTL, 0x0f) ||
        wr64(PAD_CP_CP_SQE_INSTR_BASE, sqe.iova))
        return kIOReturnIOError;
    const NativeAdrenoRingIo ringIo{&io, padWriteA750Cp, padReadA750Cp, [](void *cookie) {
        const auto &bus = *static_cast<const ShengGmuIo *>(cookie);
        return bus.barrier(bus.cookie);
    }, &io, padA750FenceStatus};
    const NativeAdrenoRingCache ringCache{nullptr,
        [](void *, const volatile uint32_t *, size_t) { __asm__ volatile("dsb oshst" ::: "memory"); return 0; },
        [](void *, volatile uint32_t *, size_t) { __asm__ volatile("dmb oshld" ::: "memory"); return 0; }};
    status = restarting ? padA750CpRing.restart(completed) :
        padA750CpRing.attach(&ringIo, &ringCache, padA750GpuBuffers[1].cpu, ring.bytes, ring.iova,
            padA750GpuBuffers[2].cpu, fence.bytes, fence.iova);
    if (status)
        return status;
    checkpoint(4);
    uint32_t bvLow, bvHigh;
    if (wr64(PAD_CP_CP_BV_RB_RPTR_ADDR, fence.iova + 8) || io.barrier(io.cookie) ||
        rd(PAD_CP_CP_BV_RB_RPTR_ADDR, bvLow) || rd(PAD_CP_CP_BV_RB_RPTR_ADDR + 1, bvHigh) ||
        ((uint64_t(bvHigh) << 32) | bvLow) != fence.iova + 8)
        return kIOReturnIOError;
    checkpoint(5);
    if (wr(PAD_CP_CP_SQE_CNTL, 1) || io.barrier(io.cookie))
        return kIOReturnIOError;
    seen.phase = 3;
    checkpoint(6);
    const NativeAdrenoCpInitConfig config{sqe.iova, padA750GpuExtents[3].iova, 1};
    uint32_t unusedFence = 0;
    NativeAdrenoCpInit init;
    status = init.run(&ringIo, &padA750CpRing, &config, &unusedFence, false);
    if (status)
        return status;
    uint64_t deadline;
    clock_interval_to_deadline(20, NSEC_PER_MSEC, &deadline);
    for (unsigned poll = 0; poll < 200 && mach_absolute_time() < deadline; ++poll) {
        if (rd(PAD_CP_CP_RB_RPTR, seen.rp) || rd(PAD_CP_CP_RB_WPTR, seen.wp) ||
            rd(PAD_CP_RBBM_STATUS, seen.rbbm) || rd(PAD_CP_RBBM_STATUS3, seen.status3) ||
            rd(PAD_CP_RBBM_INT_0_STATUS, seen.interrupts) || rd(PAD_CP_CP_HW_FAULT, seen.fault) ||
            rd(PAD_CP_CP_PROTECT_STATUS, seen.protect) || faulted())
            return kIOReturnIOError;
        if (seen.rp == 10 && seen.wp == 10 && !(seen.rbbm & (1u << 31)) && !seen.fault && !seen.protect) {
            seen.phase = 4;
            return kIOReturnSuccess;
        }
        IODelay(100);
    }
    return kIOReturnTimeout;
}

static void padStartA750Cp()
{
    PadA750CpObservation seen{};
    const auto status = padInitializeA750Cp(seen);
    snprintf(padA750CpReport, sizeof(padA750CpReport),
        "OPD2404 A750 CP: result=%08x phase=%u rp=%08x wp=%08x rbbm=%08x status3=%08x "
        "intr=%08x fault=%08x protect=%08x fsr=%08x clocks=%08x,%08x scm=%d,%d,%u,%d\n",
        static_cast<unsigned>(status), seen.phase, seen.rp, seen.wp, seen.rbbm, seen.status3,
        seen.interrupts, seen.fault, seen.protect, __atomic_load_n(&padA750GpuContextFault, __ATOMIC_ACQUIRE),
        padA750CpGxClock, padA750CpGxGmuClock,
        padA750CpScmInit, padA750CpScmAvailability, padA750CpScmApertureSupported, padA750CpScmAperture);
    __atomic_store_n(&padA750CpReady, 1, __ATOMIC_RELEASE);
    unsigned loadZap = 0;
    if (!status && PE_parse_boot_argn("gpu-power", &loadZap, sizeof(loadZap)) && loadZap >= 9)
        padStartA750Zap();
}
#endif
