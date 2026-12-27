// SPDX-License-Identifier: BSD-2-Clause-Patent
#if defined(XNU_PAD_A750_CLIENT_VM)
#include "NativeAdrenoGpuContext.h"

static unsigned padA750ClientVmReady;
static char padA750ClientVmReport[290];
static uint32_t padA750GpuActlrBefore, padA750GpuActlr, padA750GpuMair0;
static NativeAdrenoProcessVm *padA750CommissionClient;
static NativeAdrenoMemory padA750ClientBo;
#if defined(XNU_PAD_A750_GRAPHICS)
static void padStartA750Graphics();
#endif

static IOReturn padPrepareA750ClientVm(PadA750GpuDmaObservation &seen)
{
    const uintptr_t base = padA750GmuDmaMap->getVirtualAddress();
    const auto faultIrq = armcpu_spi_attach(kPadA750GpuContextSpi, false, [](void *opaque) {
        padA750SmmuFault(reinterpret_cast<uintptr_t>(opaque), kPadA750GpuSctlr + 0x58, 0xc00001fe,
            &padA750GpuContextFault, kPadA750GpuContextSpi);
    }, reinterpret_cast<void *>(base), &seen.irq, nullptr);
    if (faultIrq || (seen.irq & 7) != 3)
        return faultIrq ? faultIrq : kIOReturnNotReady;

    seen.phase = 3;
    // Program Qualcomm QSMMU-500 stock ACTLR=0x32b (CPRE + CMTLB + deep hardware TLB prefetcher)
    // on disabled GPU Context Bank 0 before NativeAdrenoGpuContextBringup runs TLB sync and enables
    // SCTLR.M (matching PadA750GpuDma.inc, PadA750GmuDma.inc, and stock sm8650.dtsi qcom,actlr).
    constexpr uint32_t kGpuActlr = 0x32bu;
    const uint32_t actlrBefore = read32(base, kPadA750GpuSctlr + 4);
    __atomic_store_n(&padA750GpuActlrBefore, actlrBefore, __ATOMIC_RELEASE);
    write32(base, kPadA750GpuSctlr + 4, kGpuActlr);
    __asm__ volatile("dsb sy" ::: "memory");
    NativeAdrenoGmuContextReport report{};
    const auto status = NativeAdrenoGpuContextBringup(reinterpret_cast<volatile uint8_t *>(base),
        padA750GmuDmaMap->getLength(), 0, 2, 0, 0, 1, 1, nullptr, &report);
    seen.program.phase = report.program_phase;
    seen.program.writes = report.program_writes;
    seen.program.readback = report.image;
    seen.streams.phase = report.route_phase;
    seen.streams.writes = report.route_writes;
    seen.streams.streams_verified = report.routes_verified;
    seen.actlr = read32(base, kPadA750GpuSctlr + 4);
    if (!status && seen.actlr != kGpuActlr) {
        write32(base, kPadA750GpuSctlr + 4, kGpuActlr);
        __asm__ volatile("dsb sy" ::: "memory");
        write32(base, kPadA750GpuSctlr + 0x618, 0u); // CB_TLBIALL
        write32(base, kPadA750GpuSctlr + 0x7f0, UINT32_MAX); // CB_TLBSYNC
        __asm__ volatile("dsb sy" ::: "memory");
        for (unsigned i = 0; i < 1000 && (read32(base, kPadA750GpuSctlr + 0x7f4) & 1u); ++i)
            IODelay(1);
        seen.actlr = read32(base, kPadA750GpuSctlr + 4);
    }
    __atomic_store_n(&padA750GpuActlr, seen.actlr, __ATOMIC_RELEASE);
    __atomic_store_n(&padA750GpuMair0, read32(base, kPadA750GpuSctlr + 0x38), __ATOMIC_RELEASE);
    if (status)
        return status;
    auto *context = NativeAdrenoGpuContextObject();
    if (!context || context->inputBits() != 39 || report.output_bits != 36)
        return kIOReturnUnsupported;

    for (unsigned index = 0; index < sizeof(padA750GpuExtents) / sizeof(padA750GpuExtents[0]); ++index) {
        const auto &buffer = context->buffer(index);
        if (!buffer.mapping() || buffer.bytes() != padA750GpuExtents[index].bytes)
            return kIOReturnUnsupported;
        padA750GpuBuffers[index].cpu = buffer.mapping();
        ++seen.allocation;
        seen.nativeLeaves += buffer.bytes() / kPadA750GpuPage;
    }
    // Load the checked original SQE image into the mapped kernel BO.
    auto *sqe = padA750GpuBuffers[0].cpu;
    memcpy(sqe, pad_a750_sqe_image + sizeof(uint32_t), kPadA750SqePayloadBytes);
    CleanPoC_DcacheRegion_Force(reinterpret_cast<vm_offset_t>(sqe), padA750CpuCapacity(kPadA750SqeMapBytes));
    seen.phase = 4;
    return kIOReturnSuccess;
}

struct PadA750ClientVmObservation {
    unsigned phase;
    uint32_t submitted, completed, word;
    uint64_t kernelTtbr0, clientTtbr0, restoredTtbr0;
};

static IOReturn padVerifyA750ClientVm(PadA750ClientVmObservation &seen)
{
    constexpr uint64_t address = GpuClientVaStart;
    constexpr uint32_t value = 0x50414476;
    auto *context = NativeAdrenoGpuContextObject();
    if (!context || padA750CpRing.idle(&padA750RingClock, 20000))
        return kIOReturnNotReady;
    seen.phase = 1;
    if (context->enableSwitching() || context->readTtbr0(&seen.kernelTtbr0))
        return kIOReturnIOError;
    const auto opened = context->createVm(&padA750CommissionClient);
    if (opened)
        return opened;
    seen.phase = 2;
    auto *vm = padA750CommissionClient->vm();
    if (!vm || vm->ttbr0() == seen.kernelTtbr0)
        return kIOReturnIOError;
    const auto allocated = padA750ClientBo.allocateSystem(kPadA750GpuPage, 36, kPadA750GpuPage, false);
    if (allocated)
        return allocated;
    uint64_t handle = 0;
    const auto mapped = vm->map(&padA750ClientBo, 0, address, ArmSmmu4KRead | ArmSmmu4KWrite, 0, 2, &handle);
    if (mapped)
        return mapped;

    seen.phase = 3;
    if (context->writeTtbr0(vm->ttbr0()) || context->readTtbr0(&seen.clientTtbr0) || seen.clientTtbr0 != vm->ttbr0())
        return kIOReturnIOError;
    uint32_t words[] = {0, static_cast<uint32_t>(address), static_cast<uint32_t>(address >> 32), value};
    if (AdrenoPM4Type7(0x3d, 3, words) != AdrenoPM4Success ||
        padA750CpRing.submit(words, sizeof(words) / sizeof(words[0]), &seen.submitted))
        return kIOReturnIOError;
    if (padA750CpRing.wait(seen.submitted, &padA750RingClock, 20000, &seen.completed) != NativeAdrenoRingFenceComplete)
        return kIOReturnTimeout;

    seen.phase = 4;
    if (padA750CpRing.idle(&padA750RingClock, 20000) || context->writeTtbr0(seen.kernelTtbr0) ||
        context->readTtbr0(&seen.restoredTtbr0) || seen.restoredTtbr0 != seen.kernelTtbr0)
        return kIOReturnIOError;
    const auto removed = vm->unmap(handle);
    if (removed)
        return removed;
    auto *memory = padA750ClientBo.descriptor();
    if (!memory || memory->readBytes(0, &seen.word, sizeof(seen.word)) != sizeof(seen.word) ||
        padA750ClientBo.release() || context->destroyVm(padA750CommissionClient))
        return kIOReturnIOError;
    padA750CommissionClient = nullptr;
    seen.phase = 5;
    return seen.word == value ? kIOReturnSuccess : kIOReturnIOError;
}

static void padStartA750ClientVm()
{
    PadA750ClientVmObservation seen{};
    const auto status = padVerifyA750ClientVm(seen);
    snprintf(padA750ClientVmReport, sizeof(padA750ClientVmReport),
        "OPD2404 A750 client-VM: result=%08x phase=%u ttbr0=%llx,%llx,%llx fence=%u:%u word=%08x fsr=%08x\n",
        static_cast<unsigned>(status), seen.phase, static_cast<unsigned long long>(seen.kernelTtbr0),
        static_cast<unsigned long long>(seen.clientTtbr0), static_cast<unsigned long long>(seen.restoredTtbr0),
        seen.submitted, seen.completed, seen.word, __atomic_load_n(&padA750GpuContextFault, __ATOMIC_ACQUIRE));
    __atomic_store_n(&padA750ClientVmReady, 1, __ATOMIC_RELEASE);
#if defined(XNU_PAD_A750_GRAPHICS)
    unsigned publish = 0;
    if (!status && PE_parse_boot_argn("gpu-metal", &publish, sizeof(publish)) && publish == 1)
        padStartA750Graphics();
#endif
}
#endif
