// SPDX-License-Identifier: BSD-2-Clause-Patent
#if defined(XNU_PAD_A750_GMU_DMA)
#include "ArmSmmu4KMmio.h"
#include "ArmSmmu4KStreams.h"
#include <IOKit/IOBufferMemoryDescriptor.h>

extern "C" IOReturn armcpu_spi_attach(uint32_t, bool, void (*)(void *), void *, uint32_t *, uint64_t *);
extern "C" IOReturn armcpu_spi_mask(uint32_t, bool);
extern "C" void flush_dcache64(uint64_t, unsigned, int);

static char padA750GmuDmaReport[420];
static unsigned padA750GmuDmaReady, padA750GmuDmaPhase;
static uint32_t padA750SmmuGlobalFault, padA750SmmuContextFault;
#if defined(XNU_PAD_A750_CLIENT_VM)
extern "C" { extern volatile uint32_t native_adreno_global_fault[4]; }
#endif
static uint32_t padA750GmuActlr;
static uint32_t padA750DmaGmuClock, padA750DmaReset, padA750DmaHfi, padA750DmaGmuInit;
static unsigned padA750DmaAllocation, padA750DmaRanges;
static OSSharedPtr<IOMemoryMap> padA750GmuDmaMap;
static constexpr unsigned kPadA750GmuBank = 1;
static constexpr unsigned kPadA750GmuSctlr = 0x21000;
static constexpr unsigned kPadA750GlobalSpi = 705;
static constexpr unsigned kPadA750GmuContextSpi = 710;
static constexpr unsigned kPadA750CpuPage = 16384;
static constexpr unsigned kPadA750GpuPage = 4096;
static constexpr uint64_t kPadA750OutputLimit = 1ull << 36;

struct PadA750GmuBuffer {
    OSSharedPtr<IOBufferMemoryDescriptor> memory;
    OSSharedPtr<IOMemoryMap> mapping;
    uint64_t physical;
    void *cpu;
};

// The original A7xx layout uses the same addresses for the A750. Each GPU
// extent is backed by whole wired CPU pages, including the 0x7000 debug area.
struct PadA750GmuExtent { uint32_t iova, bytes; bool executable; };
static constexpr PadA750GmuExtent padA750GmuExtents[] = {
    {0x00004000, 0x00ffc000, true},
    {0x60000000, 0x00004000, false},
    {0x60004000, 0x00004000, false}, // log
    {0x60008000, 0x00004000, false}, // HFI
    {0x60400000, 0x00007000, false}, // debug
};
static PadA750GmuBuffer padA750GmuBuffers[sizeof(padA750GmuExtents) / sizeof(padA750GmuExtents[0])];
static PadA750GmuBuffer padA750GmuTables;
static ArmSmmu4KMmio padA750GmuSmmuMmio;
static ArmSmmu4KIo padA750GmuSmmuIo;
static ArmSmmu4KConfig padA750GmuTableConfig;
static ArmSmmu4KResult padA750GmuTableResult;
static ArmSmmu4KContextConfig padA750GmuSmmuConfig;
static ArmSmmu4KStreamState padA750GmuSmmuRoute;

static IOReturn padHoldA750GmuReset()
{
    // Mainline Gen3 uses the ordinary GMU offsets in GPU dword units.
    constexpr unsigned kGmuCoreDelta = 0x68000;
    constexpr unsigned kReset = 0x1f800 * 4 - kGmuCoreDelta;
    constexpr unsigned kInitResult = 0x1f81c * 4 - kGmuCoreDelta;
    constexpr unsigned kHfiStatus = 0x1f980 * 4 - kGmuCoreDelta;
    auto core = padMapA750Mmio(0x03d68000, 0x37000, true);
    if (!core)
        return kIOReturnNoResources;
    const uintptr_t address = core->getVirtualAddress();
    padA750DmaReset = read32(address, kReset);
    padA750DmaHfi = read32(address, kHfiStatus);
    padA750DmaGmuInit = read32(address, kInitResult);
    if (padA750DmaReset > 1 || padA750DmaHfi == UINT32_MAX || (padA750DmaHfi & 1) || padA750DmaGmuInit)
        return kIOReturnBusy;
    write32(address, kReset, 1);
    __asm__ volatile("dsb sy" ::: "memory");
    return read32(address, kReset) == 1 ? kIOReturnSuccess : kIOReturnIOError;
}

static constexpr size_t padA750CpuCapacity(size_t bytes)
{
    return (bytes + kPadA750CpuPage - 1) & ~(size_t(kPadA750CpuPage) - 1);
}

static IOReturn padAllocateA750GmuBuffer(PadA750GmuBuffer &buffer, size_t bytes, bool tables, bool writeCombine)
{
    const size_t capacity = padA750CpuCapacity(bytes);
    IOOptionBits options = static_cast<IOOptionBits>(kIODirectionInOut) |
        static_cast<IOOptionBits>(kIOMemoryMapperNone);
    // Keep the payload descriptor unmapped at construction. In this XNU,
    // kIOMemoryMapperNone overlaps the cache field of automatic map options.
    // The explicit CPU mapping below uses only mapping options.
    const IOOptionBits cache = writeCombine ? kIOMapWriteCombineCache : kIOMapDefaultCache;
    OSSharedPtr<IOBufferMemoryDescriptor> memory(tables
        ? IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task,
              options | kIOMemoryPhysicallyContiguous, capacity,
              (kPadA750OutputLimit - 1) & ~(kPadA750CpuPage - 1ull))
        : IOBufferMemoryDescriptor::inTaskWithOptions(nullptr,
              options | kIOMemoryPageable | cache, capacity, kPadA750CpuPage), OSNoRetain);
    if (!memory)
        return kIOReturnNoMemory;
    const IOReturn prepared = memory->prepare();
    if (prepared)
        return prepared;
    OSSharedPtr<IOMemoryMap> mapping(tables ? nullptr :
        memory->createMappingInTask(kernel_task, 0, kIOMapAnywhere | cache), OSNoRetain);
    void *const cpu = tables ? memory->getBytesNoCopy()
        : mapping ? reinterpret_cast<void *>(mapping->getVirtualAddress()) : nullptr;
    IOByteCount contiguous = 0;
    const uint64_t physical = tables ? memory->getPhysicalSegment(0, &contiguous, kIOMemoryMapperNone) : 0;
    if (!cpu || (mapping && mapping->getLength() != capacity) ||
        (reinterpret_cast<uintptr_t>(cpu) & (kPadA750CpuPage - 1)) || (tables &&
        (!physical || (physical & (kPadA750CpuPage - 1)) || contiguous < capacity ||
         physical > kPadA750OutputLimit - capacity))) {
        memory->complete();
        return kIOReturnUnsupported;
    }
    if (writeCombine) {
        // XNU zero-fills the wired pages through a cacheable CPU alias.
        // Drain that alias before writing through the non-cacheable view.
        // A stale dirty line must not overwrite a live HFI header or ring.
        for (size_t offset = 0; offset < capacity; offset += kPadA750CpuPage) {
            IOByteCount segment = 0;
            const uint64_t page = memory->getPhysicalSegment(offset, &segment, kIOMemoryMapperNone);
            if (!page || (page & (kPadA750CpuPage - 1)) || segment < kPadA750CpuPage ||
                page > kPadA750OutputLimit - kPadA750CpuPage) {
                (void)memory->complete();
                return kIOReturnUnsupported;
            }
            flush_dcache64(page, kPadA750CpuPage, 1);
        }
    }
    memset(cpu, 0, capacity);
    if (writeCombine)
        __asm__ volatile("dsb sy" ::: "memory");
    buffer = {memory, mapping, physical, cpu};
    return kIOReturnSuccess;
}

static IOReturn padDescribeA750DmaExtent(const PadA750GmuBuffer &buffer, const PadA750GmuExtent &extent,
    unsigned permissions, ArmSmmu4KRange *ranges, size_t &count)
{
    const size_t first = count;
    for (size_t offset = 0; offset < extent.bytes; offset += kPadA750CpuPage) {
        IOByteCount contiguous = 0;
        const uint64_t physical = buffer.memory->getPhysicalSegment(offset, &contiguous, kIOMemoryMapperNone);
        if (!physical || (physical & (kPadA750CpuPage - 1)) || contiguous < kPadA750CpuPage ||
            physical > kPadA750OutputLimit - kPadA750CpuPage)
            return kIOReturnUnsupported;
        const size_t remaining = extent.bytes - offset;
        const size_t mapped = remaining < kPadA750CpuPage ? remaining : kPadA750CpuPage;
        if (count > first && ranges[count - 1].physical + ranges[count - 1].bytes == physical)
            ranges[count - 1].bytes += mapped;
        else
            ranges[count++] = {extent.iova + offset, physical, mapped, permissions, 0, 2};
    }
    return kIOReturnSuccess;
}

#if defined(XNU_PAD_A750_GRAPHICS)
extern "C" bool native_adreno_fences(uint32_t *, uint32_t *);
#endif
static volatile uint32_t padA750GpuContextFaultCount;
static volatile uint64_t padA750GpuContextFaultFar;
static volatile uint32_t padA750GpuContextFaultSyn0;
static volatile uint32_t padA750GpuContextFaultSyn1;
static volatile uint32_t padA750GpuContextFaultFence;

// Handlers own these two SPIs on this SMMU. Preserve the first fault in the
// persistent Boot trace and acknowledge the hardware's W1C status.
static void padA750SmmuFault(uintptr_t base, unsigned offset, uint32_t mask, uint32_t *record, unsigned spi)
{
    const uint32_t value = read32(base, offset);
    const uint32_t fault = value == UINT32_MAX ? value : value & mask;
    if (!fault)
        return;
#if defined(XNU_PAD_A750_CLIENT_VM)
    if (spi == kPadA750GlobalSpi) {
        __atomic_fetch_add(&native_adreno_global_fault[0], 1, __ATOMIC_RELAXED);
        __atomic_store_n(&native_adreno_global_fault[1], fault, __ATOMIC_RELEASE);
    }
#endif
    uint32_t unset = 0;
    __atomic_compare_exchange_n(record, &unset, fault, false, __ATOMIC_RELEASE, __ATOMIC_RELAXED);
    const uint32_t count = (spi != kPadA750GlobalSpi)
        ? __atomic_add_fetch(&padA750GpuContextFaultCount, 1u, __ATOMIC_RELAXED)
        : 0u;
    if (spi != kPadA750GlobalSpi && count == 1u && fault != UINT32_MAX) {
        // ARM SMMU v2 Stage-1 Context Bank read-only fault syndrome registers relative to CB_FSR (0x58):
        // +0x08 = CB_FAR_LO (0x60), +0x0c = CB_FAR_HI (0x64), +0x10 = CB_FSYNR0 (0x68), +0x14 = CB_FSYNR1 (0x6c).
        const uint64_t farLo = read32(base, offset + 0x08u);
        const uint64_t farHi = read32(base, offset + 0x0cu);
        const uint32_t syn0 = read32(base, offset + 0x10u);
        const uint32_t syn1 = read32(base, offset + 0x14u);
        __atomic_store_n(&padA750GpuContextFaultFar, (farHi << 32) | farLo, __ATOMIC_RELEASE);
        __atomic_store_n(&padA750GpuContextFaultSyn0, syn0, __ATOMIC_RELEASE);
        __atomic_store_n(&padA750GpuContextFaultSyn1, syn1, __ATOMIC_RELEASE);
#if defined(XNU_PAD_A750_GRAPHICS)
        uint32_t sub = 0, done = 0;
        if (native_adreno_fences(&sub, &done)) {
            __atomic_store_n(&padA750GpuContextFaultFence, done + 1u, __ATOMIC_RELEASE);
        }
#endif
    }
    if (fault != UINT32_MAX) {
        write32(base, offset, fault);
        __asm__ volatile("dsb sy" ::: "memory");
    }
    if (fault == UINT32_MAX || count > 256u || (read32(base, offset) & fault))
        armcpu_spi_mask(spi, true);
}

static IOReturn padProgramA750GmuDmaContext(ArmSmmu4KProgramResult &program, ArmSmmu4KStreamResult &route)
{
    uint64_t tcr;
    __asm__ volatile("mrs %0, tcr_el1" : "=r"(tcr));
    if (PAGE_SIZE != kPadA750CpuPage || page_size != kPadA750CpuPage ||
        ((tcr >> 14) & 3) != 2 || ((tcr >> 30) & 3) != 1)
        return kIOReturnUnsupported;
    auto cc = padMapA750Mmio(kPadA750GpuCc, kPadA750GpuCcBytes);
    if (!cc)
        return kIOReturnNoResources;
    padA750DmaGmuClock = read32(cc->getVirtualAddress(), GPB_CC_CX_GMU_CLK);
    if (padA750DmaGmuClock == UINT32_MAX)
        return kIOReturnNotReady;
    if (!(padA750DmaGmuClock & GPB_CBCR_CLK_OFF)) {
        if (!(padA750DmaGmuClock & GPB_CBCR_ENABLE))
            return kIOReturnNotReady;
        const IOReturn reset = padHoldA750GmuReset();
        if (reset)
            return reset;
    }

    auto smmu = padMapA750Mmio(kPadA750SmmuBase, kPadA750SmmuBytes, true);
    if (!smmu)
        return kIOReturnNoResources;
    const uintptr_t base = smmu->getVirtualAddress();
    if (read32(base, 0x20) != 0x4c017e18 || read32(base, 0x24) != 0x40000016 ||
        read32(base, 0x28) != 0x00005511 || read32(base, 0x48) || (read32(base, kPadA750GmuSctlr) & 1))
        return kIOReturnBusy;
    constexpr ArmSmmu4KStream stream{5, 5}; // slot 5 and the board's GMU SID 5
    padA750GmuSmmuMmio = {reinterpret_cast<volatile unsigned char *>(base), kPadA750SmmuBytes};
    auto &io = padA750GmuSmmuIo;
    if (ArmSmmu4KBindMmio(&padA750GmuSmmuMmio, &io) != ArmSmmu4KSuccess ||
        ArmSmmu4KCheckFaultedStreams(&io, &stream, 1, kPadA750GmuBank, &route) != ArmSmmu4KSuccess)
        return kIOReturnBusy;

    __atomic_store_n(&padA750GmuDmaPhase, 1, __ATOMIC_RELEASE);
    // These IOVAs need at most thirteen GPU table pages. Round the table
    // pool to whole native CPU pages and keep the physical pool contiguous.
    constexpr size_t kTableBytes = 0x10000;
    padA750DmaAllocation = 1;
    IOReturn status = padAllocateA750GmuBuffer(padA750GmuTables, kTableBytes, true, false);
    if (status)
        return status;
    size_t rangeCapacity = 0;
    for (const auto &extent : padA750GmuExtents)
        rangeCapacity += padA750CpuCapacity(extent.bytes) / kPadA750CpuPage;
    auto *ranges = static_cast<ArmSmmu4KRange *>(IOMallocData(rangeCapacity * sizeof(ArmSmmu4KRange)));
    padA750DmaAllocation = 2;
    if (!ranges)
        return kIOReturnNoMemory;
    size_t rangeCount = 0;
    size_t leaves = 0;
    for (size_t index = 0; !status && index < sizeof(padA750GmuExtents) / sizeof(padA750GmuExtents[0]); ++index) {
        const auto &extent = padA750GmuExtents[index];
        auto &buffer = padA750GmuBuffers[index];
        padA750DmaAllocation = static_cast<unsigned>(3 + index);
        // The immutable firmware image is CPU-cached and explicitly
        // cleaned at reset release. The continuously shared buffers use WC.
        status = padAllocateA750GmuBuffer(buffer, extent.bytes, false, !extent.executable);
        const unsigned permissions = ArmSmmu4KRead | ArmSmmu4KWrite |
            (extent.executable ? ArmSmmu4KExecute | ArmSmmu4KPrivileged : 0);
        if (!status)
            status = padDescribeA750DmaExtent(buffer, extent, permissions, ranges, rangeCount);
        leaves += extent.bytes / kPadA750GpuPage;
    }
    if (status) {
        IOFreeData(ranges, rangeCapacity * sizeof(ArmSmmu4KRange));
        return status;
    }

    __atomic_store_n(&padA750GmuDmaPhase, 2, __ATOMIC_RELEASE);
    padA750DmaRanges = static_cast<unsigned>(rangeCount);
    padA750GmuTableConfig = {32, 36, padA750GmuTables.physical, leaves};
    const auto built = ArmSmmu4KBuild(&padA750GmuTableConfig, ranges, rangeCount,
        static_cast<uint64_t *>(padA750GmuTables.cpu), kTableBytes / kPadA750GpuPage, &padA750GmuTableResult);
    IOFreeData(ranges, rangeCapacity * sizeof(ArmSmmu4KRange));
    if (built != ArmSmmu4KSuccess)
        return kIOReturnNoResources;
    flush_dcache64(reinterpret_cast<uintptr_t>(padA750GmuTables.cpu), kTableBytes, 0);
    __asm__ volatile("dsb sy" ::: "memory");

    __atomic_store_n(&padA750GmuDmaPhase, 3, __ATOMIC_RELEASE);
    padA750GmuDmaMap = smmu;
    void *const cookie = reinterpret_cast<void *>(base);
    uint32_t globalIrq = 0, bankIrq = 0;
    status = armcpu_spi_attach(kPadA750GlobalSpi, false, [](void *opaque) {
        padA750SmmuFault(reinterpret_cast<uintptr_t>(opaque), 0x48, UINT32_MAX,
            &padA750SmmuGlobalFault, kPadA750GlobalSpi);
    }, cookie, &globalIrq, nullptr);
    if (status || (globalIrq & 7) != 3)
        return status ? status : kIOReturnNotReady;
    status = armcpu_spi_attach(kPadA750GmuContextSpi, false, [](void *opaque) {
        padA750SmmuFault(reinterpret_cast<uintptr_t>(opaque), kPadA750GmuSctlr + 0x58, 0xc00001fe,
            &padA750SmmuContextFault, kPadA750GmuContextSpi);
    }, cookie, &bankIrq, nullptr);
    if (status || (bankIrq & 7) != 3)
        return status ? status : kIOReturnNotReady;

    __atomic_store_n(&padA750GmuDmaPhase, 4, __ATOMIC_RELEASE);
    padA750GmuSmmuConfig = {&padA750GmuTableConfig, nullptr, &padA750GmuTableResult, nullptr,
        0x4c017e18, 0x00005511, 1, 1, 0, 1, 0};
    if (ArmSmmu4KProgramDisabledContext(&io, kPadA750GmuBank, &padA750GmuSmmuConfig, 1000, &program))
        return kIOReturnIOError;

    // The stock qcom,actlr rule matches SID 5 through ID 0 / mask 0x3ff.
    // The OEM driver invalidates the bank after writing its context policy.
    constexpr uint32_t kActlr = 0x32b;
    write32(base, kPadA750GmuSctlr + 4, kActlr);
    __asm__ volatile("dsb sy" ::: "memory");
    padA750GmuActlr = read32(base, kPadA750GmuSctlr + 4);
    ArmSmmu4KProgramResult invalidated{};
    if (padA750GmuActlr != kActlr || ArmSmmu4KInvalidateAllOwnedContext(
            &io, kPadA750GmuBank, &padA750GmuSmmuConfig, 1000, &invalidated))
        return kIOReturnIOError;
    __atomic_store_n(&padA750GmuDmaPhase, 5, __ATOMIC_RELEASE);
    if (ArmSmmu4KAttachStreams(&io, &padA750GmuSmmuRoute, &stream, 1, kPadA750GmuBank, &padA750GmuSmmuConfig, &route))
        return kIOReturnIOError;
    __atomic_store_n(&padA750GmuDmaPhase, 6, __ATOMIC_RELEASE);
    return kIOReturnSuccess;
}

static void padProgramA750GmuDma(int smmuResult)
{
    ArmSmmu4KProgramResult program{};
    ArmSmmu4KStreamResult route{};
    const IOReturn result = smmuResult == 1 ? padProgramA750GmuDmaContext(program, route) : kIOReturnNotReady;
    const unsigned step = __atomic_load_n(&padA750GmuDmaPhase, __ATOMIC_ACQUIRE);
    if (result && step < 4) {
        for (auto &buffer : padA750GmuBuffers) {
            if (buffer.memory && buffer.memory->complete() == kIOReturnSuccess)
                buffer = {};
        }
        if (padA750GmuTables.memory && padA750GmuTables.memory->complete() == kIOReturnSuccess)
            padA750GmuTables = {};
    }
    snprintf(padA750GmuDmaReport, sizeof(padA750GmuDmaReport),
        "OPD2404 A750 GMU-DMA: result=%08x step=%u program=%u:%u route=%u:%u sctlr=%08x tcr=%08x "
        "ttbr0=%llx tables=%lu leaves=%lu actlr=%08x s2cr_validated=%u gmu=%08x reset_before=%08x hfi=%08x init=%08x "
        "alloc=%u ranges=%u\n",
        static_cast<unsigned>(result), step,
        program.phase, program.writes, route.phase, route.writes, program.readback.sctlr, program.readback.tcr,
        static_cast<unsigned long long>(program.readback.ttbr0), padA750GmuTableResult.table_pages,
        padA750GmuTableResult.leaf_pages, padA750GmuActlr, route.streams_verified,
        padA750DmaGmuClock, padA750DmaReset, padA750DmaHfi, padA750DmaGmuInit, padA750DmaAllocation, padA750DmaRanges);
    __atomic_store_n(&padA750GmuDmaReady, 1, __ATOMIC_RELEASE);
}
#endif
