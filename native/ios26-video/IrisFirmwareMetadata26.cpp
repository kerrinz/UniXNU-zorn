// SPDX-License-Identifier: BSD-2-Clause-Patent
// Metadata assembly follows UniXNU-houji authenticateHeader; allocation,
// whole-CPU-page cache maintenance and lifecycle use its actual 16K backend.
#include "IrisFirmwareMetadata26.h"

IOReturn IrisPrepareFirmwareMetadata26(const IrisFirmwareImage &image,
    NativeAdrenoMemory &memory, unsigned physical_bits, uint64_t &physical)
{
    physical = 0;
    if (memory.backed() || memory.quarantined() || memory.deviceReferences())
        return kIOReturnBusy;
    if (!image.ready || !image.metadata_bytes || image.metadata_bytes > image.file_bytes)
        return kIOReturnBadArgument;
    NativeAdrenoCpuState cpu{};
    IOReturn status = NativeAdrenoQueryCpuPages(&cpu);
    if (status) return status;
    if (cpu.kernel_page_bytes != 16384 || cpu.kernel_map_page_bytes != 16384 || cpu.cpu_page_shift != 14)
        return kIOReturnUnsupported;
    const size_t budget = NativeAdrenoMemory::backingBudget(image.metadata_bytes);
    if (!budget || budget < image.metadata_bytes || (budget & 16383))
        return kIOReturnBadArgument;
    /* No GPU BO pool: authentication owns independent, contiguous CPU pages. */
    status = memory.allocate(budget, physical_bits, true, budget, false);
    if (status) return status;
    const NativeAdrenoPhysicalSpan *spans = memory.ownedSpans();
    if (memory.cpuPageBytes() != 16384 || memory.ownedBytes() != budget ||
        memory.ownedSpanCount() != 1 || !spans || spans[0].offset ||
        spans[0].bytes != budget || !spans[0].physical || (spans[0].physical & 16383) ||
        !memory.mapping()) return kIOReturnUnsupported;
    if (iris_firmware_metadata(&image, memory.mapping(), budget)) return kIOReturnBadArgument;
    /* The allocator zeroed the entire backing, including metadata padding. */
    /* MiCode mdt_loader requires non-cacheable PAS metadata: secure world can
     * protect these pages during INIT_IMAGE. A clean cached alias alone is
     * insufficient. The existing backend converts all aliases of owned pages
     * and quarantines a failed/uncertain conversion. No GPU pool is involved. */
    status = memory.makeWriteCombined();
    if (status) return status;
    status = memory.publishForDevice(0, budget, false);
    if (status) return status;
    status = memory.holdForDevice();
    if (status) return status;
    physical = spans[0].physical;
    return kIOReturnSuccess;
}
