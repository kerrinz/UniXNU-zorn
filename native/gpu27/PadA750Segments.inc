// SPDX-License-Identifier: MIT
// A wired descriptor returns the extent of each physical run. Ask once per
// run, including for an imported task range starting inside a native page.
static IOReturn padCollectGpuRuns(IOMemoryDescriptor *descriptor, size_t bytes, uint64_t limit,
    bool imported, bool contiguous, NativeAdrenoPhysicalSpan *&spans, size_t &count, size_t &capacity)
{
    for (unsigned pass = 0; pass < 2; ++pass) {
        uint64_t previousEnd = 0;
        size_t runs = 0;
        for (size_t offset = 0; offset < bytes;) {
            IOByteCount available = 0;
            const uint64_t physical = descriptor->getPhysicalSegment(offset, &available, kIOMemoryMapperNone);
            size_t length = available < bytes - offset ? available : bytes - offset;
            length &= ~size_t(4095);
            const bool invalid = !physical || (physical & 4095) || !length || physical >= limit ||
                length > limit - physical;
            const bool overlapsPool = imported && !invalid && NativeAdrenoPoolContains(physical, length);
            if (invalid || overlapsPool) {
                if (imported) {
                    native_adreno_import_stage = 18;
                    native_adreno_import_fail_pa = physical;
                    native_adreno_import_fail_offset = offset;
                }
                return overlapsPool ? kIOReturnNotPermitted : kIOReturnUnsupported;
            }
            if (!imported && ((physical & kPadGpuCpuPageMask) || available < kPadGpuCpuPageBytes ||
                (length != bytes - offset && (length & kPadGpuCpuPageMask)))) return kIOReturnUnsupported;
            if (runs && physical == previousEnd) {
                if (pass) spans[runs - 1].bytes += length;
            } else {
                if (contiguous && runs) return kIOReturnUnsupported;
                if (pass) {
                    if (runs >= capacity) return kIOReturnIOError;
                    spans[runs] = {offset, physical, length};
                }
                ++runs;
            }
            previousEnd = physical + length;
            offset += length;
        }
        if (!pass) {
            capacity = runs;
            spans = IONewData(NativeAdrenoPhysicalSpan, capacity);
            if (!spans) return kIOReturnNoMemory;
        } else {
            if (runs != capacity) return kIOReturnIOError;
            count = runs;
        }
    }
    return kIOReturnSuccess;
}
