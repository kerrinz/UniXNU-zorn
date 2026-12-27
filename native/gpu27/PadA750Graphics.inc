// SPDX-License-Identifier: BSD-2-Clause-Patent
#if defined(XNU_PAD_A750_GRAPHICS)
#include "NativeAdrenoSubmit.h"
#include "NativeAdrenoTimer.h"
#include "NativeAdrenoABI.h"
#include <libkern/c++/OSKext.h>
#include <libkern/c++/OSSerialize.h>
#include <libkern/OSKextLib.h>
#include <mach/kmod.h>

extern "C" IOReturn native_adreno_publish(NativeAdrenoVm *, NativeAdrenoSubmit *, NativeAdrenoRing *,
    const NativeAdrenoRingClock *, const NativeAdrenoTimer *, const NativeAdrenoAbiDeviceInfo *, uint32_t, uint32_t);
extern "C" void native_adreno_set_restart(NativeAdrenoRestart, void *);
extern "C" void native_adreno_gpu_interrupt(uint32_t);
extern "C" uint32_t native_adreno_publish_stats(uint32_t *);
extern "C" bool native_adreno_fences(uint32_t *, uint32_t *);
extern "C" bool native_adreno_fences_detail(uint32_t *, uint32_t *, uint32_t *);
extern "C" void zorn_gpu27_accelerator_init(const OSMetaClass *parent);
extern "C" IOService *native_adreno_accelerator_allocate();
extern "C" void opd2404_prepare_read_worker();
extern "C" unsigned native_adreno_accelerator_instance_size();
extern "C" kmod_info_t g_kernel_kmod_info;
extern "C" volatile uint32_t native_adreno_wc_enabled;
extern "C" volatile uint32_t native_adreno_cp_aperture[4], native_adreno_table_switches[8], native_adreno_cp_check[6];
extern "C" volatile uint32_t native_adreno_bo_memory[8], native_adreno_view_diag[6], native_adreno_table_pages[4], native_adreno_kernel_alloc_fail[6];
extern "C" volatile uint32_t native_adreno_map_fail[7][2], native_adreno_client_stats[5][6], native_adreno_method_stats[22][4];
extern "C" { volatile uint32_t native_gpu_dcvs[15]; }
extern "C" uint64_t opd2404_cache_ranges[4], opd2404_read_worker[2], opd2404_snooped_imports[3], opd2404_read_clean_bytes[2], opd2404_private_noncoh[2];
extern "C" volatile uint32_t pad_slab_pool_stats[8], pad_smmu_large_stats[4];
extern "C" void padInitA750SlabPool(void);
#ifdef XNU_PAD_A750_SCOPED_IMPORTS
extern "C" uint64_t opd2404_scoped_maintenance[4];
#endif
static bool padA750HfiHealthy();
static bool padSerializeGpuTiming(void *, void *, OSSerialize *);
static bool padSerializeFenceTiming(void *, void *, OSSerialize *);
static bool padSerializeGovernor(void *, void *, OSSerialize *);

static bool padSerializeCacheMaint(void *, void *, OSSerialize *serializer)
{
    uint64_t uptime = 0, maintNs = 0;
    absolutetime_to_nanoseconds(mach_absolute_time(), &uptime);
    absolutetime_to_nanoseconds(__atomic_load_n(&opd2404_cache_ranges[3], __ATOMIC_RELAXED), &maintNs);
    const struct { const char *key; uint64_t value; } fields[] = {
        {"UptimeNS", uptime},
        {"MaintBytes", __atomic_load_n(&opd2404_cache_ranges[0], __ATOMIC_RELAXED)},
        {"MaintFragments", __atomic_load_n(&opd2404_cache_ranges[1], __ATOMIC_RELAXED)},
        {"MaintBatches", __atomic_load_n(&opd2404_cache_ranges[2], __ATOMIC_RELAXED)},
        {"MaintNS", maintNs},
        {"ReadWorkerBytes", __atomic_load_n(&opd2404_read_worker[0], __ATOMIC_RELAXED)},
        {"ReadWorkerCanceledBytes", __atomic_load_n(&opd2404_read_worker[1], __ATOMIC_RELAXED)},
        {"SnoopedImports", __atomic_load_n(&opd2404_snooped_imports[0], __ATOMIC_RELAXED)},
        {"SnoopedBytes", __atomic_load_n(&opd2404_snooped_imports[1], __ATOMIC_RELAXED)},
        {"ReadCleanRO", __atomic_load_n(&opd2404_read_clean_bytes[0], __ATOMIC_RELAXED)},
        {"ReadCleanRW", __atomic_load_n(&opd2404_read_clean_bytes[1], __ATOMIC_RELAXED)},
        {"PrivateNonCohMaps", __atomic_load_n(&opd2404_private_noncoh[0], __ATOMIC_RELAXED)},
        {"PrivateNonCohBytes", __atomic_load_n(&opd2404_private_noncoh[1], __ATOMIC_RELAXED)},
#ifdef XNU_PAD_A750_SCOPED_IMPORTS
        {"ScopedPublishCalls", __atomic_load_n(&opd2404_scoped_maintenance[0], __ATOMIC_RELAXED)},
        {"ScopedPublishSkipped", __atomic_load_n(&opd2404_scoped_maintenance[1], __ATOMIC_RELAXED)},
        {"ScopedAcquireCalls", __atomic_load_n(&opd2404_scoped_maintenance[2], __ATOMIC_RELAXED)},
        {"ScopedAcquireWrites", __atomic_load_n(&opd2404_scoped_maintenance[3], __ATOMIC_RELAXED)},
#else
        {"ScopedPublishCalls", 0},
        {"ScopedPublishSkipped", 0},
        {"ScopedAcquireCalls", 0},
        {"ScopedAcquireWrites", 0},
#endif
    };
    OSSharedPtr<OSDictionary> sample(OSDictionary::withCapacity(sizeof(fields) / sizeof(fields[0])), OSNoRetain);
    if (!sample) return false;
    for (const auto &field : fields) {
        OSSharedPtr<OSNumber> value(OSNumber::withNumber(field.value, 64), OSNoRetain);
        if (!value || !sample->setObject(field.key, value.get())) return false;
    }
    return sample->serialize(serializer);
}

static bool padSerializeGpuMemory(void *, void *, OSSerialize *serializer)
{
    uint32_t maxPeakObjs = 0, totalRefused = 0, lastRefuseStatus = 0, lastRefuseBytes = 0;
    for (unsigned slot = 0; slot < 5; ++slot) {
        const uint32_t peak = native_adreno_client_stats[slot][1];
        const uint32_t refused = native_adreno_client_stats[slot][2];
        if (peak > maxPeakObjs) maxPeakObjs = peak;
        if (refused) {
            totalRefused += refused;
            lastRefuseStatus = native_adreno_client_stats[slot][3];
            lastRefuseBytes = native_adreno_client_stats[slot][4];
        }
    }
    const struct { const char *key; uint64_t value; } fields[] = {
        {"BoAllocCount", native_adreno_bo_memory[0]},
        {"BoLiveMiB", native_adreno_bo_memory[4]},
        {"BoPeakMiB", native_adreno_bo_memory[5]},
        {"BoAllocFailed", native_adreno_bo_memory[2]},
        {"BoAllocFailStatus", native_adreno_bo_memory[3]},
        {"KernelAllocFailed", native_adreno_kernel_alloc_fail[5]},
        {"KernelAllocFailWhere", native_adreno_kernel_alloc_fail[0]},
        {"KernelAllocFailStatus", native_adreno_kernel_alloc_fail[1]},
        {"ViewCalls", native_adreno_view_diag[0]},
        {"ViewNew", native_adreno_view_diag[1]},
        {"ViewCached", native_adreno_view_diag[2]},
        {"ViewFailed", native_adreno_view_diag[3]},
        {"ViewFailStatus", native_adreno_view_diag[4]},
        {"MapFail0Status", native_adreno_map_fail[0][0]},
        {"MapFail0Count", native_adreno_map_fail[0][1]},
        {"MapFail1Status", native_adreno_map_fail[1][0]},
        {"MapFail1Count", native_adreno_map_fail[1][1]},
        {"MapFailSpanCount", native_adreno_map_fail[5][0]},
        {"MapFailObjCount", native_adreno_map_fail[5][1]},
        {"TablePagesLive", native_adreno_table_pages[0]},
        {"TablePagesTaken", native_adreno_table_pages[1]},
        {"TablePagesFreed", native_adreno_table_pages[2]},
        {"TablePagesRefused", native_adreno_table_pages[3]},
        {"ClientPeakObjs", maxPeakObjs},
        {"ClientRefusedAllocs", totalRefused},
        {"ClientLastRefuseStatus", lastRefuseStatus},
        {"ClientLastRefuseBytes", lastRefuseBytes},
        {"MethodBoAllocCalls", native_adreno_method_stats[NativeAdrenoMethodBoAlloc][0]},
        {"MethodBoAllocFails", native_adreno_method_stats[NativeAdrenoMethodBoAlloc][1]},
        {"MethodBoMapCalls", native_adreno_method_stats[NativeAdrenoMethodBoMap][0]},
        {"MethodBoMapFails", native_adreno_method_stats[NativeAdrenoMethodBoMap][1]},
        {"MethodBoCpuMapFails", native_adreno_method_stats[NativeAdrenoMethodBoCpuMap][1]},
        {"SlabPoolSlabs", pad_slab_pool_stats[0]},
        {"SlabPoolFree2M", pad_slab_pool_stats[1]},
        {"SlabPoolSplit", pad_slab_pool_stats[2]},
        {"SlabPoolFree64K", pad_slab_pool_stats[3]},
        {"SlabPoolAllocs", pad_slab_pool_stats[4]},
        {"SlabPoolRuns2M", pad_slab_pool_stats[5]},
        {"SlabPoolRuns64K", pad_slab_pool_stats[6]},
        {"SlabPoolFallbacks", pad_slab_pool_stats[7]},
        {"SmmuL2BlocksMapped", pad_smmu_large_stats[0]},
        {"SmmuL2BlocksUnmapped", pad_smmu_large_stats[1]},
        {"SmmuL3Contig64K", pad_smmu_large_stats[2]},
        {"SmmuL2FallbackL3", pad_smmu_large_stats[3]},
    };
    OSSharedPtr<OSDictionary> sample(OSDictionary::withCapacity(sizeof(fields) / sizeof(fields[0])), OSNoRetain);
    if (!sample) return false;
    for (const auto &field : fields) {
        OSSharedPtr<OSNumber> value(OSNumber::withNumber(field.value, 64), OSNoRetain);
        if (!value || !sample->setObject(field.key, value.get())) return false;
    }
    return sample->serialize(serializer);
}

static constexpr unsigned kPadA750GpuSpi = 332;
static bool padA750GraphicsLive;
static unsigned padA750GraphicsReady;
static volatile uint32_t padA750ResetInProgress;
static volatile uint32_t padA750DcvsInGx;
static void padWriteGpuHangTrace(uint32_t completed);
extern "C" volatile uint64_t armcpu_wdt_gpu_reset_cnt __attribute__((weak_import));
static char padA750GraphicsReport[190];
static NativeAdrenoSubmit padA750Submit;
static NativeAdrenoTimer padA750Timer;
#include "PadA750JobPhases.inc"
static OSSharedPtr<IOService> padA750Accelerator;
static NativeAdrenoAbiDeviceInfo padA750GraphicsInfo{
    0x43051401, 3u << 20, 0x1000000, 0x1fffffffff000, GpuClientVaStart,
    (1ull << 39) - GpuClientVaStart, 16, 6, 1, 4, NativeAdrenoDeviceClientIova, 0,
};

static volatile uint32_t padA750GpuIrqFaultStatus;
static volatile uint32_t padA750GpuIrqCpStatus;
static volatile uint32_t padA750GpuIrqCpProtect;
static volatile uint32_t padA750GpuIrqCpHwFault;
static volatile uint32_t padA750GpuIrqRbbmStatus;
static volatile uint32_t padA750GpuIrqEmptyStreak;
static volatile uint32_t padA750GpuIrqStormMasked;

static void padA750GpuInterrupt(void *cookie)
{
    if (__atomic_load_n(&padA750ResetInProgress, __ATOMIC_ACQUIRE)) {
        (void)armcpu_spi_mask(kPadA750GpuSpi, true);
        return;
    }
    const bool ifpc = __atomic_load_n(&padA750IfpcActive, __ATOMIC_ACQUIRE) != 0;
    if (ifpc) {
        // Hold GMU keepalive and wait for AHB fence open (matching Linux a6xx_irq)
        // so GX cannot collapse between SPI assertion and RBBM_INT_0_STATUS/CLEAR.
        padA750KeepaliveSet(true);
        uint32_t fenceCtrl = 1u;
        for (unsigned poll = 0; poll < 500; ++poll) {
            if (!padReadA750GmuCoreReg(REG_GMU_AO_AHB_FENCE_CTRL, fenceCtrl) && !fenceCtrl)
                break;
            IODelay(1);
        }
        if (fenceCtrl) {
            padA750KeepaliveSet(false);
            // GX already collapsed after CP updated the DDR fence page; still kick
            // the completion worker so completed submits are never left pending.
            native_adreno_gpu_interrupt(1u << 20);
            if (__atomic_load_n(&padGpuIdleWaiters, __ATOMIC_ACQUIRE)) {
                __atomic_add_fetch(&padGpuIdleWakeGeneration, 1u, __ATOMIC_RELEASE);
                thread_wakeup(event_t(&padGpuIdleEvent));
            }
            return;
        }
    }
    const auto &io = *static_cast<const ShengGmuIo *>(cookie);
    uint32_t status;
    if (io.read32(io.cookie, ShengGmuGpu, PAD_CP_RBBM_INT_0_STATUS * 4, &status) || status == UINT32_MAX) {
        if (!ifpc) {
            (void)armcpu_spi_mask(kPadA750GpuSpi, true);
        } else {
            if (__atomic_add_fetch(&padA750GpuIrqEmptyStreak, 1u, __ATOMIC_RELAXED) > 10000u) {
                __atomic_store_n(&padA750GpuIrqStormMasked, 1u, __ATOMIC_RELEASE);
                (void)armcpu_spi_mask(kPadA750GpuSpi, true);
            }
            padA750KeepaliveSet(false);
        }
        return;
    }
    status &= PAD_CP_A750_GPU_IRQ_MASK;
    if (!status) {
        if (__atomic_add_fetch(&padA750GpuIrqEmptyStreak, 1u, __ATOMIC_RELAXED) > 10000u) {
            __atomic_store_n(&padA750GpuIrqStormMasked, 1u, __ATOMIC_RELEASE);
            (void)padWriteA750Cp(cookie, PAD_CP_RBBM_INT_0_MASK, 0);
            (void)armcpu_spi_mask(kPadA750GpuSpi, true);
        }
        if (ifpc) padA750KeepaliveSet(false);
        return;
    }
    __atomic_store_n(&padA750GpuIrqEmptyStreak, 0u, __ATOMIC_RELAXED);
    // Fatal error bits (AHB, ATB, GPC, CP_HW_ERROR, GPU_HANG, UCHE_OOB/TRAP, TSB, FUSE)
    // can stay level-asserted until GPU reset; mask them in RBBM_INT_0_MASK immediately
    // so SPI 332 never storms CPU0, and let nativeAdrenoHangcheck recover cleanly.
    static constexpr uint32_t kFatalGpuIrqMask =
        (1u << 1) | (1u << 6) | (1u << 7) | (1u << 9) |
        (1u << 22) | (1u << 23) | (1u << 24) | (1u << 25) | (1u << 28) | (1u << 29);
    if (status & kFatalGpuIrqMask) {
        uint32_t cpSt = 0, cpProt = 0, cpFault = 0, rbbmSt = 0;
        (void)padReadA750Cp(cookie, 0x823u /* CP_INTERRUPT_STATUS */, &cpSt);
        (void)padReadA750Cp(cookie, PAD_CP_CP_PROTECT_STATUS, &cpProt);
        (void)padReadA750Cp(cookie, PAD_CP_CP_HW_FAULT, &cpFault);
        (void)padReadA750Cp(cookie, PAD_CP_RBBM_STATUS, &rbbmSt);
        __atomic_store_n(&padA750GpuIrqFaultStatus, status, __ATOMIC_RELEASE);
        __atomic_store_n(&padA750GpuIrqCpStatus, cpSt, __ATOMIC_RELEASE);
        __atomic_store_n(&padA750GpuIrqCpProtect, cpProt, __ATOMIC_RELEASE);
        __atomic_store_n(&padA750GpuIrqCpHwFault, cpFault, __ATOMIC_RELEASE);
        __atomic_store_n(&padA750GpuIrqRbbmStatus, rbbmSt, __ATOMIC_RELEASE);
        (void)padWriteA750Cp(cookie, PAD_CP_RBBM_INT_0_MASK, PAD_CP_A750_GPU_IRQ_MASK & ~kFatalGpuIrqMask);
    }
    if (padWriteA750Cp(cookie, PAD_CP_RBBM_INT_CLEAR_CMD, status) || io.barrier(io.cookie)) {
        (void)armcpu_spi_mask(kPadA750GpuSpi, true);
        if (ifpc) padA750KeepaliveSet(false);
        return;
    }
    if (ifpc) padA750KeepaliveSet(false);
    native_adreno_gpu_interrupt(status);
    // Normal Metal fence waits have their own completion worker. Only enter
    // the fallback waitq when a ring-clock caller has registered for it.
    if ((status & (1u << 20)) && __atomic_load_n(&padGpuIdleWaiters, __ATOMIC_ACQUIRE)) {
        __atomic_add_fetch(&padGpuIdleWakeGeneration, 1u, __ATOMIC_RELEASE);
        thread_wakeup(event_t(&padGpuIdleEvent));
    }
}

static IOReturn padRestartA750Gpu(void *, NativeAdrenoRing *ring, uint32_t completed)
{
    if (ring != &padA750CpRing || !padA750HfiHealthy() ||
        __atomic_load_n(&padA750SmmuGlobalFault, __ATOMIC_ACQUIRE))
        return kIOReturnNotReady;

    // 1. Persist pre-reset GPU hang diagnostics to UFS sector 254 BEFORE touching
    //    any GX register so root cause survives even if RBBM_SW_RESET wedges the bus.
    padWriteGpuHangTrace(completed);

    // 2. Arm Layer 1 6-second hardware timer watchdog guard and quiesce concurrent
    //    GX MMIO readers (DCVS ALWAYS_COUNT, block counters, and SPI 332 IRQ).
    if (&armcpu_wdt_gpu_reset_cnt) {
        uint64_t nowCnt = 0;
        __asm__ volatile("isb\n\tmrs %0, cntvct_el0" : "=r"(nowCnt));
        __atomic_store_n(&armcpu_wdt_gpu_reset_cnt, nowCnt ? nowCnt : 1ULL, __ATOMIC_RELEASE);
    }
    __atomic_store_n(&padA750ResetInProgress, 1u, __ATOMIC_SEQ_CST);
    (void)armcpu_spi_mask(kPadA750GpuSpi, true);
    for (unsigned wait = 0; wait < 500u && __atomic_load_n(&padA750DcvsInGx, __ATOMIC_ACQUIRE) != 0u; ++wait) {
        IODelay(100);
    }

    auto finishReset = [&](IOReturn rc) {
        if (rc == kIOReturnSuccess) {
            __atomic_store_n(&padA750ResetInProgress, 0u, __ATOMIC_RELEASE);
            (void)armcpu_spi_mask(kPadA750GpuSpi, false);
        } else {
            // Keep SPI 332 masked on failure; Layer 3 watchdog will dump PADBTPAN and reset.
            __atomic_store_n(&padA750ResetInProgress, 0u, __ATOMIC_RELEASE);
        }
        if (&armcpu_wdt_gpu_reset_cnt) {
            __atomic_store_n(&armcpu_wdt_gpu_reset_cnt, 0ULL, __ATOMIC_RELEASE);
        }
        return rc;
    };

    const bool hadIfpc = __atomic_load_n(&padA750IfpcActive, __ATOMIC_ACQUIRE) != 0;
    if (hadIfpc) {
        if (!padA750OobGpuSet())
            return finishReset(kIOReturnNotReady);
        // Permanently hold OOB_GPU after a GX RBBM_SW_RESET: resetting GX/CP out from
        // under GMU while HFI_FEATURE_IFPC is active desynchronizes GMU's IFPC state machine,
        // causing GMU to lock AHB_FENCE_CTRL closed on the next collapse. Keeping OOB_GPU
        // held after crash recovery guarantees safe post-hang operation without wedging GMU.
        __atomic_store_n(&padA750IfpcActive, 0u, __ATOMIC_RELEASE);
    } else if (!padA750GxAwakeRaw()) {
        return finishReset(kIOReturnNotReady);
    }
    auto &io = padA750GmuDevice.io;
    auto *context = NativeAdrenoGpuContextObject();
    uint32_t readback;
    if (!context || padWriteA750Cp(&io, PAD_CP_RBBM_INT_0_MASK, 0) ||
        padWriteA750Cp(&io, PAD_CP_CP_SQE_CNTL, 3) || io.barrier(io.cookie))
        return finishReset(kIOReturnIOError);
    const auto drained = ring->busHalt(true, 100000);
    if (drained)
        return finishReset(drained);
    __atomic_add_fetch(&padBlockEpoch, uint64_t(1), __ATOMIC_ACQ_REL);
    if (padWriteA750Cp(&io, PAD_CP_RBBM_SW_RESET_CMD, 1) ||
        padReadA750Cp(&io, PAD_CP_RBBM_SW_RESET_CMD, &readback))
        return finishReset(kIOReturnIOError);
    IODelay(100);
    if (padWriteA750Cp(&io, PAD_CP_RBBM_SW_RESET_CMD, 0) ||
        padReadA750Cp(&io, PAD_CP_RBBM_SW_RESET_CMD, &readback))
        return finishReset(kIOReturnIOError);
    IODelay(10);
    if (!padA750GxAwakeRaw())
        return finishReset(kIOReturnNotReady);
    if (context->writeTtbr0(context->vm()->ttbr0()))
        return finishReset(kIOReturnIOError);
    __atomic_store_n(&padA750GpuContextFault, 0, __ATOMIC_RELEASE);
    PadA750CpObservation cp{};
    if (const auto started = padInitializeA750Cp(cp, true, completed))
        return finishReset(started);

    // The already authenticated ZAP remains loaded outside the GX reset.
    uint32_t mode[2]{};
    if (AdrenoPM4Type7(0x66, 1, mode) != AdrenoPM4Success || ring->submitUnfenced(mode, 2) ||
        ring->idle(&padA750RingClock, 20000) ||
        padWriteA750Cp(&io, PAD_CP_RBBM_INT_CLEAR_CMD, PAD_CP_A750_GPU_IRQ_MASK) ||
        padWriteA750Cp(&io, PAD_CP_RBBM_INT_0_MASK, PAD_CP_A750_GPU_IRQ_MASK) || io.barrier(io.cookie))
        return finishReset(kIOReturnIOError);
    return finishReset(kIOReturnSuccess);
}

#include "PadA750Coherence.inc"

static IOReturn padPublishA750Graphics(unsigned &stage, uint32_t &irq)
{
    auto *vm = NativeAdrenoGpuContextVm();
    auto *platform = IOService::getPlatform();
    auto &io = padA750GmuDevice.io;
    if (!vm || !platform || !padA750HfiHealthy() || padA750CpRing.idle(&padA750RingClock, 20000))
        return kIOReturnNotReady;
    stage = 1;
    if (const auto status = OSKextLoadKextWithIdentifier("com.apple.iokit.IOGPUFamily"))
        return status;
    OSSharedPtr<const OSSymbol> name(OSSymbol::withCString("IOAcceleratorES"), OSNoRetain);
    const auto *base = name ? OSMetaClass::getMetaClassWithName(name.get()) : nullptr;
    if (!base || base->getClassSize() != sizeof(IOService))
        return kIOReturnNotFound;
    stage = 2;
    auto *registration = OSMetaClass::preModLoad(g_kernel_kmod_info.name);
    if (!registration)
        return kIOReturnNoResources;
    zorn_gpu27_accelerator_init(base);
    if (const auto status = OSMetaClass::postModLoad(registration))
        return status;
    if (native_adreno_accelerator_instance_size() != 136)
        return kIOReturnUnsupported;
    OSSharedPtr<IOService> accelerator(native_adreno_accelerator_allocate(), OSNoRetain);
    if (!accelerator || !accelerator->init() ||
        !accelerator->setProperty("MetalPluginName", "NativeAdrenoMetal") ||
        !accelerator->setProperty("MetalPluginClassName", "NativeAdrenoMetalDevice") ||
        !accelerator->setProperty("IOGLBundleName", "AppleMetalOpenGLRenderer") ||
        !accelerator->setProperty("IOGLESBundleName", "AppleMetalGLRenderer") ||
        !accelerator->setProperty("IOMatchCategory", "IOAccelerator") ||
        !accelerator->setProperty("model", "Qualcomm Adreno 750") ||
        !accelerator->setProperty("NativeSandboxGrantProcess",
            "backboardd,SpringBoard,WindowServer,PosterBoard,chronod,Preferences,"
            "MobileSafari,com.apple.WebKit,InputUI,kbd,CollectionsPoste,Photos,Camera,"
            "Setup,iconservicesagen,Spotlight,MobileNotes,MobileSMS,Files,MobileCal,MobilePhone,adrenoprobed") ||
        !accelerator->setProperty("gpu-core-count", 6u, 32u))
        return kIOReturnNoResources;

    if (auto *timing = OSSerializer::forTarget(nullptr, padSerializeGpuTiming)) {
        accelerator->setProperty("CaihongGpuTiming", timing);
        timing->release();
    }
    if (auto *timing = OSSerializer::forTarget(nullptr, padSerializeFenceTiming)) {
        accelerator->setProperty("CaihongFenceTiming", timing);
        timing->release();
    }
    if (!padPhaseLock) padPhaseLock = IOLockAlloc();
    if (padPhaseLock) {
        if (auto *blocks = OSSerializer::forTarget(nullptr, padSerializeBlockCycles)) {
            accelerator->setProperty("CaihongGpuBlockCycles", blocks);
            blocks->release();
        }
        if (auto *phases = OSSerializer::forTarget(nullptr, padSerializeJobPhases)) {
            accelerator->setProperty("CaihongGpuJobPhases", phases);
            phases->release();
        }
    }
    if (auto *governor = OSSerializer::forTarget(nullptr, padSerializeGovernor)) {
        accelerator->setProperty("CaihongGpuGovernor", governor);
        governor->release();
    }
    if (auto *maint = OSSerializer::forTarget(nullptr, padSerializeCacheMaint)) {
        accelerator->setProperty("CaihongCacheMaint", maint);
        maint->release();
    }
    if (auto *mem = OSSerializer::forTarget(nullptr, padSerializeGpuMemory)) {
        accelerator->setProperty("CaihongGpuMemory", mem);
        mem->release();
    }

    if (!padA750KeepaliveLock) padA750KeepaliveLock = IOSimpleLockAlloc();
    stage = 3;
    if (const auto status = padA750Submit.attach(vm, &padA750CpRing))
        return status;
    // Read always-on GPU counter from CX-domain GMU_ALWAYS_ON_COUNTER (0x1f888/0x1f889)
    // so timestamp queries remain safe when GX is power-collapsed by IFPC.
    const NativeAdrenoTimeIo timerIo{nullptr, padReadA750GmuTimer};
    const IOReturn timing = padA750Timer.attach(&timerIo, NativeAdrenoTimeGmu);
#if defined(XNU_PAD_A750_CP_TIMESTAMPS)
    // The sheng ring stores 64 timestamp pairs starting at offset 512 in
    // its fence page. This board reserves a separate 4 KiB GPU extent.
    static_assert(padA750GpuExtents[2].bytes >= 512 + 64 * 16);
    if (!timing) {
        padA750CpRing.setTimeline(true);
        IOLog("OPD2404 A750: CP submission timestamps enabled\n");
    }
#endif
    native_adreno_wc_enabled = 0;
    if (const auto cacheStatus = padSelectGpuCoherence(vm)) return cacheStatus;
    // Turnip selects its host-cached memory type from DeviceInfo, separately
    // from the CPU mapping choice in Params. Only publish it after the live
    // GPU saw dirty CPU stores and the CPU saw the fenced GPU stores.
    if (__atomic_load_n(&padCoherenceStage, __ATOMIC_ACQUIRE) == 3 &&
        native_adreno_owned_coherent && native_adreno_io_coherent) {
        padA750GraphicsInfo.flags |= NativeAdrenoDeviceCachedCoherent;
        padInitA750SlabPool();
    }
    native_gpu_dcvs[1] = 1;      // Lowest original GX point acknowledged during HFI.
    auto status = armcpu_spi_attach(kPadA750GpuSpi, false, padA750GpuInterrupt, &io, &irq, nullptr);
    if (status || (irq & 7) != 3)
        return status ? status : kIOReturnNotReady;
    if (!accelerator->attach(platform))
        return kIOReturnNotAttached;
    stage = 4;
    native_adreno_set_restart(padRestartA750Gpu, nullptr);
    // Share the actual SCM result with the upstream per-process VM selector.
    // Its in-ring path verifies a switch by reading the context bank's TTBR0
    // before clients can open, and can fall back to the idle CPU switch.
    native_adreno_cp_aperture[0] = padA750CpScmApertureSupported;
    native_adreno_cp_aperture[1] = padA750CpScmApertureSupported ?
        static_cast<uint32_t>(padA750CpScmAperture) : UINT32_MAX;
    opd2404_prepare_read_worker();
    status = native_adreno_publish(vm, &padA750Submit, &padA750CpRing, &padA750RingClock,
        timing ? nullptr : &padA750Timer, &padA750GraphicsInfo, 39, 36);
    if (status) {
        accelerator->detach(platform);
        return status;
    }
    padA750GraphicsLive = true;
    if (padWriteA750Cp(&io, PAD_CP_RBBM_INT_CLEAR_CMD, PAD_CP_A750_GPU_IRQ_MASK) ||
        padWriteA750Cp(&io, PAD_CP_RBBM_INT_0_MASK, PAD_CP_A750_GPU_IRQ_MASK) || io.barrier(io.cookie)) {
        accelerator->detach(platform);
        return kIOReturnIOError;
    }
    accelerator->registerService();
    padA750Accelerator = accelerator;
    __atomic_store_n(&padGpuIrqReady, 1u, __ATOMIC_RELEASE);
    stage = 5;
    return kIOReturnSuccess;
}

static void padStartA750Graphics()
{
    unsigned stage = 0;
    uint32_t irq = 0;
    const auto status = padPublishA750Graphics(stage, irq);
    snprintf(padA750GraphicsReport, sizeof(padA750GraphicsReport),
        "OPD2404 A750 graphics: result=%08x stage=%u irq=%08x gx_held=%u\n",
        static_cast<unsigned>(status), stage, irq, padA750GraphicsLive);
    __atomic_store_n(&padA750GraphicsReady, 1, __ATOMIC_RELEASE);
}
#endif
