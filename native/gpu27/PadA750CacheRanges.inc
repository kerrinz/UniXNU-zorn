// SPDX-License-Identifier: MIT
// The GPU ABI permits a 4 KiB subrange of a 16 KiB CPU page. Pinning keeps
// these physical pages stable until the caller completes the descriptor.
#include "ArmSmmu4K.h"
#include "PadDpuUbwc.h"
#include <IOKit/IOLocks.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <kern/thread_call.h>
#include <machine/machine_routines.h>
extern "C" int get_preemption_level(void);
struct PadCacheRange {
    uintptr_t address;
    size_t bytes;
};

extern "C" {
uint32_t opd2404_import_read_snoops;
uint32_t opd2404_import_rw_pin_snoops;
uint64_t opd2404_snooped_imports[3];
uint64_t opd2404_read_clean_bytes[2];
uint64_t opd2404_private_noncoh[2];
extern volatile uint32_t native_adreno_io_coherent, native_adreno_owned_coherent;
}

bool padGpuSnoopsReadImport(const NativeAdrenoMemory *memory, unsigned permissions)
{
    if (!__atomic_load_n(&opd2404_import_read_snoops, __ATOMIC_ACQUIRE) ||
        permissions != ArmSmmu4KRead || !memory->imported() ||
        memory->ownerUncached() || !memory->spanCount()) return false;
    // A writable CPU pin does not grant the GPU write permission. Apply the
    // observed policy only to ordinary RAM outside the GPU driver's own pool.
    if (!memory->readOnly() &&
        (!__atomic_load_n(&opd2404_import_rw_pin_snoops, __ATOMIC_ACQUIRE) ||
         NativeAdrenoMemory::ownsAnyPage(memory->spans(), memory->spanCount()))) return false;
    for (size_t i = 0; i < memory->spanCount(); ++i) {
        const auto &span = memory->spans()[i];
        const uint64_t end = span.physical + span.bytes;
        for (uint64_t page = span.physical & ~uint64_t(kPadGpuCpuPageMask); page < end; page += kPadGpuCpuPageBytes) {
            if (!kernelPage(page) || pmap_cache_attributes(static_cast<ppnum_t>(page >> kPadGpuCpuPageShift)) != VM_WIMG_DEFAULT)
                return false;
        }
    }
    return true;
}

// Opt-in WB inner-shareable coherence for non-IOSurface RW host imports
// (newBufferWithBytesNoCopy: on ordinary VM_WIMG_DEFAULT RAM) once bidirectional
// A750 IO coherence is proven. IOSurfaces pass writeback=0,shareability=2 and
// keep explicit DPU/WindowServer maintenance untouched.
bool padGpuSnoopsRwHostImport(const NativeAdrenoMemory *memory, unsigned permissions,
                              unsigned writeback, unsigned shareability)
{
    if (!__atomic_load_n(&opd2404_import_read_snoops, __ATOMIC_ACQUIRE) ||
        !__atomic_load_n(&opd2404_import_rw_pin_snoops, __ATOMIC_ACQUIRE) ||
        !native_adreno_io_coherent || !native_adreno_owned_coherent ||
        writeback != 1u || shareability != 3u ||
        !(permissions & ArmSmmu4KWrite) || !memory->imported() ||
        memory->readOnly() || memory->ownerUncached() || !memory->spanCount() ||
        NativeAdrenoMemory::ownsAnyPage(memory->spans(), memory->spanCount()))
        return false;
    for (size_t i = 0; i < memory->spanCount(); ++i) {
        const auto &span = memory->spans()[i];
        const uint64_t end = span.physical + span.bytes;
        for (uint64_t page = span.physical & ~uint64_t(kPadGpuCpuPageMask); page < end; page += kPadGpuCpuPageBytes) {
            if (!kernelPage(page) || pmap_cache_attributes(static_cast<ppnum_t>(page >> kPadGpuCpuPageShift)) != VM_WIMG_DEFAULT)
                return false;
        }
    }
    return true;
}

// Every range in a batch uses the same instruction. Select it before walking
// the lines so a frame-sized buffer does not dispatch once per cache line.
template<NativeAdrenoCacheOperation operation>
static void padMaintainGpuLines(const PadCacheRange *ranges, unsigned count, size_t line)
{
    for (unsigned i = 0; i < count; ++i) {
        const uintptr_t end = ranges[i].address + ranges[i].bytes;
        for (uintptr_t address = ranges[i].address; address < end; address += line) {
            if constexpr (operation == NativeAdrenoClean)
                __asm__ volatile("dc cvac, %0" :: "r"(address) : "memory");
            else if constexpr (operation == NativeAdrenoCleanInvalidate)
                __asm__ volatile("dc civac, %0" :: "r"(address) : "memory");
            else
                __asm__ volatile("dc ivac, %0" :: "r"(address) : "memory");
        }
    }
}

static IOReturn padMaintainGpuBatch(const PadCacheRange *ranges, unsigned count,
                                    NativeAdrenoCacheOperation op)
{
    if (!count) return kIOReturnSuccess;
    disable_preemption();
    uint64_t ctr;
    __asm__ volatile("mrs %0, ctr_el0" : "=r"(ctr));
    const size_t line = size_t{4} << ((ctr >> 16) & 15);
    if (line > 4096) {
        enable_preemption();
        return kIOReturnUnsupported;
    }
    // No intermediate CPU access or DMA submission occurs between ranges.
    // Complete the entire batch on its issuing core before allowing migration.
    __asm__ volatile("dsb sy" ::: "memory");
    if (op == NativeAdrenoClean)
        padMaintainGpuLines<NativeAdrenoClean>(ranges, count, line);
    else if (op == NativeAdrenoCleanInvalidate)
        padMaintainGpuLines<NativeAdrenoCleanInvalidate>(ranges, count, line);
    else
        padMaintainGpuLines<NativeAdrenoInvalidate>(ranges, count, line);
    __asm__ volatile("dsb sy" ::: "memory");
    enable_preemption();
    return kIOReturnSuccess;
}

struct PadRangeCounts { size_t fragments, batches; };

static IOReturn padWalkGpuRanges(const NativeAdrenoPhysicalSpan *spans, size_t count,
                                 size_t offset, size_t bytes, NativeAdrenoCacheOperation op,
                                 PadRangeCounts &counts)
{
    const size_t end = offset + bytes;
    // Sixteen native pages equal the shared driver's 256 KiB preemption limit.
    PadCacheRange ranges[16];
    unsigned used = 0;
    for (size_t i = 0; i < count && offset < end; ++i) {
        const auto &span = spans[i];
        if (!span.physical || !span.bytes || ((span.offset | span.physical | span.bytes) & 4095) ||
            span.physical > UINT64_MAX - span.bytes || span.offset > offset) return kIOReturnBadArgument;
        uint64_t within = offset - span.offset;
        if (within >= span.bytes) continue;
        while (within < span.bytes && offset < end) {
            const uint64_t physical = span.physical + within;
            size_t chunk = kPadGpuCpuPageBytes - (physical & kPadGpuCpuPageMask);
            if (chunk > span.bytes - within) chunk = span.bytes - within;
            if (chunk > end - offset) chunk = end - offset;
            // Firmware and device memory have no cacheable physical aperture.
            if (kernelPage(physical)) {
                const uintptr_t alias = phystokv(physical);
                if (!alias || alias > UINTPTR_MAX - chunk) return kIOReturnUnsupported;
                ranges[used++] = {alias, chunk};
                ++counts.fragments;
                if (used == sizeof(ranges) / sizeof(ranges[0])) {
                    const IOReturn status = padMaintainGpuBatch(ranges, used, op);
                    if (status) return status;
                    ++counts.batches;
                    used = 0;
                }
            }
            within += chunk;
            offset += chunk;
        }
    }
    if (offset != end) return kIOReturnBadArgument;
    if (used) {
        const IOReturn status = padMaintainGpuBatch(ranges, used, op);
        if (status) return status;
        ++counts.batches;
    }
    return kIOReturnSuccess;
}

struct PadReadCleanJob {
    const NativeAdrenoPhysicalSpan *spans;
    size_t count, offset, bytes;
    PadRangeCounts ranges;
    IOReturn status;
};
static thread_call_t padReadWorker;
static bool padReadWorkerBusy;
// One call object belongs to this built-in GPU for its lifetime.
static void padCleanReadTail(thread_call_param_t, thread_call_param_t context)
{
    auto &job = *static_cast<PadReadCleanJob *>(context);
    job.status = padWalkGpuRanges(job.spans, job.count, job.offset, job.bytes, NativeAdrenoClean, job.ranges);
}
extern "C" void opd2404_prepare_read_worker()
{
    if (__atomic_load_n(&padReadWorker, __ATOMIC_ACQUIRE)) return;
    thread_call_t empty = nullptr;
    auto worker = thread_call_allocate_with_priority(padCleanReadTail, nullptr, THREAD_CALL_PRIORITY_USER);
    if (worker && !__atomic_compare_exchange_n(&padReadWorker, &empty, worker, false, __ATOMIC_RELEASE, __ATOMIC_RELAXED))
        thread_call_free(worker);
}

// Completed bytes, native page fragments, barrier pairs and wall-clock ticks.
extern "C" { uint64_t opd2404_cache_ranges[4], opd2404_read_worker[2]; }

namespace {
struct PadCleanedImport {
    uint64_t physical;
    size_t bytes;
    uint64_t seq;
};
uint8_t padCleanedImportLock;
uint64_t padCleanedImportSeq;
PadCleanedImport padCleanedImports[256];
}

extern "C" void opd2404_note_gpu_cleaned_import(uint64_t physical, size_t bytes)
{
    if (!physical || !bytes) return;
    while (__atomic_test_and_set(&padCleanedImportLock, __ATOMIC_ACQUIRE)) {}
    unsigned pick = 0;
    uint64_t oldest = UINT64_MAX;
    for (unsigned i = 0; i < sizeof(padCleanedImports) / sizeof(padCleanedImports[0]); ++i) {
        if (padCleanedImports[i].physical == physical) {
            pick = i;
            break;
        }
        if (!padCleanedImports[i].physical) {
            pick = i;
            oldest = 0;
        } else if (padCleanedImports[i].seq < oldest) {
            oldest = padCleanedImports[i].seq;
            pick = i;
        }
    }
    padCleanedImports[pick] = {physical, bytes, ++padCleanedImportSeq};
    __atomic_clear(&padCleanedImportLock, __ATOMIC_RELEASE);
}

extern "C" uint64_t opd2404_direct_page_attr;
extern "C" bool opd2404_pages_uncached(const uint64_t *pages4k, unsigned count)
{
    if (!pages4k || !count) return false;
    uint64_t lastCpuPage = UINT64_MAX;
    for (unsigned i = 0; i < count; ++i) {
        const uint64_t page = pages4k[i] & ~uint64_t(kPadGpuCpuPageMask);
        if (page == lastCpuPage) continue;
        lastCpuPage = page;
        if (!kernelPage(page)) continue;
        const unsigned attr = pmap_cache_attributes(static_cast<ppnum_t>(page >> kPadGpuCpuPageShift));
        if (i == 0) __atomic_store_n(&opd2404_direct_page_attr, uint64_t(attr), __ATOMIC_RELAXED);
        if (!(attr & VM_MEM_NOT_CACHEABLE))
            return false;
    }
    return true;
}

extern "C" bool opd2404_consume_gpu_cleaned_import(uint64_t physical, size_t bytes)
{
    if (!physical || !bytes) return false;
    bool matched = false;
    while (__atomic_test_and_set(&padCleanedImportLock, __ATOMIC_ACQUIRE)) {}
    for (auto &entry : padCleanedImports) {
        if (entry.physical == physical && entry.bytes >= bytes) {
            entry = {};
            matched = true;
            break;
        }
    }
    __atomic_clear(&padCleanedImportLock, __ATOMIC_RELEASE);
    return matched;
}

namespace {
IOLock *padUbwcLock;
pad_dpu::UbwcEntry padUbwcSurfaces[64];

IOLock *padEnsureUbwcLock()
{
    IOLock *l = __atomic_load_n(&padUbwcLock, __ATOMIC_ACQUIRE);
    if (l) return l;
    IOLock *fresh = IOLockAlloc();
    if (!fresh) return nullptr;
    IOLock *empty = nullptr;
    if (!__atomic_compare_exchange_n(&padUbwcLock, &empty, fresh, false, __ATOMIC_RELEASE, __ATOMIC_ACQUIRE)) {
        IOLockFree(fresh);
        return empty;
    }
    return fresh;
}

bool padStoreUbwcEntry(uint64_t physical, IOMemoryDescriptor *compDesc, uint32_t totalBytes,
    uint32_t pixelOffset, uint32_t pixelPitch, uint32_t flagPitch)
{
    IOLock *l = padEnsureUbwcLock();
    if (!l) return false;
    if (compDesc) {
        if (compDesc->getLength()<totalBytes || compDesc->getLength()>(32ull<<20)) return false;
        compDesc->retain();
        if (compDesc->prepare() != kIOReturnSuccess) {
            compDesc->release();
            return false;
        }
    }
    IOLockLock(l);
    const auto status=pad_dpu::registerUbwc(padUbwcSurfaces,
        {physical,compDesc,totalBytes,pixelOffset,pixelPitch,flagPitch,1});
    IOLockUnlock(l);
    if (compDesc && status!=pad_dpu::Registration::Added) {
        compDesc->complete();
        compDesc->release();
    }
    return status!=pad_dpu::Registration::Rejected;
}
}

extern "C" bool opd2404_note_ubwc_surface(uint64_t physical, uint32_t totalBytes,
    uint32_t pixelOffset, uint32_t pixelPitch, uint32_t flagPitch)
{
    return padStoreUbwcEntry(physical, nullptr, totalBytes, pixelOffset, pixelPitch, flagPitch);
}

extern "C" bool opd2404_note_ubwc_companion(uint64_t iosPhysical, IOMemoryDescriptor *compDesc,
    uint32_t totalBytes, uint32_t pixelOffset, uint32_t pixelPitch, uint32_t flagPitch)
{
    return compDesc && padStoreUbwcEntry(iosPhysical, compDesc, totalBytes, pixelOffset, pixelPitch, flagPitch);
}

extern "C" void opd2404_clear_ubwc_surface(uint64_t physical)
{
    if (!physical) return;
    IOLock *l = __atomic_load_n(&padUbwcLock, __ATOMIC_ACQUIRE);
    if (!l) return;
    IOLockLock(l);
    pad_dpu::releaseDirect(padUbwcSurfaces,physical);
    IOLockUnlock(l);
}

extern "C" void opd2404_clear_ubwc_by_companion(IOMemoryDescriptor *compDesc)
{
    if (!compDesc) return;
    IOLock *l = __atomic_load_n(&padUbwcLock, __ATOMIC_ACQUIRE);
    if (!l) return;
    bool found=false;
    IOLockLock(l);
    for (auto &entry : padUbwcSurfaces) {
        if (entry.compDesc == compDesc) {
            found=true;
            entry = {};
            break;
        }
    }
    IOLockUnlock(l);
    if (found) {
        compDesc->complete();
        compDesc->release();
    }
}

extern "C" bool opd2404_query_ubwc_surface(uint64_t physical, uint32_t *outTotalBytes,
    uint32_t *outPixelOffset, uint32_t *outPixelPitch, uint32_t *outFlagPitch)
{
    if (!physical) return false;
    IOLock *l = __atomic_load_n(&padUbwcLock, __ATOMIC_ACQUIRE);
    if (!l) return false;
    bool found = false;
    IOLockLock(l);
    for (const auto &entry : padUbwcSurfaces) {
        if (entry.physical == physical) {
            if (outTotalBytes) *outTotalBytes = entry.totalBytes;
            if (outPixelOffset) *outPixelOffset = entry.pixelOffset;
            if (outPixelPitch) *outPixelPitch = entry.pixelPitch;
            if (outFlagPitch) *outFlagPitch = entry.flagPitch;
            found = true;
            break;
        }
    }
    IOLockUnlock(l);
    return found;
}

extern "C" bool opd2404_retain_ubwc_companion(uint64_t iosPhysical, IOMemoryDescriptor **outCompDesc,
    uint32_t *outTotalBytes, uint32_t *outPixelOffset, uint32_t *outPixelPitch, uint32_t *outFlagPitch)
{
    if (outCompDesc) *outCompDesc = nullptr;
    if (!iosPhysical) return false;
    IOLock *l = __atomic_load_n(&padUbwcLock, __ATOMIC_ACQUIRE);
    if (!l) return false;
    bool found = false;
    IOLockLock(l);
    for (const auto &entry : padUbwcSurfaces) {
        if (entry.physical == iosPhysical) {
            if (entry.compDesc) {
                entry.compDesc->retain();
                if (entry.compDesc->prepare() != kIOReturnSuccess) {
                    entry.compDesc->release();
                    break;
                }
                if (outCompDesc) *outCompDesc = entry.compDesc;
                else { entry.compDesc->complete(); entry.compDesc->release(); }
            }
            if (outTotalBytes) *outTotalBytes = entry.totalBytes;
            if (outPixelOffset) *outPixelOffset = entry.pixelOffset;
            if (outPixelPitch) *outPixelPitch = entry.pixelPitch;
            if (outFlagPitch) *outFlagPitch = entry.flagPitch;
            found = true;
            break;
        }
    }
    IOLockUnlock(l);
    return found;
}

extern "C" bool opd2404_ubwc_companion_matches(uint64_t iosPhysical, const IOMemoryDescriptor *compDesc, bool curActive)
{
    if (!iosPhysical) return !curActive;
    IOLock *l = __atomic_load_n(&padUbwcLock, __ATOMIC_ACQUIRE);
    if (!l) return !curActive;
    bool found = false;
    const IOMemoryDescriptor *cur = nullptr;
    IOLockLock(l);
    for (const auto &entry : padUbwcSurfaces) {
        if (entry.physical == iosPhysical) {
            found = true;
            cur = entry.compDesc;
            break;
        }
    }
    IOLockUnlock(l);
    return (found == curActive) && (!found || cur == compDesc);
}

namespace {
uint64_t padDpuScanoutSlotPa[8];
}

extern "C" void opd2404_set_dpu_scanout_slot(unsigned slot, uint64_t physical)
{
    if (slot < 8u) __atomic_store_n(&padDpuScanoutSlotPa[slot], physical, __ATOMIC_RELEASE);
}

extern "C" bool opd2404_is_dpu_scanout_surface(uint64_t physical)
{
    if (!physical) return false;
    for (unsigned i = 0; i < 8u; ++i) {
        if (__atomic_load_n(&padDpuScanoutSlotPa[i], __ATOMIC_ACQUIRE) == physical)
            return true;
    }
    return false;
}

IOReturn padMaintainGpuRanges(const NativeAdrenoPhysicalSpan *spans, size_t count, size_t offset,
                              size_t bytes, NativeAdrenoCacheOperation op, bool submitRead)
{
    if (!spans || !count || !bytes || ((offset | bytes) & 4095) || offset > SIZE_MAX - bytes ||
        op < NativeAdrenoClean || op > NativeAdrenoInvalidate) return kIOReturnBadArgument;
    const uint64_t began = mach_absolute_time();
    PadRangeCounts counts{};
    IOReturn status;
    bool idle = false;
    const auto worker = __atomic_load_n(&padReadWorker, __ATOMIC_ACQUIRE);
    if (submitRead && op == NativeAdrenoClean && bytes >= 2 * 1024 * 1024 && worker &&
        ml_get_interrupts_enabled() && !ml_at_interrupt_context() && !get_preemption_level() &&
        __atomic_compare_exchange_n(&padReadWorkerBusy, &idle, true, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
        const size_t head = (bytes / 2) & ~kPadGpuCpuPageMask;
        PadReadCleanJob tail{spans, count, offset + head, bytes - head, {}, kIOReturnNotReady};
        // Publish CPU stores before the second thread cleans these pinned pages.
        // Each half ends in a DSB on its issuing core, before DMA can start.
        __asm__ volatile("dsb sy" ::: "memory");
        thread_call_enter1(worker, &tail);
        status = padWalkGpuRanges(spans, count, offset, head, op, counts);
        const bool canceled = thread_call_cancel_wait(worker);
        if (canceled) padCleanReadTail(nullptr, &tail);
        __atomic_store_n(&padReadWorkerBusy, false, __ATOMIC_RELEASE);
        if (!status) status = tail.status;
        counts.fragments += tail.ranges.fragments;
        counts.batches += tail.ranges.batches;
        if (!status)
            __atomic_fetch_add(&opd2404_read_worker[canceled ? 1 : 0], tail.bytes, __ATOMIC_RELAXED);
    } else {
        status = padWalkGpuRanges(spans, count, offset, bytes, op, counts);
    }
    if (status) return status;
    noteMaintenance(began, bytes);
    __atomic_fetch_add(&opd2404_cache_ranges[0], bytes, __ATOMIC_RELAXED);
    __atomic_fetch_add(&opd2404_cache_ranges[1], counts.fragments, __ATOMIC_RELAXED);
    __atomic_fetch_add(&opd2404_cache_ranges[2], counts.batches, __ATOMIC_RELAXED);
    __atomic_fetch_add(&opd2404_cache_ranges[3], mach_absolute_time() - began, __ATOMIC_RELAXED);
    return kIOReturnSuccess;
}

bool padCleanInvalidatePrivatePoolBo(const NativeAdrenoMemory *memory)
{
    if (!memory || memory->imported() || !memory->poolGrant() || !memory->spanCount() || !memory->bytes())
        return false;
    if (padMaintainGpuRanges(memory->spans(), memory->spanCount(), 0, memory->bytes(),
                             NativeAdrenoCleanInvalidate, false) != kIOReturnSuccess)
        return false;
    __atomic_fetch_add(&opd2404_private_noncoh[0], 1, __ATOMIC_RELAXED);
    __atomic_fetch_add(&opd2404_private_noncoh[1], memory->bytes(), __ATOMIC_RELAXED);
    return true;
}
