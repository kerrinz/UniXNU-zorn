// SPDX-License-Identifier: BSD-2-Clause-Patent
#if defined(XNU_PAD_A750_GMU_FIRMWARE)
#include "ArmSmmu4KLive.h"
extern "C" const uint8_t pad_a750_sqe_image[];
extern "C" const uint64_t pad_a750_sqe_image_size;

static char padA750GpuDmaReport[320];
static unsigned padA750GpuDmaReady;
static uint32_t padA750GpuContextFault;
static constexpr unsigned kPadA750GpuSctlr = 0x20000;
static constexpr unsigned kPadA750GpuContextSpi = 709;

extern "C" int opd2404_gpu_fault_reset(int mode)
{
    if (mode <= 0)
        return 0;
    __atomic_store_n(&padA750GpuContextFault, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&padA750GpuContextFaultCount, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&padA750GpuContextFaultFar, 0ull, __ATOMIC_RELEASE);
    __atomic_store_n(&padA750GpuContextFaultSyn0, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&padA750GpuContextFaultSyn1, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&padA750GpuContextFaultFence, 0u, __ATOMIC_RELEASE);
    (void)armcpu_spi_mask(kPadA750GpuContextSpi, false);
    return 0;
}
static constexpr unsigned kPadA750SqePayloadBytes = PAD_A750_SQE_BYTES - sizeof(uint32_t);
static constexpr unsigned kPadA750SqeMapBytes = (kPadA750SqePayloadBytes + kPadA750GpuPage - 1) & ~(kPadA750GpuPage - 1);
// Use the existing A7xx kernel buffer layout, below the programmed OPD2404
// GMEM window. The GPU uses three 4 KiB table levels, independent of XNU.
static constexpr PadA750GmuExtent padA750GpuExtents[] = {
    {0x100000, kPadA750SqeMapBytes, true},
    {0x200000, 0x8000, false}, // command ring
    {0x300000, 0x1000, false}, // RPTR and fence
    {0x301000, 0x1000, false}, // power-up register list
    {0x302000, 0x1000, false}, // scratch
};
static constexpr ArmSmmu4KStream padA750GpuStreams[] = {{0, 0}, {1, 1}};
static constexpr unsigned kPadA750GpuStreamCount = sizeof(padA750GpuStreams) / sizeof(padA750GpuStreams[0]);
static PadA750GmuBuffer padA750GpuBuffers[sizeof(padA750GpuExtents) / sizeof(padA750GpuExtents[0])];
static constexpr size_t kPadA750GpuRangeCapacity = [] {
    size_t pages = 0;
    for (const auto &extent : padA750GpuExtents)
        pages += padA750CpuCapacity(extent.bytes) / kPadA750CpuPage;
    return pages;
}();
static ArmSmmu4KRange padA750GpuRanges[kPadA750GpuRangeCapacity];
static size_t padA750GpuRangeCount;

// A GPU VM exclusively owns the backing CPU pages, including every unused
// table slot. The SMMU consumes a separate 4 KiB table in each used slot.
class PadA750TablePages {
    struct Page {
        PadA750GmuBuffer buffer;
        unsigned used = 0;
        Page *next = nullptr;
    };

    Page *head_ = nullptr;
    size_t pages_ = 0;

    static int allocate(void *cookie, uint64_t *physical, volatile uint64_t **mapping)
    {
        auto &tables = *static_cast<PadA750TablePages *>(cookie);
        auto *page = tables.head_;
        if (!page || page->used == kPadA750CpuPage / kPadA750GpuPage) {
            page = new Page;
            if (!page)
                return 1;
            if (padAllocateA750GmuBuffer(page->buffer, kPadA750CpuPage, true, false)) {
                delete page;
                return 1;
            }
            page->next = tables.head_;
            tables.head_ = page;
        }
        const size_t offset = page->used++ * kPadA750GpuPage;
        ++tables.pages_;
        *physical = page->buffer.physical + offset;
        *mapping = reinterpret_cast<uint64_t *>(static_cast<uint8_t *>(page->buffer.cpu) + offset);
        return 0;
    }

    static volatile uint64_t *find(void *cookie, uint64_t physical)
    {
        const auto &tables = *static_cast<const PadA750TablePages *>(cookie);
        if (physical & (kPadA750GpuPage - 1))
            return nullptr;
        for (auto *page = tables.head_; page; page = page->next) {
            if (physical >= page->buffer.physical &&
                physical - page->buffer.physical < page->used * kPadA750GpuPage)
                return reinterpret_cast<uint64_t *>(static_cast<uint8_t *>(page->buffer.cpu) +
                    (physical - page->buffer.physical));
        }
        return nullptr;
    }

    static int overlaps(void *cookie, uint64_t physical, uint64_t bytes)
    {
        const auto &tables = *static_cast<const PadA750TablePages *>(cookie);
        if (!bytes || physical > UINT64_MAX - bytes)
            return 1;
        for (auto *page = tables.head_; page; page = page->next) {
            if (physical < page->buffer.physical + kPadA750CpuPage && page->buffer.physical < physical + bytes)
                return 1;
        }
        return 0;
    }

    static int publish(void *cookie, volatile uint64_t *mapping, size_t bytes)
    {
        const auto &tables = *static_cast<const PadA750TablePages *>(cookie);
        const auto address = reinterpret_cast<uintptr_t>(mapping);
        if (!address || bytes != kPadA750GpuPage || (address & (kPadA750GpuPage - 1)))
            return 1;
        for (auto *page = tables.head_; page; page = page->next) {
            const auto start = reinterpret_cast<uintptr_t>(page->buffer.cpu);
            if (address >= start && address - start < page->used * kPadA750GpuPage) {
                CleanPoC_DcacheRegion_Force(address, bytes);
                return 0;
            }
        }
        return 1;
    }

public:
    constexpr PadA750TablePages() = default;
    PadA750TablePages(const PadA750TablePages &) = delete;
    PadA750TablePages &operator=(const PadA750TablePages &) = delete;

    const ArmSmmu4KTablePages provider{this, allocate, find, overlaps};
    const ArmSmmu4KLiveVisibility visibility{this, publish};

    size_t count() const { return pages_; }

    void releaseInactive()
    {
        while (head_) {
            if (head_->buffer.memory->complete() != kIOReturnSuccess)
                return;
            auto *page = head_;
            head_ = page->next;
            pages_ -= page->used;
            delete page;
        }
    }
};

static PadA750TablePages padA750GpuTables;
static ArmSmmu4KLiveArena padA750GpuArena;
static ArmSmmu4KLiveState padA750GpuTableState;
static ArmSmmu4KContextConfig padA750GpuContextConfig;
static ArmSmmu4KStreamState padA750GpuRoute;

struct PadA750GpuDmaObservation {
    unsigned phase, allocation, imageHash;
    uint32_t status, status3, sqe, irq, actlr;
    ArmSmmu4KProgramResult program;
    ArmSmmu4KStreamResult streams;
    ArmSmmu4KStatus live;
    size_t nativeLeaves;
};

#if defined(XNU_PAD_A750_CLIENT_VM)
static IOReturn padPrepareA750ClientVm(PadA750GpuDmaObservation &seen);
#endif

static IOReturn padProgramA750GpuDma(PadA750GpuDmaObservation &seen)
{
    if (!padA750GmuDmaMap || __atomic_load_n(&padA750GmuDmaPhase, __ATOMIC_ACQUIRE) != 6)
        return kIOReturnNotReady;
    auto &gmu = padA750GmuDevice.io;
    auto &smmu = padA750GmuSmmuIo;
    const uintptr_t base = padA750GmuDmaMap->getVirtualAddress();
    if (gmu.read32(gmu.cookie, ShengGmuGpu, REG_RBBM_STATUS * 4, &seen.status) ||
        gmu.read32(gmu.cookie, ShengGmuGpu, REG_RBBM_STATUS3 * 4, &seen.status3) ||
        gmu.read32(gmu.cookie, ShengGmuGpu, REG_CP_SQE_CNTL * 4, &seen.sqe) ||
        seen.status == UINT32_MAX || seen.status3 == UINT32_MAX || (seen.sqe & 1) ||
        __atomic_load_n(&padA750SmmuGlobalFault, __ATOMIC_ACQUIRE))
        return kIOReturnNotReady;
    // Linux v7.0 describes both non-secure GPU streams for this chip and
    // assigns them to the same bank. The secure SID 2 stays faulted.
    if (ArmSmmu4KCheckFaultedStreams(&smmu, padA750GpuStreams, kPadA750GpuStreamCount, 0, &seen.streams) !=
        ArmSmmu4KSuccess)
        return kIOReturnBusy;
    uint8_t digest[sizeof(pad_a750_sqe_sha256)];
    if (pad_a750_sqe_image_size != PAD_A750_SQE_BYTES)
        return kIOReturnBadArgument;
    NativeAdrenoSha256::hash(pad_a750_sqe_image, pad_a750_sqe_image_size, digest);
    if (memcmp(digest, pad_a750_sqe_sha256, sizeof(digest)))
        return kIOReturnBadArgument;
    seen.imageHash = 1;
#if defined(XNU_PAD_A750_CLIENT_VM)
    unsigned clientVm = 0;
    if (PE_parse_boot_argn("gpu-power", &clientVm, sizeof(clientVm)) && clientVm >= 9)
        return padPrepareA750ClientVm(seen);
#endif

    seen.phase = 1;
    IOReturn status = kIOReturnSuccess;
    size_t count = 0;
    for (size_t index = 0; !status && index < sizeof(padA750GpuExtents) / sizeof(padA750GpuExtents[0]); ++index) {
        auto &buffer = padA750GpuBuffers[index];
        const auto &extent = padA750GpuExtents[index];
        seen.allocation = static_cast<unsigned>(index + 1);
        status = padAllocateA750GmuBuffer(buffer, extent.bytes, false, !extent.executable);
        const unsigned access = ArmSmmu4KRead | (extent.executable ? ArmSmmu4KExecute : ArmSmmu4KWrite);
        if (!status)
            status = padDescribeA750DmaExtent(buffer, extent, access, padA750GpuRanges, count);
    }
    if (status)
        return status;
    auto &sqe = padA750GpuBuffers[0];
    // The original GPU loader skips the image's initial version dword.
    memcpy(sqe.cpu, pad_a750_sqe_image + sizeof(uint32_t), kPadA750SqePayloadBytes);
    CleanPoC_DcacheRegion_Force(reinterpret_cast<vm_offset_t>(sqe.cpu), padA750CpuCapacity(kPadA750SqeMapBytes));

    seen.phase = 2;
    // The raw ID2 advertises an input capability of 48 bits. The original
    // OPD2404 GPU SMMU node has qcom,use-3-lvl-tables; stock AArch64 S1 uses
    // min(ias, 39) for that node. ID2.OAS gives a 36-bit output.
    constexpr uint64_t aperture = 1ull << 39;
    uint64_t root;
    volatile uint64_t *rootMapping;
    const auto &provider = padA750GpuTables.provider;
    const auto &visibility = padA750GpuTables.visibility;
    if (provider.allocate(provider.cookie, &root, &rootMapping))
        return kIOReturnNoResources;
    padA750GpuArena = {{39, 36, root, aperture / kPadA750GpuPage}, 0, aperture, 0, &provider, nullptr, 0};
    seen.live = ArmSmmu4KLivePrepare(&padA750GpuArena, &padA750GpuTableState);
    if (seen.live != ArmSmmu4KSuccess || visibility.publish_table_page(visibility.cookie, rootMapping, kPadA750GpuPage))
        return kIOReturnIOError;
    void *const cookie = reinterpret_cast<void *>(base);
    status = armcpu_spi_attach(kPadA750GpuContextSpi, false, [](void *opaque) {
        padA750SmmuFault(reinterpret_cast<uintptr_t>(opaque), kPadA750GpuSctlr + 0x58, 0xc00001fe,
            &padA750GpuContextFault, kPadA750GpuContextSpi);
    }, cookie, &seen.irq, nullptr);
    if (status || (seen.irq & 7) != 3)
        return status ? status : kIOReturnNotReady;

    seen.phase = 3;
    padA750GpuContextConfig = {&padA750GpuArena.config, nullptr, &padA750GpuTableState.tables, nullptr,
        0x4c017e18, 0x00005511, 2, 1, 0, 1, 0};
    if (ArmSmmu4KProgramDisabledContext(&smmu, 0, &padA750GpuContextConfig, 1000, &seen.program))
        return kIOReturnIOError;
    write32(base, kPadA750GpuSctlr + 4, 0x32b);
    __asm__ volatile("dsb sy" ::: "memory");
    seen.actlr = read32(base, kPadA750GpuSctlr + 4);
    ArmSmmu4KProgramResult invalidated{};
    if (seen.actlr != 0x32b ||
        ArmSmmu4KInvalidateAllOwnedContext(&smmu, 0, &padA750GpuContextConfig, 1000, &invalidated))
        return kIOReturnIOError;
    // Both streams are still faulted. Publish all SQE and ring leaf mappings
    // in one audited update before any GPU master can read those pages.
    const ArmSmmu4KLiveRegion lower{&padA750GpuArena, &padA750GpuTableState, nullptr, 0};
    ArmSmmu4KLiveResult mapped{};
    seen.live = ArmSmmu4KLiveUpdateContextBatch(&smmu, 0, &padA750GpuContextConfig, &lower, nullptr, 0,
        &visibility, padA750GpuRanges, count, 1, 1000, &mapped);
    if (seen.live != ArmSmmu4KSuccess ||
        ArmSmmu4KAttachStreams(&smmu, &padA750GpuRoute, padA750GpuStreams, kPadA750GpuStreamCount, 0,
            &padA750GpuContextConfig, &seen.streams))
        return kIOReturnIOError;
    padA750GpuRangeCount = count;
    seen.phase = 4;
    return kIOReturnSuccess;
}

static IOReturn padPrepareA750GpuDma()
{
    PadA750GpuDmaObservation seen{};
    const IOReturn status = padProgramA750GpuDma(seen);
    if (status && seen.phase < 3) {
        for (auto &buffer : padA750GpuBuffers) {
            if (buffer.memory && buffer.memory->complete() == kIOReturnSuccess)
                buffer = {};
        }
        padA750GpuTables.releaseInactive();
    }
    snprintf(padA750GpuDmaReport, sizeof(padA750GpuDmaReport),
        "OPD2404 A750 GPU-DMA: result=%08x phase=%u alloc=%u hash=%u rbbm=%08x status3=%08x sqe=%08x "
        "irq=%08x actlr=%08x program=%u:%u route=%u:%u:%u tcr=%08x ttbr0=%llx leaves=%zu tables=%zu live=%u\n",
        static_cast<unsigned>(status), seen.phase, seen.allocation, seen.imageHash,
        seen.status, seen.status3, seen.sqe, seen.irq, seen.actlr,
        seen.program.phase, seen.program.writes, seen.streams.phase, seen.streams.writes, seen.streams.streams_verified,
        seen.program.readback.tcr, static_cast<unsigned long long>(seen.program.readback.ttbr0),
        seen.nativeLeaves ? seen.nativeLeaves : padA750GpuTableState.tables.leaf_pages,
        padA750GpuTables.count(), seen.live);
    __atomic_store_n(&padA750GpuDmaReady, 1, __ATOMIC_RELEASE);
    return status;
}
#endif
