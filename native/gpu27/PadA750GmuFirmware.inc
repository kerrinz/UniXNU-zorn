// SPDX-License-Identifier: BSD-2-Clause-Patent
#if defined(XNU_PAD_A750_GMU_FIRMWARE)
#include "AdrenoFirmware.h"
#include "PadA750HfiSource.h"
#include "NativeAdrenoSha256.h"
#include "ShengGmu.h"
#include "ShengGmuSource.h"

extern "C" const uint8_t pad_a750_gmu_image[];
extern "C" const uint64_t pad_a750_gmu_image_size;
extern "C" void CleanPoC_DcacheRegion_Force(vm_offset_t, size_t);

static char padA750GmuFirmwareReport[520];
static unsigned padA750GmuFirmwareReady;
static ShengGmuDevice padA750GmuDevice;
static ShengGmuMmio padA750GmuFirmwareMmio;
static ShengGmuIo padA750GmuRawIo;
static OSSharedPtr<IOMemoryMap> padA750GmuFirmwareMaps[ShengGmuWindows];
static uint32_t padA750GmuLastTcm, padA750GmuLastTcmValue;
static uint32_t padA750GmuIcacheCleaned;
static uint32_t padA750GmuHaltBefore, padA750GmuHaltAfter, padA750GmuHaltAck;
static uint32_t padA750GmuFaultInit, padA750GmuFaultFence, padA750GmuFaultLog[4];
static bool padA750GmuFaultCaptured;
static unsigned padA750HfiColdMismatch;

static unsigned padA750VerifyHfiCold()
{
    auto &hfi = padA750GmuDevice.hfi;
    const auto *shared = hfi.shared;
    if (!shared)
        return 1;
    const uint32_t table[] = {0, PAD_HFI_TABLE_DWORDS, 6, 12, 3, 3};
    for (unsigned i = 0; i < sizeof(table) / sizeof(table[0]); ++i) {
        if (shared[i] != table[i])
            return 2 + i;
    }
    for (unsigned q = 0; q < 3; ++q) {
        const auto *header = shared + 6 + 12 * q;
        const uint32_t expected[] = {
            1, hfi.iova + PAD_HFI_RING_DWORD_OFFSET * 4 + q * 4096,
            PAD_HFI_QUEUE_TYPE(q), 1024, 0,
        };
        for (unsigned i = 0; i < sizeof(expected) / sizeof(expected[0]); ++i) {
            if (header[i] != expected[i])
                return 8 + 12 * q + i;
        }
        if (header[10] || header[11])
            return 18 + 12 * q;
    }
    return 0;
}

static void padStartA750Hfi();

static int padA750GmuTraceRead(void *cookie, unsigned window, size_t offset, uint32_t *value)
{
    const int result = padA750GmuRawIo.read32(cookie, window, offset, value);
    constexpr size_t first = REG_GMU_CM3_ITCM_START * 4 - SHENG_GMU_CORE_GPU_DELTA;
    constexpr size_t end = REG_GMU_CM3_DTCM_START * 4 - SHENG_GMU_CORE_GPU_DELTA + 0x4000;
    if (!result && window == ShengGmuCore && offset >= first && offset < end) {
        padA750GmuLastTcm = static_cast<uint32_t>((offset + SHENG_GMU_CORE_GPU_DELTA) / 4);
        padA750GmuLastTcmValue = *value;
    }
    if (!result && window == ShengGmuCore &&
        offset == REG_GMU_GMU2HOST_INTR_INFO * 4 - SHENG_GMU_CORE_GPU_DELTA &&
        (*value & SHENG_GMU_CM3_FATAL_MASK) && !padA750GmuFaultCaptured) {
        // Preserve the original firmware's fault status before the loader
        // reasserts CM3 reset. These are read-only observations.
        padA750GmuFaultCaptured = true;
        padA750GmuRawIo.read32(cookie, window, REG_GMU_CM3_FW_INIT_RESULT * 4 - SHENG_GMU_CORE_GPU_DELTA,
            &padA750GmuFaultInit);
        padA750GmuRawIo.read32(cookie, window, REG_GMU_AHB_FENCE_STATUS * 4 - SHENG_GMU_CORE_GPU_DELTA,
            &padA750GmuFaultFence);
        __asm__ volatile("dmb oshld" ::: "memory");
        const auto *log = static_cast<const volatile uint32_t *>(padA750GmuBuffers[2].cpu);
        for (unsigned i = 0; i < sizeof(padA750GmuFaultLog) / sizeof(padA750GmuFaultLog[0]); ++i)
            padA750GmuFaultLog[i] = log[i];
    }
    return result;
}

static int padA750GmuReleaseWrite(void *cookie, unsigned window, size_t offset, uint32_t value)
{
    auto &raw = padA750GmuRawIo;
    if (window == ShengGmuCore && offset == REG_GMU_CM3_SYSRESET * 4 - SHENG_GMU_CORE_GPU_DELTA && !value) {
        if (raw.barrier(cookie))
            return 1;
        padA750HfiColdMismatch = padA750VerifyHfiCold();
        if (padA750HfiColdMismatch)
            return 1;
        // The shared loader has completed the original payload readback.
        // Publish its immutable cached image before CM3 can issue DMA.
        const auto icache = reinterpret_cast<vm_offset_t>(padA750GmuBuffers[0].cpu);
        const size_t bytes = padA750GmuExtents[0].bytes;
        for (size_t at = 0; at < bytes; at += kPadA750CpuPage)
            CleanPoC_DcacheRegion_Force(icache + at, kPadA750CpuPage);
        padA750GmuIcacheCleaned = static_cast<uint32_t>(bytes);
        // The exact Gen7 driver clears the retained GBIF halt before
        // starting CM3. Read it back without changing GX power ownership.
        const size_t halt = REG_GBIF_HALT * 4;
        if (raw.read32(cookie, ShengGmuGpu, halt, &padA750GmuHaltBefore) ||
            padA750GmuHaltBefore == UINT32_MAX ||
            raw.write32(cookie, ShengGmuGpu, halt, 0) || raw.barrier(cookie) ||
            raw.read32(cookie, ShengGmuGpu, halt, &padA750GmuHaltAfter) || padA750GmuHaltAfter ||
            raw.read32(cookie, ShengGmuGpu, REG_GBIF_HALT_ACK * 4, &padA750GmuHaltAck))
            return 1;
    }
    return raw.write32(cookie, window, offset, value);
}

static uint32_t padCheckA750GmuIcache()
{
    const AdrenoFirmwareRegion regions[] = {{0, 0x4000, 1}, {0x4000, 0xffc000, 2}, {0x10004000, 0x4000, 3}};
    AdrenoFirmwareBlock blocks[32];
    size_t count = 0;
    if (AdrenoFirmwarePlanGmu(pad_a750_gmu_image, pad_a750_gmu_image_size,
            regions, sizeof(regions) / sizeof(regions[0]), blocks, sizeof(blocks) / sizeof(blocks[0]), &count))
        return UINT32_MAX;
    const auto *cached = static_cast<const volatile uint8_t *>(padA750GmuBuffers[0].cpu);
    for (size_t i = 0; i < count; ++i) {
        const auto &block = blocks[i];
        if (block.region_identifier != 2)
            continue;
        for (size_t at = 0; at < block.bytes; ++at) {
            if (cached[block.address - 0x4000 + at] != pad_a750_gmu_image[block.payload_offset + at])
                return static_cast<uint32_t>(block.address + at);
        }
    }
    return 0;
}

static ShengGmuStatus padLoadA750Gmu(ShengGmuResult &result, uint32_t &priorReset)
{
    ArmSmmu4KStreamResult route{};
    if (__atomic_load_n(&padA750GmuDmaPhase, __ATOMIC_ACQUIRE) != 6 ||
        __atomic_load_n(&padA750SmmuGlobalFault, __ATOMIC_ACQUIRE) ||
        __atomic_load_n(&padA750SmmuContextFault, __ATOMIC_ACQUIRE) ||
        ArmSmmu4KObserveOwnedStreams(&padA750GmuSmmuIo, &padA750GmuSmmuRoute,
            &padA750GmuSmmuConfig, &route) != ArmSmmu4KSuccess)
        return ShengGmuStateMismatch;

    for (unsigned window = 0; window < ShengGmuWindows; ++window) {
        const uint64_t physical = sheng_gmu_window_physical[window];
        const size_t bytes = sheng_gmu_window_bytes[window];
        auto map = padMapA750Mmio(physical, bytes, true);
        if (!map)
            return ShengGmuIoError;
        padA750GmuFirmwareMaps[window] = map;
        padA750GmuFirmwareMmio.windows[window] = {
            reinterpret_cast<volatile unsigned char *>(map->getVirtualAddress()), physical, bytes,
        };
    }
    auto &device = padA750GmuDevice;
    const auto bound = ShengGmuBindMmio(&padA750GmuFirmwareMmio, &padA750GmuRawIo);
    if (bound != ShengGmuSuccess)
        return bound;
    device.io = padA750GmuRawIo;
    device.io.read32 = padA750GmuTraceRead;
    device.io.write32 = padA750GmuReleaseWrite;

    // The previous stages left all engines quiesced. Require the cold HFI
    // state and idle RSC before asserting reset on this GMU instance.
    auto &io = device.io;
    const size_t resetOffset = REG_GMU_CM3_SYSRESET * 4 - SHENG_GMU_CORE_GPU_DELTA;
    uint32_t hfi = 0, initialized = 0, busy = 0;
    if (io.read32(io.cookie, ShengGmuCore, resetOffset, &priorReset) ||
        io.read32(io.cookie, ShengGmuCore, REG_GMU_HFI_CTRL_STATUS * 4 - SHENG_GMU_CORE_GPU_DELTA, &hfi) ||
        io.read32(io.cookie, ShengGmuCore, REG_GMU_CM3_FW_INIT_RESULT * 4 - SHENG_GMU_CORE_GPU_DELTA, &initialized) ||
        io.read32(io.cookie, ShengGmuRscc, REG_RSCC_SEQ_BUSY_DRV0 * 4, &busy) || (hfi & 1) || initialized || busy ||
        priorReset > 1)
        return ShengGmuBusy;

    device.services.sha256 = [](void *, const void *bytes, size_t length, uint8_t digest[32]) {
        NativeAdrenoSha256::hash(static_cast<const uint8_t *>(bytes), length, digest);
        return 0;
    };
    device.services.now_us = [](void *, uint64_t *now) {
        uint64_t ns;
        absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
        *now = ns / 1000;
        return 0;
    };
    device.services.wait_us = [](void *, unsigned us) { IODelay(us); return 0; };
    const auto memory = [](unsigned index) -> ShengGmuMemory {
        const auto &extent = padA750GmuExtents[index];
        return {static_cast<volatile uint32_t *>(padA750GmuBuffers[index].cpu), extent.bytes, extent.iova};
    };
    const ShengGmuConfig config{SHENG_GMU_CHIP_ID, pad_a750_gmu_image, pad_a750_gmu_image_size,
        memory(0), memory(1), memory(4), memory(2), memory(3), SHENG_GMU_STARTUP_TIMEOUT_US / 100};
    if (io.write32(io.cookie, ShengGmuCore, resetOffset, 1) || io.barrier(io.cookie))
        return ShengGmuIoError;
    return ShengGmuLoadAndStartHfi(&device, &config, &result);
}

static void padStartA750GmuFirmware(int clocks)
{
    ShengGmuResult result{};
    uint32_t priorReset = UINT32_MAX;
    const auto status = clocks == 1 ? padLoadA750Gmu(result, priorReset) : ShengGmuStateMismatch;
    const uint32_t icache = status == ShengGmuStateMismatch && result.phase == 3 && result.reset_verified
        ? padCheckA750GmuIcache() : 0;
    snprintf(padA750GmuFirmwareReport, sizeof(padA750GmuFirmwareReport),
        "OPD2404 A750 GMU-firmware: result=%u phase=%u reset_before=%08x reset_after=%u image_hash=%u "
        "fw=%08x hfi=%08x fw_ready=%u hfi_ready=%u ao_fault=%08x cm3_fault=%08x "
        "reads=%u writes=%u polls=%u last_tcm=%08x tcm_word=%08x icache_mismatch=%08x icache_cleaned=%u "
        "halt=%08x,%08x,%08x fault_init=%08x fence=%08x log=%08x,%08x,%08x,%08x hfi_cold=%u\n",
        status, result.phase, priorReset, result.reset_verified, result.complete_hash_verified,
        result.firmware_init_result, result.hfi_status, result.firmware_ready_observed,
        result.hfi_ready_observed, result.ao_fault_status, result.cm3_fault_status,
        result.read_attempts, result.write_attempts, result.poll_reads, padA750GmuLastTcm, padA750GmuLastTcmValue,
        icache, padA750GmuIcacheCleaned,
        padA750GmuHaltBefore, padA750GmuHaltAfter, padA750GmuHaltAck, padA750GmuFaultInit, padA750GmuFaultFence,
        padA750GmuFaultLog[0], padA750GmuFaultLog[1], padA750GmuFaultLog[2], padA750GmuFaultLog[3],
        padA750HfiColdMismatch);
    __atomic_store_n(&padA750GmuFirmwareReady, 1, __ATOMIC_RELEASE);
    unsigned start = 0;
    if (status == ShengGmuSuccess &&
        PE_parse_boot_argn("gpu-power", &start, sizeof(start)) && start >= 9)
        padStartA750Hfi();
}
#endif
