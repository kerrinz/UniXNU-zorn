// SPDX-License-Identifier: BSD-2-Clause-Patent
// Fault injection at the native allocation/cache boundary, using the exact
// iOS26 class declaration. Host-only member implementations below do not
// replace the production backend and provide no hardware qualification.
#include "../IrisFirmwareMetadata26.h"
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <cstdio>

extern "C" size_t upstream_make_elf32(uint8_t *, int, uint32_t);
enum Fault {None, Cpu, WrongPage, Budget, Allocate, Span, Metadata, CacheMode, Publish, Hold};
static Fault fault;
static unsigned allocations, conversions, publications, holds;
static uint8_t expected[244];

IOReturn NativeAdrenoQueryCpuPages(NativeAdrenoCpuState *cpu)
{
    *cpu = {};
    cpu->kernel_page_bytes = cpu->kernel_map_page_bytes = fault == WrongPage ? 4096 : 16384;
    cpu->cpu_page_shift = fault == WrongPage ? 12 : 14;
    return fault == Cpu ? 101 : 0;
}
size_t NativeAdrenoMemory::backingBudget(size_t bytes)
{ return fault == Budget ? 0 : (bytes + 16383) & ~size_t(16383); }
IOReturn NativeAdrenoMemory::allocate(size_t bytes, unsigned bits, bool contiguous, size_t budget, bool pooled)
{
    ++allocations;
    assert(bytes == 16384 && budget == bytes && bits == 40 && contiguous && !pooled);
    if (fault == Allocate) return 102;
    mapping_ = calloc(1, bytes); assert(mapping_);
    descriptor_ = reinterpret_cast<IOBufferMemoryDescriptor *>(mapping_);
    owned_spans_ = new NativeAdrenoPhysicalSpan{0, UINT64_C(0x123400000), bytes};
    owned_span_count_ = 1; span_count_ = 1;
    bytes_ = owned_bytes_ = bytes; cpu_page_bytes_ = 16384; prepared_ = true;
    if (fault == Span) owned_spans_->bytes -= 4096;
    return 0;
}
IOReturn NativeAdrenoMemory::makeWriteCombined()
{
    ++conversions; assert(mapping_ && !device_references_ && !publications);
    write_combined_ = true;
    if (fault == CacheMode) { quarantined_ = true; return 105; }
    return 0;
}
IOReturn NativeAdrenoMemory::publishForDevice(size_t offset, size_t bytes, bool writes, bool include)
{
    ++publications;
    assert(!offset && bytes == 16384 && !writes && !include && !device_references_);
    assert(write_combined_ && conversions == 1);
    assert(!memcmp(mapping_, expected, sizeof(expected)));
    for (size_t i = sizeof(expected); i < bytes; ++i) assert(!static_cast<uint8_t *>(mapping_)[i]);
    return fault == Publish ? 103 : 0;
}
IOReturn NativeAdrenoMemory::holdForDevice()
{
    ++holds; assert(publications == 1 && !device_references_);
    if (fault == Hold) return 104;
    ++device_references_; return 0;
}
IOReturn NativeAdrenoMemory::retireAfterQuiescence()
{
    assert(device_references_ == 1);
    --device_references_; return 0;
}
IOReturn NativeAdrenoMemory::release()
{
    if (device_references_ || quarantined_) return kIOReturnBusy;
    free(mapping_); delete owned_spans_;
    mapping_ = nullptr; descriptor_ = nullptr; owned_spans_ = nullptr;
    bytes_ = owned_bytes_ = cpu_page_bytes_ = owned_span_count_ = span_count_ = 0;
    prepared_ = false; return 0;
}

int main()
{
    uint8_t file[4096];
    const size_t bytes = upstream_make_elf32(file, 1, QCOM_MDT_RELOCATABLE);
    IrisFirmwareImage image;
    assert(!iris_firmware_open(&image, file, bytes, UINT64_C(0x9bb00000), 8192));
    assert(!iris_firmware_metadata(&image, expected, sizeof(expected)));
    static NativeAdrenoMemory memories[Hold + 1];
    for (unsigned f = None; f <= Hold; ++f) {
        fault = static_cast<Fault>(f); allocations = conversions = publications = holds = 0;
        NativeAdrenoMemory &memory = memories[f];
        IrisFirmwareImage input = image;
        if (fault == Metadata) input.mdt.hash = -1;
        uint64_t physical = UINT64_MAX;
        IOReturn result = IrisPrepareFirmwareMetadata26(input, memory, 40, physical);
        if (fault == None) {
            assert(!result && physical == UINT64_C(0x123400000));
            assert(memory.deviceReferences() == 1 && allocations == 1 && publications == 1 && holds == 1);
            assert(memory.release() == kIOReturnBusy);
            assert(IrisPrepareFirmwareMetadata26(input, memory, 40, physical) == kIOReturnBusy && !physical);
            /* Host test has no device; no hardware retirement is inferred. */
            assert(!memory.retireAfterQuiescence());
        } else {
            assert(result && !physical && !memory.deviceReferences());
            if (fault <= Budget) assert(!allocations);
            if (fault <= Metadata) assert(!publications && !holds);
            if (fault == CacheMode) {
                assert(result == 105 && conversions == 1 && !publications && !holds);
                assert(memory.quarantined() && memory.release() == kIOReturnBusy);
                /* Host fixture has no page attributes or hardware. Let its
                 * allocations live to process exit, as production must retain
                 * uncertain memory; this intentionally is not a retry path. */
                continue;
            }
            if (fault == Publish) assert(result == 103 && publications == 1 && !holds);
            if (fault == Hold) assert(result == 104 && publications == 1 && holds == 1);
        }
        assert(!memory.release());
    }
    NativeAdrenoMemory retained;
    retained.quarantine(); uint64_t physical = 1;
    assert(IrisPrepareFirmwareMetadata26(image, retained, 40, physical) == kIOReturnBusy && !physical);
    assert(retained.release() == kIOReturnBusy);
    puts("passed: iOS26 metadata allocation/cache/hold ordering, zero padding, error propagation and retained lifecycle");
}
