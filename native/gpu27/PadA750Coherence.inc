// SPDX-License-Identifier: BSD-2-Clause-Patent
// Before registering clients, select the KGSL cache policy on the active GPU
// context. Compare independent NC and WB inner-shareable mappings of driver
// memory. An inconclusive observation retains explicit cache maintenance.
extern "C" volatile uint32_t native_adreno_io_coherent, native_adreno_owned_coherent;
static NativeAdrenoMemory padCoherenceMemory[2];
static uint32_t padCoherenceStage, padCoherenceCounts[2][3];
#include "PadA750ImportedRead.inc"

static IOReturn padSelectGpuCoherence(NativeAdrenoVm *vm)
{
    constexpr unsigned bytes = 16384, wordsPerPage = 1024;
    constexpr unsigned wordsPerLine = 64 / sizeof(uint32_t), lines = wordsPerPage / wordsPerLine;
    constexpr uint64_t iova = 0x18000000;
    unsigned mapped = 0, allocated = 0;
    uint32_t counts[2][3] = {}, stage = 0;
    uint64_t handles[2] = {};
    volatile uint32_t *cpu[2] = {};
    uint32_t commands[25] = {}, fence = 0, retired = 0;
    unsigned cursor = 0;
    bool qualified = false;
    IOReturn status = kIOReturnSuccess;

    // Each set owns a whole native CPU page. No physical page has multiple
    // GPU cache attributes. The client aperture is still unpublished.
    for (unsigned i = 0; i < 2; ++i) {
        auto &memory = padCoherenceMemory[i];
        if (memory.allocate(bytes, 36, false, bytes)) goto cleanup;
        ++allocated;
        cpu[i] = static_cast<volatile uint32_t *>(memory.mapping());
        const uint64_t base = iova + i * bytes;
        if (vm->map(&memory, 0, base, ArmSmmu4KRead | ArmSmmu4KWrite,
                    i, i ? 3 : 2, &handles[i])) goto cleanup;
        ++mapped;
        for (unsigned pair = 0; pair < 2; ++pair) {
            const uint64_t src = base + 8192 * pair, dst = src + 4096;
            if (AdrenoPM4Type7(0x75, 5, &commands[cursor]) != AdrenoPM4Success) goto cleanup;
            commands[cursor + 1] = wordsPerPage;
            commands[cursor + 2] = static_cast<uint32_t>(src);
            commands[cursor + 3] = src >> 32;
            commands[cursor + 4] = static_cast<uint32_t>(dst);
            commands[cursor + 5] = dst >> 32;
            cursor += 6;
        }
    }
    if (AdrenoPM4Type7(0x12, 0, &commands[cursor]) != AdrenoPM4Success) goto cleanup;
    stage = 1;
    for (unsigned attempt = 0; attempt < 3 && !qualified; ++attempt) {
        const uint32_t salt = 0x12500000 + attempt * 0x100000;
        for (unsigned i = 0; i < 2; ++i) {
            for (unsigned j = 0; j < wordsPerPage; ++j) {
                cpu[i][j] = salt + j;
                cpu[i][1024 + j] = 0;
                cpu[i][2048 + j] = salt + 0x4000 + j;
                cpu[i][3072 + j] = 0;
            }
            if (NativeAdrenoMaintainOwnedPages(padCoherenceMemory[i].mapping(), bytes, NativeAdrenoCleanInvalidate))
                goto cleanup;
        }
        // Touch one word per 64-byte cache line in a permuted order. A full
        // streaming overwrite can reach memory even through the WB CPU view,
        // leaving the NC control with the same source value as the WB probe.
        for (unsigned line = 0; line < lines; ++line) {
            const unsigned j = ((line * 17 + attempt) % lines) * wordsPerLine;
            for (unsigned i = 0; i < 2; ++i) {
                const uint32_t old = cpu[i][j];
                cpu[i][j] = old + 0x2000;
                (void)cpu[i][3072 + j]; // warm the clean destination in the CPU cache
            }
        }
        __asm__ volatile("dsb sy" ::: "memory");
        status = padA750CpRing.submit(commands, cursor + 1, &fence);
        if (status) break;
        if (padA750CpRing.wait(fence, &padA750RingClock, 20000, &retired) != NativeAdrenoRingFenceComplete ||
            padA750CpRing.idle(&padA750RingClock, 20000)) {
            // An outstanding command may still reference these driver buffers.
            return kIOReturnTimeout;
        }
        stage = 2;
        bzero(counts, sizeof(counts));
        for (unsigned i = 0; i < 2; ++i) {
            for (unsigned j = 0; j < wordsPerPage; ++j)
                counts[i][0] += cpu[i][3072 + j] == salt + 0x4000 + j;
            auto *readback = static_cast<uint8_t *>(padCoherenceMemory[i].mapping()) + 4096;
            if (NativeAdrenoMaintainOwnedPages(readback, 4096, NativeAdrenoInvalidate)) goto cleanup;
            for (unsigned j = 0; j < wordsPerPage; j += wordsPerLine) {
                const auto value = cpu[i][1024 + j];
                counts[i][1] += value == salt + j;
                counts[i][2] += value == salt + 0x2000 + j;
            }
        }
        qualified = counts[0][0] <= wordsPerPage / 4 && counts[0][1] >= 3 * lines / 4 &&
                    counts[1][0] == wordsPerPage && counts[1][2] == lines;
    }
    if (qualified) {
        const IOReturn probed = padQualifyImportedReads(vm, iova + 2 * bytes, iova);
        if (probed) return probed;
    }
cleanup:
    if (status && padA750CpRing.idle(&padA750RingClock, 20000)) return status;
    while (mapped) {
        if (vm->unmap(handles[--mapped])) return kIOReturnIOError;
    }
    while (allocated) {
        if (padCoherenceMemory[--allocated].release()) return kIOReturnIOError;
    }
    if (qualified) {
        native_adreno_owned_coherent = 1;
        native_adreno_io_coherent = 1;
        stage = 3;
    }
    memcpy(padCoherenceCounts, counts, sizeof(counts));
    __atomic_store_n(&padCoherenceStage, stage, __ATOMIC_RELEASE);
    return status;
}
