// SPDX-License-Identifier: BSD-2-Clause-Patent
#if defined(XNU_PAD_A750_GMU_FIRMWARE)
#include "PadA750HfiSource.h"
#include "ShengGmuCommandDb.h"
#include "ShengGmuCommandDbSource.h"
#include <kern/clock.h>

static char padA750HfiReport[620];
static unsigned padA750HfiReady;
static char padA750GxReport[240];
static unsigned padA750GxReady;
static uint32_t padA750AcdState, padA750AcdQmpStage, padA750AcdHfiError;

// Qualcomm SM8650 AOSS QMP (power-controller@0c300000, size 0x400, IPCC MPROC@0x406000
// client=0 AOP, signal=0). Sends "{class: gpu, res: acd, val: 0|1}" to AOP so AOSS lowers
// GX voltage margin when Adreno 750 Adaptive Clock Distribution (ACD) is active.
static bool padSendAossGpuAcd(bool enable, uint32_t &stageOut)
{
    constexpr uint64_t kAossQmpBase = 0x0c300000ULL, kIpccBase = 0x00406000ULL;
    constexpr unsigned kIpccSendOff = 0x0cu;
    constexpr uint32_t kQmpMagic = 0x4d41494cu; // "MAIL"
    constexpr uint32_t kQmpStateUp = 0x0000ffffu;
    constexpr unsigned kDescMagic = 0x00u, kDescVersion = 0x04u;
    constexpr unsigned kDescUcoreLink = 0x0cu, kDescUcoreLinkAck = 0x10u;
    constexpr unsigned kDescUcoreCh = 0x14u, kDescUcoreChAck = 0x18u;
    constexpr unsigned kDescMcoreLink = 0x24u, kDescMcoreLinkAck = 0x28u;
    constexpr unsigned kDescMcoreCh = 0x2cu, kDescMcoreChAck = 0x30u;
    constexpr unsigned kDescMcoreSize = 0x34u, kDescMcoreOff = 0x38u;

    stageOut = 1;
    auto qmp = padMapA750Mmio(kAossQmpBase, 0x400, true);
    auto ipcc = padMapA750Mmio(kIpccBase, 0x1000, true);
    if (!qmp || !ipcc) return false;
    const uintptr_t base = qmp->getVirtualAddress();
    const uintptr_t ipccBase = ipcc->getVirtualAddress();
    auto kickAop = [&]() {
        __asm__ volatile("dsb sy" ::: "memory");
        write32(ipccBase, kIpccSendOff, 0u); // client=0 (AOP), signal=0
        __asm__ volatile("dsb sy" ::: "memory");
    };

    stageOut = 2;
    if (read32(base, kDescMagic) != kQmpMagic || read32(base, kDescVersion) != 1u)
        return false;
    const uint32_t mboxSize = read32(base, kDescMcoreSize);
    const uint32_t mboxOff = read32(base, kDescMcoreOff);
    if (mboxSize < 64u || mboxOff < 0x3cu || (mboxOff & 3u) || mboxOff + mboxSize > 0x400u)
        return false;

    // Match proven QcomQmp.c / Linux qcom_aoss.c handshake sequence.
    const bool alreadyOpen =
        read32(base, kDescMcoreLink) == kQmpStateUp &&
        read32(base, kDescMcoreLinkAck) == kQmpStateUp &&
        read32(base, kDescMcoreCh) == kQmpStateUp &&
        read32(base, kDescUcoreCh) == kQmpStateUp &&
        read32(base, kDescMcoreChAck) == kQmpStateUp;

    if (!alreadyOpen) {
        // 1. Link handshake.
        stageOut = 3;
        write32(base, kDescUcoreLinkAck, read32(base, kDescUcoreLink));
        write32(base, kDescMcoreLink, kQmpStateUp);
        kickAop();
        bool linkReady = false;
        for (unsigned i = 0; i < 200; ++i) {
            if (read32(base, kDescMcoreLinkAck) == kQmpStateUp) {
                linkReady = true;
                break;
            }
            IOSleep(1);
        }
        if (!linkReady) return false;

        // 2. Channel handshake: MCORE_CH=UP -> wait UCORE_CH=UP -> UCORE_CH_ACK=UP -> wait MCORE_CH_ACK=UP.
        stageOut = 4;
        write32(base, kDescMcoreCh, kQmpStateUp);
        kickAop();
        bool ucoreChReady = false;
        for (unsigned i = 0; i < 200; ++i) {
            if (read32(base, kDescUcoreCh) == kQmpStateUp) {
                ucoreChReady = true;
                break;
            }
            IOSleep(1);
        }
        if (!ucoreChReady) return false;
        write32(base, kDescUcoreChAck, kQmpStateUp);
        kickAop();
        bool mcoreChAck = false;
        for (unsigned i = 0; i < 200; ++i) {
            if (read32(base, kDescMcoreChAck) == kQmpStateUp) {
                mcoreChAck = true;
                break;
            }
            IOSleep(1);
        }
        if (!mcoreChAck) return false;
    }

    // 3. Transmit zero-padded 4-byte-aligned ASCII JSON message (Linux QMP_MSG_LEN = 96).
    stageOut = 5;
    for (unsigned i = 0; i < 50 && read32(base, mboxOff) != 0u; ++i) IOSleep(1);
    if (read32(base, mboxOff) != 0u) return false;

    const char *msg = enable ? "{class: gpu, res: acd, val: 1}" : "{class: gpu, res: acd, val: 0}";
    uint8_t buf[96]{};
    const size_t rawLen = strlen(msg); // 30 bytes
    memcpy(buf, msg, rawLen);
    const uint32_t msgLen = (mboxSize >= 100u) ? 96u : 32u;
    for (uint32_t off = 0; off < msgLen; off += 4u) {
        uint32_t word = 0;
        memcpy(&word, buf + off, 4u);
        write32(base, mboxOff + 4u + off, word);
    }
    __asm__ volatile("dsb sy" ::: "memory");
    write32(base, mboxOff, msgLen);
    kickAop();

    stageOut = 6;
    for (unsigned i = 0; i < 200; ++i) {
        if (read32(base, mboxOff) == 0u) {
            stageOut = 7; // ACKed by AOP
            return true;
        }
        IOSleep(1);
    }
    // Abandon timed-out send so AOP mailbox is not left wedged.
    write32(base, mboxOff, 0u);
    __asm__ volatile("dsb sy" ::: "memory");
    return false;
}

struct PadA750HfiQueueSnapshot {
    uint32_t table;
    uint32_t version, first, stride, queues, active;
    uint32_t command[7];
    uint32_t status, type, read, write;
    uint32_t packet[4];
    uint32_t debugRead, debugWrite, debugHeader;
};

static void padReadA750HfiQueues(PadA750HfiQueueSnapshot &out)
{
    const auto *shared = padA750GmuDevice.hfi.shared;
    if (!shared)
        return;
    __asm__ volatile("dmb oshld" ::: "memory");
    out.table = shared[1];
    out.version = shared[0];
    out.first = shared[2];
    out.stride = shared[3];
    out.queues = shared[4];
    out.active = shared[5];
    for (unsigned i = 0; i < 5; ++i)
        out.command[i] = shared[6 + i];
    out.command[5] = shared[6 + 10];
    out.command[6] = shared[6 + 11];
    const auto *response = shared + 6 + 12;
    out.status = response[0];
    out.type = response[2];
    out.read = response[10];
    out.write = response[11];
    const auto *debug = response + 12;
    out.debugRead = debug[10];
    out.debugWrite = debug[11];
    __asm__ volatile("dmb oshld" ::: "memory");
    constexpr unsigned kRingWords = 1024;
    const auto *ring = shared + PAD_HFI_RING_DWORD_OFFSET + kRingWords;
    if (out.read < kRingWords && out.read != out.write) {
        for (unsigned i = 0; i < sizeof(out.packet) / sizeof(out.packet[0]); ++i)
            out.packet[i] = ring[(out.read + i) & (kRingWords - 1)];
    }
    if (out.debugRead < kRingWords && out.debugRead != out.debugWrite)
        out.debugHeader = ring[kRingWords + out.debugRead];
}

static int padReadA750HfiCore(uint32_t reg, uint32_t &value)
{
    auto &io = padA750GmuDevice.io;
    return io.read32(io.cookie, ShengGmuCore, reg * 4 - SHENG_GMU_CORE_GPU_DELTA, &value);
}

static int padWriteA750HfiCore(uint32_t reg, uint32_t value)
{
    auto &io = padA750GmuDevice.io;
    return io.write32(io.cookie, ShengGmuCore, reg * 4 - SHENG_GMU_CORE_GPU_DELTA, value) ||
        io.barrier(io.cookie);
}

static constexpr uint32_t kPadGmuRegAoHostIntrClr = 0x23b04u;
static uint32_t padA750FenceErrCleared;

static bool padA750HfiHealthy()
{
    uint32_t reset, ready, ao, cm3;
    if (__atomic_load_n(&padA750SmmuGlobalFault, __ATOMIC_ACQUIRE) ||
        __atomic_load_n(&padA750SmmuContextFault, __ATOMIC_ACQUIRE) ||
        padReadA750HfiCore(REG_GMU_CM3_SYSRESET, reset) || reset != 0 ||
        padReadA750HfiCore(REG_GMU_HFI_CTRL_STATUS, ready) || !(ready & 1) ||
        padReadA750HfiCore(REG_GMU_AO_HOST_INTERRUPT_STATUS, ao) ||
        padReadA750HfiCore(REG_GMU_GMU2HOST_INTR_INFO, cm3) || (cm3 & SHENG_GMU_CM3_FATAL_MASK))
        return false;
    // Under IFPC, GMU_AO_HOST_INTERRUPT_STATUS bit 3 (FENCE_ERR) is a recoverable
    // AHB fence notification (matching Linux a6xx_gmu.c), not a fatal GMU fault.
    // Clear it and keep DCVS/HFI alive; only WDOG_BITE (bit 0) and HOST_AHB_BUS_ERROR (bit 5) are fatal.
    if (__atomic_load_n(&padA750IfpcActive, __ATOMIC_ACQUIRE)) {
        constexpr uint32_t kFenceErrBit = 1u << 3;
        if (ao & kFenceErrBit) {
            (void)padWriteA750HfiCore(kPadGmuRegAoHostIntrClr, kFenceErrBit);
            __atomic_add_fetch(&padA750FenceErrCleared, 1u, __ATOMIC_RELAXED);
            ao &= ~kFenceErrBit;
        }
    }
    return !(ao & SHENG_GMU_AO_FATAL_MASK);
}

static AdrenoHfiStartupStatus padA750HfiVotes(AdrenoHfiStartupConfig &config, ShengGmuDbStatus &dbStatus)
{
    const auto map = padMapA750Mmio(SHENG_GMU_COMMAND_DB_BASE, SHENG_GMU_COMMAND_DB_BYTES);
    auto *copy = map ? static_cast<uint8_t *>(IOMallocData(SHENG_GMU_COMMAND_DB_BYTES)) : nullptr;
    if (!copy)
        return AdrenoHfiStartupInvalid;
    for (size_t offset = 0; offset < SHENG_GMU_COMMAND_DB_BYTES; offset += sizeof(uint32_t)) {
        const uint32_t value = read32(map->getVirtualAddress(), static_cast<unsigned>(offset));
        memcpy(copy + offset, &value, sizeof(value));
    }
    ShengGmuVoteInputs votes{};
    votes.chip_id = SHENG_GMU_CHIP_ID;
    // Board AOP DB version from the bound OPD2404 cold-boot receipt.
    dbStatus = ShengGmuCommandDbInputs(copy, SHENG_GMU_COMMAND_DB_BYTES, 1, &votes);
    const auto status = dbStatus == ShengGmuDbSuccess ? ShengGmuBuildStartup(&votes, &config) : AdrenoHfiStartupInvalid;
    IOFreeData(copy, SHENG_GMU_COMMAND_DB_BYTES);
    return status;
}

static AdrenoHfiStatus padA750HfiExchange(unsigned id, const uint32_t *data, size_t words,
    uint32_t &header, uint32_t &error, uint32_t *value = nullptr)
{
    auto &hfi = padA750GmuDevice.hfi;
    if (!padA750HfiHealthy())
        return AdrenoHfiWaitError;
    uint64_t deadline;
    // Use the original Gen7 HFI completion signal and deadline. The message
    // interrupt follows firmware's publication of the response queue data.
    constexpr uint32_t kMessageQueue = 1;
    clock_interval_to_deadline(1000, NSEC_PER_MSEC, &deadline);
    auto status = AdrenoHfiSend(&hfi, id, data, words, &header);
    if (status != AdrenoHfiSuccess)
        return status;
    uint32_t reply[16];
    size_t replyWords = 0;
    for (unsigned poll = 0; poll < 1000 && mach_absolute_time() < deadline; ++poll) {
        uint32_t interrupts;
        if (!padA750HfiHealthy() || padReadA750HfiCore(REG_GMU_GMU2HOST_INTR_INFO, interrupts))
            return AdrenoHfiWaitError;
        if (interrupts & kMessageQueue) {
            if (padWriteA750HfiCore(REG_GMU_GMU2HOST_INTR_CLR, kMessageQueue))
                return AdrenoHfiWaitError;
            status = AdrenoHfiPoll(&hfi, reply, sizeof(reply) / sizeof(reply[0]), &replyWords, &error);
            if (status != AdrenoHfiEmpty) {
                if (value && status == AdrenoHfiSuccess) {
                    if (replyWords != 1) return AdrenoHfiCorrupt;
                    *value = reply[0];
                }
                return status;
            }
        }
        IOSleep(1);
    }
    return AdrenoHfiTimeout;
}

struct PadA750GxObservation {
    uint32_t header, error, interrupt, gxBefore, gxDuring, fence;
    unsigned phase, vote, held;
};

static IOReturn padObserveA750Gx(PadA750GxObservation &seen)
{
    constexpr unsigned kGxCfgGdsc = 0x9060; // stock GX GDSCR + CFG_GDSCR_OFFSET
    constexpr uint32_t kGxPowerUp = 1u << 16;
    constexpr uint32_t kOobGpuSet = 1u << 30;
    constexpr uint32_t kOobGpuAck = 1u << 31;
    auto cc = padMapA750Mmio(kPadA750GpuCc, kPadA750GpuCcBytes);
    if (!cc || !padA750HfiHealthy())
        return kIOReturnNotReady;
    const uintptr_t base = cc->getVirtualAddress();
    seen.gxBefore = read32(base, kGxCfgGdsc);
    if (seen.gxBefore == UINT32_MAX)
        return kIOReturnIOError;
    unsigned bandwidth = 0;
    const uint32_t perf = ShengGmuPerfVote(1, &bandwidth);
    if (perf != 1 || !bandwidth)
        return kIOReturnUnsupported;
    const uint32_t payload[] = {1, perf, bandwidth}; // blocking HFI GX_BW_PERF_VOTE
    seen.phase = 1;
    seen.vote = padA750HfiExchange(30, payload, sizeof(payload) / sizeof(payload[0]), seen.header, seen.error);
    if (seen.vote != AdrenoHfiSuccess)
        return kIOReturnIOError;

    seen.phase = 2;
    if (padReadA750HfiCore(REG_GMU_GMU2HOST_INTR_INFO, seen.interrupt) || (seen.interrupt & kOobGpuAck))
        return kIOReturnBusy;
    if (padWriteA750HfiCore(REG_GMU_HOST2GMU_INTR_SET, kOobGpuSet))
        return kIOReturnIOError;
    IOReturn result = kIOReturnTimeout;
    uint64_t deadline;
    clock_interval_to_deadline(20, NSEC_PER_MSEC, &deadline);
    for (unsigned poll = 0; poll < 200 && mach_absolute_time() < deadline; ++poll) {
        if (!padA750HfiHealthy() || padReadA750HfiCore(REG_GMU_GMU2HOST_INTR_INFO, seen.interrupt)) {
            result = kIOReturnIOError;
            break;
        }
        seen.gxDuring = read32(base, kGxCfgGdsc);
        if ((seen.interrupt & kOobGpuAck) && seen.gxDuring != UINT32_MAX && (seen.gxDuring & kGxPowerUp)) {
            result = padReadA750HfiCore(REG_GMU_AO_AHB_FENCE_CTRL, seen.fence) ? kIOReturnIOError : kIOReturnSuccess;
            break;
        }
        IODelay(100);
    }
    unsigned prepareGpu = 0;
    if (!result && !seen.fence &&
        PE_parse_boot_argn("gpu-power", &prepareGpu, sizeof(prepareGpu)) && prepareGpu >= 9 &&
        padPrepareA750GpuDma() == kIOReturnSuccess) {
        unsigned startCp = 0;
        if (PE_parse_boot_argn("gpu-power", &startCp, sizeof(startCp)) && startCp >= 9)
            padStartA750Cp();
    }
    // Release OOB_GPU once graphics bring-up finishes if GMU IFPC is enabled so
    // the hardware power-collapses GX during idle and inter-frame gaps.
    // Otherwise hold OOB_GPU for the lifetime of the published graphics service.
#if defined(XNU_PAD_A750_GRAPHICS)
    const bool allowIfpc = padA750GraphicsLive && !result &&
        __atomic_load_n(&padA750IfpcState, __ATOMIC_ACQUIRE) == 2u;
    if (allowIfpc) {
        // Select countable 0x4 on XOCLK_4 (0x1f84c) to observe hardware IFPC collapse count.
        uint32_t sel1 = 0, cntEn = 0;
        if (!padReadA750HfiCore(kPadGmuRegPwrCntSel1, sel1) &&
            !padReadA750HfiCore(kPadGmuRegPwrCntEnable, cntEn)) {
            (void)padWriteA750HfiCore(kPadGmuRegPwrCntSel1, (sel1 & ~0xffu) | 0x4u);
            (void)padWriteA750HfiCore(kPadGmuRegPwrCntEnable, cntEn | (1u << 4));
        }
        __atomic_store_n(&padA750IfpcActive, 1u, __ATOMIC_RELEASE);
        seen.held = 0;
    } else {
        seen.held = padA750GraphicsLive;
    }
#endif
    if (padWriteA750HfiCore(REG_GMU_GMU2HOST_INTR_CLR, kOobGpuAck) ||
        (!seen.held && padWriteA750HfiCore(REG_GMU_HOST2GMU_INTR_SET, kOobGpuAck)))
        return kIOReturnIOError;
    if (!result)
        seen.phase = 3;
    return result;
}

#if defined(XNU_PAD_A750_GRAPHICS)
#include "PadA750Dcvs.inc"
#endif

static void padStartA750Gx()
{
    PadA750GxObservation seen{};
    const IOReturn result = padObserveA750Gx(seen);
    snprintf(padA750GxReport, sizeof(padA750GxReport),
        "OPD2404 A750 GX: result=%08x phase=%u vote=%u header=%08x fw_error=%08x "
        "intr=%08x gx_before=%08x gx_during=%08x fence=%08x held=%u\n",
        static_cast<unsigned>(result), seen.phase, seen.vote, seen.header, seen.error,
        seen.interrupt, seen.gxBefore, seen.gxDuring, seen.fence, seen.held);
    __atomic_store_n(&padA750GxReady, 1, __ATOMIC_RELEASE);
#if defined(XNU_PAD_A750_GRAPHICS)
    if (!result && (seen.held || padA750GraphicsLive)) padStartA750Dcvs();
#endif
}

static void padStartA750Hfi()
{
    auto &device = padA750GmuDevice;
    AdrenoHfiStartupConfig config{};
    ShengGmuDbStatus dbStatus = ShengGmuDbArgument;
    AdrenoHfiStatus exchange = AdrenoHfiInvalid;
    uint32_t version = UINT32_MAX, header = 0, error = 0;
    unsigned acknowledged = 0;
    unsigned stage = AdrenoHfiStageNone;
    if (padA750HfiHealthy() && !padReadA750HfiCore(REG_GMU_CM3_DTCM_START + 0xffc, version) &&
        version == 0x20060001 && padA750HfiVotes(config, dbStatus) == AdrenoHfiStartupSuccess) {
        // OnePlus HFI 2.6.1 uses a versioned performance table (message 15).
        // The two sections carry GX and GMU OPPs in kHz, with ACD disabled.
        uint32_t payload[159]{};
        unsigned stock = 1;
        PE_parse_boot_argn("gpu-stock-dvfs", &stock, sizeof(stock));
        if (stock != 1 && config.gpu_count > 5) {
            for (unsigned i = 5; i < config.gpu_count; ++i) {
                config.gpu[i].hz = 0;
                config.gpu[i].vote = 0;
            }
            config.gpu_count = 5;
        }
        size_t size = 0;
        payload[size++] = 0;
        payload[size++] = 1; // HFI_TABLE_GPU_PERF
        payload[size++] = config.gpu_count;
        payload[size++] = 3;
        for (unsigned i = 0; i < config.gpu_count; ++i) {
            payload[size++] = config.gpu[i].vote;
            payload[size++] = UINT32_MAX;
            payload[size++] = static_cast<uint32_t>(config.gpu[i].hz / 1000);
        }
        payload[size++] = config.gmu_count;
        payload[size++] = 2;
        for (unsigned i = 0; i < config.gmu_count; ++i) {
            payload[size++] = config.gmu[i].vote;
            payload[size++] = static_cast<uint32_t>(config.gmu[i].hz / 1000);
        }
        stage = AdrenoHfiStagePerformance;
        exchange = padA750HfiExchange(15, payload, size, header, error);
        if (exchange == AdrenoHfiSuccess) {
            acknowledged |= 1u << stage;
            stage = AdrenoHfiStageBandwidth;
            uint32_t id = 0;
            if (AdrenoHfiStartupEncode(&config, AdrenoHfiStageBandwidth, &id, payload, sizeof(payload) / sizeof(payload[0]), &size)) {
                exchange = AdrenoHfiInvalid;
            } else {
                exchange = padA750HfiExchange(id, payload, size, header, error);
            }
        }
        // Enable stock OPD2404 GPU Adaptive Clock Distribution (ACD) by default to match
        // Android's GX voltage/thermal envelope (~77-81 C @ 903 MHz sustained). Boot arg
        // `opd2404-gpu-no-acd=1` remains available as a diagnostic disable toggle.
        unsigned acdDisable = 0;
        PE_parse_boot_argn("gpu-no-acd", &acdDisable, sizeof(acdDisable));
        if (acdDisable) {
            __atomic_store_n(&padA750AcdQmpStage, 0u, __ATOMIC_RELAXED);
            __atomic_store_n(&padA750AcdState, 0u, __ATOMIC_RELAXED);
        }
        if (exchange == AdrenoHfiSuccess && !acdDisable && stock == 1 && config.gpu_count == 13) {
            static constexpr uint32_t kOpd2404AcdLevels[12] = {
                0xc82f5ffdu, // 231 MHz (lvl 1)
                0xc82c5ffdu, // 310 MHz (lvl 2)
                0xc02e5ffdu, // 366 MHz (lvl 3)
                0xc02d5ffdu, // 422 MHz (lvl 4)
                0xc02a5ffdu, // 500 MHz (lvl 5)
                0x882c5ffdu, // 578 MHz (lvl 6)
                0x882a5ffdu, // 629 MHz (lvl 7)
                0x882a5ffdu, // 680 MHz (lvl 8)
                0x882a5ffdu, // 720 MHz (lvl 9)
                0x882a5ffdu, // 770 MHz (lvl 10)
                0x882a5ffdu, // 834 MHz (lvl 11)
                0x882a5ffdu, // 903 MHz (lvl 12)
            };
            uint32_t qmpStage = 0;
            if (padSendAossGpuAcd(true, qmpStage)) {
                __atomic_store_n(&padA750AcdQmpStage, qmpStage, __ATOMIC_RELAXED);
                config.acd_version = 1;
                config.acd_enable_mask = 0x1ffeu; // bits 1..12
                config.acd_stride = 1;
                config.acd_count = 12;
                for (unsigned i = 0; i < 12; ++i) config.acd_data[i] = kOpd2404AcdLevels[i];
                uint32_t acdId = 0, acdHdr = 0, acdErr = 0;
                size_t acdWords = 0;
                AdrenoHfiStatus acdRc = AdrenoHfiInvalid;
                if (!AdrenoHfiStartupEncode(&config, AdrenoHfiStageAcdEnable, &acdId, payload, sizeof(payload) / sizeof(payload[0]), &acdWords)) {
                    acdRc = padA750HfiExchange(acdId, payload, acdWords, acdHdr, acdErr);
                }
                if (acdRc == AdrenoHfiSuccess && !acdErr) {
                    if (!AdrenoHfiStartupEncode(&config, AdrenoHfiStageAcdTable, &acdId, payload, sizeof(payload) / sizeof(payload[0]), &acdWords)) {
                        acdRc = padA750HfiExchange(acdId, payload, acdWords, acdHdr, acdErr);
                    }
                }
                if (acdRc == AdrenoHfiSuccess && !acdErr) {
                    __atomic_store_n(&padA750AcdState, 2u, __ATOMIC_RELAXED); // AOSS + GMU ACD active!
                } else {
                    __atomic_store_n(&padA750AcdState, 3u, __ATOMIC_RELAXED);
                    __atomic_store_n(&padA750AcdHfiError, acdErr ? acdErr : uint32_t(acdRc), __ATOMIC_RELAXED);
                    uint32_t revStage = 0;
                    (void)padSendAossGpuAcd(false, revStage);
                }
            } else {
                __atomic_store_n(&padA750AcdQmpStage, qmpStage, __ATOMIC_RELAXED);
                __atomic_store_n(&padA750AcdState, 1u, __ATOMIC_RELAXED); // QMP failed
            }
        }
        // Enable stock OPD2404 Adreno 750 Inter-Frame Power Collapse (IFPC) with stock
        // 300 us hysteresis (0x1680) via HFI_FEATURE_IFPC (id=11, {9, 1, 0x1680}).
        // Fail-safe: if GMU rejects IFPC, OOB_GPU stays held and GPU runs without IFPC.
        unsigned ifpcDisable = 0;
        PE_parse_boot_argn("gpu-no-ifpc", &ifpcDisable, sizeof(ifpcDisable));
        if (exchange == AdrenoHfiSuccess && !ifpcDisable && stock == 1) {
            config.enable_ifpc = 1;
            uint32_t ifpcId = 0, ifpcHdr = 0, ifpcErr = 0;
            size_t ifpcWords = 0;
            AdrenoHfiStatus ifpcRc = AdrenoHfiInvalid;
            if (!AdrenoHfiStartupEncode(&config, AdrenoHfiStageIfpc, &ifpcId, payload, sizeof(payload) / sizeof(payload[0]), &ifpcWords)) {
                ifpcRc = padA750HfiExchange(ifpcId, payload, ifpcWords, ifpcHdr, ifpcErr);
            }
            if (ifpcRc == AdrenoHfiSuccess && !ifpcErr) {
                __atomic_store_n(&padA750IfpcState, 2u, __ATOMIC_RELEASE);
                acknowledged |= 1u << AdrenoHfiStageIfpc;
            } else {
                config.enable_ifpc = 0;
                __atomic_store_n(&padA750IfpcState, 3u, __ATOMIC_RELEASE);
                __atomic_store_n(&padA750IfpcHfiError, ifpcErr ? ifpcErr : uint32_t(ifpcRc), __ATOMIC_RELAXED);
            }
        }
        const AdrenoHfiStartupStage next[] = {AdrenoHfiStageCoreStart, AdrenoHfiStageStart};
        for (const auto nextStage : next) {
            if (exchange != AdrenoHfiSuccess)
                break;
            acknowledged |= 1u << stage;
            stage = nextStage;
            uint32_t id = 0;
            if (AdrenoHfiStartupEncode(&config, nextStage, &id, payload, sizeof(payload) / sizeof(payload[0]), &size)) {
                exchange = AdrenoHfiInvalid;
                break;
            }
            exchange = padA750HfiExchange(id, payload, size, header, error);
        }
        if (exchange == AdrenoHfiSuccess && !padA750HfiHealthy())
            exchange = AdrenoHfiWaitError;
        if (exchange == AdrenoHfiSuccess) {
            acknowledged |= 1u << stage;
            stage = AdrenoHfiStageComplete;
        }
    }
    uint32_t reset = 0;
    PadA750HfiQueueSnapshot queues{};
    if (exchange != AdrenoHfiSuccess && stage != AdrenoHfiStageNone) {
        padReadA750HfiQueues(queues);
        device.poisoned = 1;
        device.hfi.poisoned = 1;
        if (padWriteA750HfiCore(REG_GMU_CM3_SYSRESET, 1) || padReadA750HfiCore(REG_GMU_CM3_SYSRESET, reset))
            reset = UINT32_MAX;
    }
    snprintf(padA750HfiReport, sizeof(padA750HfiReport),
        "OPD2404 A750 HFI: result=%u stage=%u ack=%08x db=%u version=%08x header=%08x error=%08x "
        "skipped=%u skipped_header=%08x skipped_code=%08x reset=%08x table=%u response=%08x,%08x,%u,%u "
        "packet=%08x,%08x,%08x,%08x debug=%u,%u,%08x "
        "qtbl=%x,%x,%x,%x,%x cmd=%x,%x,%x,%x,%x,%x,%x\n",
        exchange, stage, acknowledged, dbStatus, version, header, error,
        device.hfi.skipped, device.hfi.skipped_header, device.hfi.skipped_code, reset,
        queues.table, queues.status, queues.type, queues.read, queues.write,
        queues.packet[0], queues.packet[1], queues.packet[2], queues.packet[3],
        queues.debugRead, queues.debugWrite, queues.debugHeader,
        queues.version, queues.first, queues.stride, queues.queues, queues.active,
        queues.command[0], queues.command[1], queues.command[2], queues.command[3], queues.command[4],
        queues.command[5], queues.command[6]);
    __atomic_store_n(&padA750HfiReady, 1, __ATOMIC_RELEASE);
    unsigned gx = 0;
    if (stage == AdrenoHfiStageComplete &&
        PE_parse_boot_argn("gpu-power", &gx, sizeof(gx)) && gx >= 9)
        padStartA750Gx();
}
#endif
