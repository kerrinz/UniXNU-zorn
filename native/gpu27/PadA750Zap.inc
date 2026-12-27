// SPDX-License-Identifier: BSD-2-Clause-Patent
#if defined(XNU_PAD_A750_GMU_FIRMWARE)
#include "AdrenoPM4.h"
#include "PadA750ZapSource.h"

extern "C" const uint8_t pad_a750_zap_image[];
extern "C" const uint64_t pad_a750_zap_image_size;

static PadA750GmuBuffer padA750ZapMetadata;
static char padA750ZapReport[310];
static unsigned padA750ZapReady;
static void padStartA750Bo();
#if defined(XNU_PAD_A750_CLIENT_VM)
static void padStartA750ClientVm();
#endif

#if defined(XNU_PAD_A750_GRAPHICS)
#include <kern/sched_prim.h>
#include <kern/thread.h>
extern "C" int get_preemption_level(void);
static uint32_t padGpuIrqReady, padGpuIdleEvent, padGpuIdleSleeps, padGpuIdleTimeouts;
static uint32_t padGpuIdleWaiters, padGpuIdleWakeGeneration;
#endif

static const NativeAdrenoRingClock padA750RingClock{nullptr, [](void *) {
    uint64_t ns;
    absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
    return ns / 1000;
}, [](void *) {
#if defined(XNU_PAD_A750_GRAPHICS)
    if (__atomic_load_n(&padGpuIrqReady, __ATOMIC_ACQUIRE) &&
        ml_get_interrupts_enabled() && !ml_at_interrupt_context() && get_preemption_level() == 0) {
        // The waiter may own the GPU submission lock. Register without it and
        // detect an interrupt between registration and joining the XNU waitq.
        const uint32_t generation = __atomic_load_n(&padGpuIdleWakeGeneration, __ATOMIC_ACQUIRE);
        __atomic_add_fetch(&padGpuIdleWaiters, 1u, __ATOMIC_ACQ_REL);
        if (assert_wait_timeout(event_t(&padGpuIdleEvent), THREAD_UNINT, 1000, NSEC_PER_USEC) == THREAD_WAITING) {
            if (__atomic_load_n(&padGpuIdleWakeGeneration, __ATOMIC_ACQUIRE) != generation) {
                clear_wait(current_thread(), THREAD_AWAKENED);
            } else {
                const auto result = thread_block(THREAD_CONTINUE_NULL);
                __atomic_add_fetch(&padGpuIdleSleeps, 1u, __ATOMIC_RELAXED);
                if (result == THREAD_TIMED_OUT) __atomic_add_fetch(&padGpuIdleTimeouts, 1u, __ATOMIC_RELAXED);
            }
        }
        __atomic_sub_fetch(&padGpuIdleWaiters, 1u, __ATOMIC_ACQ_REL);
        return 0;
    }
#endif
    IODelay(100);
    return 0;
}};

static PadA750ScmResult padA750GpuPasCall(uint32_t command, uint32_t arguments, uint64_t address, uint64_t bytes)
{
    constexpr uint64_t kPasService = 0x42000200; // Standard SMC64, SIP, PIL
    constexpr uint64_t kGpuPasId = 13; // Original KGSL GPU PAS
    return padA750ScmCall(kPasService | command, arguments, kGpuPasId, address, bytes);
}

struct PadA750ZapObservation {
    unsigned phase;
    PadA750ScmResult metadata, memory, authentication;
    uint32_t issued, completed;
};

static IOReturn padLoadA750Zap(PadA750ZapObservation &seen)
{
    if (__atomic_load_n(&padA750SmmuGlobalFault, __ATOMIC_ACQUIRE) ||
        __atomic_load_n(&padA750GpuContextFault, __ATOMIC_ACQUIRE) || pad_a750_zap_image_size != PAD_ZAP_IMAGE_BYTES)
        return kIOReturnNotReady;
    uint8_t digest[sizeof(pad_a750_zap_sha256)];
    NativeAdrenoSha256::hash(pad_a750_zap_image, pad_a750_zap_image_size, digest);
    if (memcmp(digest, pad_a750_zap_sha256, sizeof(digest)))
        return kIOReturnBadArgument;
    seen.phase = 1;
    const IOReturn allocated = padAllocateA750GmuBuffer(padA750ZapMetadata, PAD_ZAP_METADATA_BYTES, true, false);
    if (allocated)
        return allocated;
    auto *metadata = static_cast<uint8_t *>(padA750ZapMetadata.cpu);
    memcpy(metadata, pad_a750_zap_image, PAD_ZAP_ELF_HEADER_BYTES);
    memcpy(metadata + PAD_ZAP_ELF_HEADER_BYTES, pad_a750_zap_image + PAD_ZAP_HASH_OFFSET, PAD_ZAP_HASH_BYTES);
    CleanPoC_DcacheRegion_Force(reinterpret_cast<vm_offset_t>(metadata), kPadA750CpuPage);

    seen.phase = 2;
    seen.metadata = padA750GpuPasCall(1, 2 | (2u << 6), padA750ZapMetadata.physical, 0);
    if (seen.metadata.transport || seen.metadata.result)
        return kIOReturnIOError;
    seen.phase = 3;
    seen.memory = padA750GpuPasCall(2, 3, PAD_ZAP_PHYSICAL_BASE, PAD_ZAP_RELOCATED_BYTES);
    if (seen.memory.transport || seen.memory.result)
        return kIOReturnIOError;

    seen.phase = 4;
    {
        // The other half of the containing 16 KiB CPU page belongs to IPA.
        // The returned view starts at the unaligned stock ZAP reservation.
        OSSharedPtr<IOMemoryDescriptor> memory(
            IOMemoryDescriptor::withPhysicalAddress(PAD_ZAP_PHYSICAL_BASE, PAD_ZAP_PHYSICAL_BYTES,
                kIODirectionInOut), OSNoRetain);
        OSSharedPtr<IOMemoryMap> mapping(memory ? memory->map(kIOMapWriteCombineCache) : nullptr, OSNoRetain);
        if (!mapping || mapping->getLength() != PAD_ZAP_PHYSICAL_BYTES ||
            (mapping->getVirtualAddress() & (kPadA750CpuPage - 1)) != (PAD_ZAP_PHYSICAL_BASE & (kPadA750CpuPage - 1)))
            return kIOReturnNoResources;
        const auto *source = pad_a750_zap_image + PAD_ZAP_LOAD_OFFSET;
        auto *region = reinterpret_cast<volatile uint8_t *>(mapping->getVirtualAddress());
        for (size_t offset = 0; offset < PAD_ZAP_LOAD_FILE_BYTES; ++offset)
            region[offset] = source[offset];
        for (size_t offset = PAD_ZAP_LOAD_FILE_BYTES; offset < PAD_ZAP_LOAD_MEMORY_BYTES; ++offset)
            region[offset] = 0;
        __asm__ volatile("dsb sy" ::: "memory");
        for (size_t offset = 0; offset < PAD_ZAP_LOAD_FILE_BYTES; ++offset) {
            if (region[offset] != source[offset])
                return kIOReturnIOError;
        }
    }
    seen.phase = 5;
    seen.authentication = padA750GpuPasCall(5, 1, 0, 0);
    if (seen.authentication.transport || seen.authentication.result)
        return kIOReturnIOError;

    seen.phase = 6;
    uint32_t mode[2]{}; // CP_SET_SECURE_MODE follows successful stock PAS authentication.
    uint32_t nop[2]{};
    if (AdrenoPM4Type7(0x66, 1, mode) != AdrenoPM4Success ||
        AdrenoPM4Type7(0x10, 1, nop) != AdrenoPM4Success ||
        padA750CpRing.submitUnfenced(mode, sizeof(mode) / sizeof(mode[0])) ||
        padA750CpRing.submit(nop, sizeof(nop) / sizeof(nop[0]), &seen.issued))
        return kIOReturnIOError;
    if (padA750CpRing.wait(seen.issued, &padA750RingClock, 20000, &seen.completed) != NativeAdrenoRingFenceComplete)
        return kIOReturnTimeout;
    seen.phase = 7;
    return kIOReturnSuccess;
}

static void padStartA750Zap()
{
    PadA750ZapObservation seen{};
    const auto status = padLoadA750Zap(seen);
    snprintf(padA750ZapReport, sizeof(padA750ZapReport),
        "OPD2404 A750 ZAP: result=%08x phase=%u meta=%lld:%llx memory=%lld:%llx auth=%lld:%llx "
        "fence=%u:%u fsr=%08x\n",
        static_cast<unsigned>(status), seen.phase,
        static_cast<long long>(seen.metadata.transport), static_cast<unsigned long long>(seen.metadata.result),
        static_cast<long long>(seen.memory.transport), static_cast<unsigned long long>(seen.memory.result),
        static_cast<long long>(seen.authentication.transport), static_cast<unsigned long long>(seen.authentication.result),
        seen.issued, seen.completed, __atomic_load_n(&padA750GpuContextFault, __ATOMIC_ACQUIRE));
    __atomic_store_n(&padA750ZapReady, 1, __ATOMIC_RELEASE);
    unsigned commissionBo = 0;
    if (!status && PE_parse_boot_argn("gpu-power", &commissionBo, sizeof(commissionBo)) && commissionBo >= 9)
        padStartA750Bo();
#if defined(XNU_PAD_A750_CLIENT_VM)
    unsigned clientVm = 0;
    if (!status && PE_parse_boot_argn("gpu-power", &clientVm, sizeof(clientVm)) && clientVm >= 9)
        padStartA750ClientVm();
#endif
}
#endif
