// SPDX-License-Identifier: BSD-2-Clause-Patent
// Compare dirty CPU lines in two pinned imports with distinct backing. The CP
// reads both through read-only PTEs and writes into the existing NC scratch page.
static NativeAdrenoMemory padReadImport[2];
static IOBufferMemoryDescriptor *padReadBacking[2];
static uint32_t padImportObserved[2];
extern "C" uint32_t opd2404_import_read_snoops;
extern "C" uint32_t opd2404_import_rw_pin_snoops;
extern "C" uint64_t opd2404_snooped_imports[3];
extern "C" uint64_t opd2404_read_clean_bytes[2];

static IOReturn padQualifyImportedReads(NativeAdrenoVm *vm, uint64_t base, uint64_t destination)
{
    constexpr unsigned bytes = 16384, lines = 64, stride = 16;
    uint64_t handles[2] = {};
    unsigned mapped = 0;
    bool writablePins = true;
    volatile uint32_t *source[2] = {};
    auto *result = static_cast<uint32_t *>(padCoherenceMemory[0].mapping());
    uint32_t commands[13] = {}, fence = 0, retired = 0;
    IOReturn status = kIOReturnSuccess;
    for (unsigned i = 0; i < 2; ++i) {
        auto *backing = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task,
            IOOptionBits(kIODirectionInOut) | IOOptionBits(kIOMemoryPhysicallyContiguous),
            bytes, ((1ULL << 36) - 1) & ~uint64_t(bytes - 1));
        if (!backing) goto cleanup;
        padReadBacking[i] = backing;
        auto *address = static_cast<uint32_t *>(backing->getBytesNoCopy());
        if (!address || (reinterpret_cast<uintptr_t>(address) & (bytes - 1))) goto cleanup;
        if (padReadImport[i].importTask(kernel_task, reinterpret_cast<uintptr_t>(address), bytes, 36, bytes)) goto cleanup;
        writablePins &= !padReadImport[i].readOnly();
        source[i] = address;
        const uint64_t va = base + i * bytes;
        if (vm->map(&padReadImport[i], 0, va, ArmSmmu4KRead, i, i ? 3 : 2, &handles[i])) {
            if (vm->poisoned()) return kIOReturnIOError;
            goto cleanup;
        }
        ++mapped;
        if (AdrenoPM4Type7(0x75, 5, commands + i * 6) != AdrenoPM4Success) goto cleanup;
        const uint64_t dst = destination + i * 4096;
        commands[6*i+1] = 1024; commands[6*i+2] = uint32_t(va); commands[6*i+3] = va >> 32;
        commands[6*i+4] = uint32_t(dst); commands[6*i+5] = dst >> 32;
    }
    if (AdrenoPM4Type7(0x12, 0, &commands[12]) != AdrenoPM4Success) goto cleanup;
    for (unsigned attempt = 0; attempt < 3; ++attempt) {
        const uint32_t salt = 0xa7500000 + 0x10000 * attempt;
        for (unsigned i = 0; i < 2; ++i) {
            for (unsigned j = 0; j < 1024; ++j) source[i][j] = salt + j;
            if (NativeAdrenoMaintainOwnedPages(padReadBacking[i]->getBytesNoCopy(), 4096, NativeAdrenoCleanInvalidate))
                goto cleanup;
        }
        bzero(result, 8192);
        if (NativeAdrenoMaintainOwnedPages(result, 8192, NativeAdrenoCleanInvalidate)) goto cleanup;
        for (unsigned k = 0; k < lines; ++k) {
            const unsigned j = ((17 * k + attempt) % lines) * stride;
            for (auto *p : source) p[j] = p[j] + 0x2000;
        }
        __asm__ volatile("dsb sy" ::: "memory");
        status = padA750CpRing.submit(commands, 13, &fence);
        if (status) break;
        if (padA750CpRing.wait(fence, &padA750RingClock, 20000, &retired) != NativeAdrenoRingFenceComplete ||
            padA750CpRing.idle(&padA750RingClock, 20000)) return kIOReturnTimeout;
        if (NativeAdrenoMaintainOwnedPages(result, 8192, NativeAdrenoInvalidate)) goto cleanup;
        unsigned ncOld = 0, wbFresh = 0;
        for (unsigned j = 0; j < 1024; j += stride) {
            ncOld += result[j] == salt + j;
            wbFresh += result[1024+j] == salt + 0x2000 + j;
        }
        padImportObserved[0] = ncOld;
        padImportObserved[1] = wbFresh;
        if (ncOld >= 3 * lines / 4 && wbFresh == lines) break;
    }
cleanup:
    if (status && padA750CpRing.idle(&padA750RingClock, 20000)) return status;
    while (mapped) if (vm->unmap(handles[--mapped])) return kIOReturnIOError;
    for (unsigned i = 0; i < 2; ++i) {
        if (padReadImport[i].backed() && padReadImport[i].release()) return kIOReturnIOError;
        if (padReadBacking[i]) { padReadBacking[i]->release(); padReadBacking[i] = nullptr; }
    }
    if (!status && padImportObserved[0] >= 48 && padImportObserved[1] == 64) {
        if (writablePins)
            __atomic_store_n(&opd2404_import_rw_pin_snoops, 1u, __ATOMIC_RELEASE);
        __atomic_store_n(&opd2404_import_read_snoops, 1u, __ATOMIC_RELEASE);
    }
    return status;
}
