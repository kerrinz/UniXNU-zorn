// SPDX-License-Identifier: BSD-2-Clause-Patent
#if defined(XNU_PAD_A750_GMU_FIRMWARE)
#include "NativeAdrenoMemory.h"
#include "PadA750NativePage.h"

static NativeAdrenoMemory padA750Bo;
static unsigned padA750BoReady;
static char padA750BoReport[280];

struct PadA750BoObservation {
    unsigned phase;
    ArmSmmu4KStatus map, unmap;
    uint32_t issued, completed, word;
    uint64_t physical;
    size_t gpuBytes, backingBytes;
};

static IOReturn padRunA750Bo(PadA750BoObservation &seen)
{
    constexpr uint64_t address = 0x100000000ull; // First A7xx client GPU VA
    constexpr uint32_t value = 0x50414475;
    constexpr auto bytes = kPadA750GpuPage;
    if (padA750CpRing.idle(&padA750RingClock, 20000))
        return kIOReturnNotReady;
    seen.phase = 1;
    const auto ready = padA750Bo.allocateSystem(bytes, 36, bytes, false);
    if (ready)
        return ready;
    const auto *span = padA750Bo.spans();
    auto *descriptor = padA750Bo.descriptor();
    if (!descriptor || padA750Bo.spanCount() != 1 || span->offset || span->bytes != bytes ||
        (span->physical & kPadGpuCpuPageMask) || descriptor->getLength() != kPadGpuCpuPageBytes)
        return kIOReturnUnsupported;
    seen.physical = span->physical;
    seen.gpuBytes = padA750Bo.bytes();
    seen.backingBytes = descriptor->getLength();
    if (padA750Bo.publishForDevice(0, bytes, true) || padA750Bo.holdForDevice())
        return kIOReturnIOError;

    seen.phase = 2;
    ArmSmmu4KRange before[kPadA750GpuRangeCapacity + 1];
    memcpy(before, padA750GpuRanges, padA750GpuRangeCount * sizeof(before[0]));
    const ArmSmmu4KRange change{address, span->physical, bytes, ArmSmmu4KRead | ArmSmmu4KWrite, 0, 2};
    const auto &visibility = padA750GpuTables.visibility;
    ArmSmmu4KLiveRegion region{&padA750GpuArena, &padA750GpuTableState, before, padA750GpuRangeCount};
    ArmSmmu4KLiveResult update{};
    seen.map = ArmSmmu4KLiveUpdateContextBatch(&padA750GmuSmmuIo, 0, &padA750GpuContextConfig, &region,
        nullptr, 0, &visibility, &change, 1, 1, 1000, &update);
    if (seen.map != ArmSmmu4KSuccess)
        return kIOReturnIOError;
    seen.phase = 3;
    uint32_t words[] = {0, static_cast<uint32_t>(address), static_cast<uint32_t>(address >> 32), value};
    if (AdrenoPM4Type7(0x3d, 3, words) != AdrenoPM4Success ||
        padA750CpRing.submit(words, sizeof(words) / sizeof(words[0]), &seen.issued))
        return kIOReturnIOError;
    if (padA750CpRing.wait(seen.issued, &padA750RingClock, 20000, &seen.completed) != NativeAdrenoRingFenceComplete)
        return kIOReturnTimeout;
    if (padA750CpRing.idle(&padA750RingClock, 20000) || padA750Bo.acquireDeviceWrites(0, bytes) ||
        descriptor->readBytes(0, &seen.word, sizeof(seen.word)) != sizeof(seen.word))
        return kIOReturnIOError;

    seen.phase = 4;
    before[region.count++] = change;
    seen.unmap = ArmSmmu4KLiveUpdateContextBatch(&padA750GmuSmmuIo, 0, &padA750GpuContextConfig, &region,
        nullptr, 0, &visibility, &change, 1, 0, 1000, &update);
    if (seen.unmap != ArmSmmu4KSuccess || padA750Bo.retireAfterQuiescence() || padA750Bo.release())
        return kIOReturnIOError;
    seen.phase = 5;
    return seen.word == value ? kIOReturnSuccess : kIOReturnIOError;
}

static void padStartA750Bo()
{
    PadA750BoObservation seen{};
    const auto status = padRunA750Bo(seen);
    if (status && seen.phase == 1 && !padA750Bo.deviceReferences())
        (void)padA750Bo.release();
    snprintf(padA750BoReport, sizeof(padA750BoReport),
        "OPD2404 A750 BO: result=%08x phase=%u map=%u unmap=%u gpu=%zu cpu=%zu physical=%llx "
        "fence=%u:%u word=%08x fsr=%08x\n", static_cast<unsigned>(status), seen.phase, seen.map, seen.unmap,
        seen.gpuBytes, seen.backingBytes, static_cast<unsigned long long>(seen.physical), seen.issued, seen.completed,
        seen.word, __atomic_load_n(&padA750GpuContextFault, __ATOMIC_ACQUIRE));
    __atomic_store_n(&padA750BoReady, 1, __ATOMIC_RELEASE);
}
#endif
