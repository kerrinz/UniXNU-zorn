#include <array>
#include <cassert>
#include <cstdio>
#include <vector>

static size_t indexProbes = 0, linearVisits = 0;
#include "index.h"

using IOReturn = int;
constexpr int kIOReturnSuccess = 0, kIOReturnBadArgument = 1, kIOReturnNotReady = 2,
              kIOReturnUnsupported = 3, kIOReturnIOError = 4;
constexpr size_t Slots = 4096;
constexpr uint64_t Start = 0x50000000;
constexpr uint64_t Spacing = 0x4000;

struct NativeAdrenoPhysicalSpan {size_t offset, bytes; uint64_t physical;};
struct Memory {
    bool wc = true, cpuMapping = true;
    std::array<uint32_t, 2048> words{};
    NativeAdrenoPhysicalSpan segments[2]{{0, 4096, 0xa000}, {4096, 4096, 0x2c000}};
    size_t bytes() const {return words.size() * sizeof(uint32_t);}
    const uint32_t *mapping() const {return cpuMapping ? words.data() : nullptr;}
    size_t spanCount() const {return 2;}
    const NativeAdrenoPhysicalSpan *spans() const {return segments;}
    bool writeCombined() const {return wc;}
};

static std::vector<std::array<uint64_t, 3>> visits;
static bool failAudit = false;
static int sampleDram(uint64_t pa, uint32_t *value)
{
    visits.push_back({0, pa, 4});
    *value = 12;
    return 0;
}
static int sampleCached(uint64_t pa, uint32_t *value)
{
    visits.push_back({1, pa, 4});
    *value = 13;
    return 0;
}
static int audit(uint64_t pa, size_t size, uint32_t *dirty, uint32_t *stale)
{
    visits.push_back({2, pa, size});
    if (failAudit && pa == 0x2c000) return -1;
    ++*dirty;
    *stale += 2;
    return 0;
}
static auto zorn_direct_dram_read32 = sampleDram;
static auto zorn_direct_cached_read32 = sampleCached;
static auto zorn_direct_line_audit = audit;

struct ZornGen7DirectVm26 {
    struct Mapping {uint64_t handle, iova; Memory *memory;};
    std::vector<Mapping> storage = std::vector<Mapping>(Slots);
    Mapping *mappings_ = storage.data();
    size_t objects_ = Slots;
    bool attached_ = true, poisoned_ = false;
    NativeAdrenoHandleIndex<Slots> handle_index_;
    Mapping *find(uint64_t handle) const;
    const Mapping *findAt(uint64_t handle, uint64_t iova) const;
    IOReturn sampleWord(uint64_t, uint64_t, uint32_t *, uint32_t *) const;
    IOReturn auditRange(uint64_t, uint64_t, size_t, uint32_t *, uint32_t *, uint32_t *) const;
    IOReturn peekWords(uint64_t, uint64_t, uint32_t *, size_t) const;
    IOReturn sampleWordLinear(uint64_t, uint32_t *, uint32_t *) const;
    IOReturn auditRangeLinear(uint64_t, size_t, uint32_t *, uint32_t *, uint32_t *) const;
    IOReturn peekWordsLinear(uint64_t, uint32_t *, size_t) const;
    ~ZornGen7DirectVm26() {handle_index_.release();}
};

#include "methods.inc"

int main()
{
    ZornGen7DirectVm26 vm;
    Memory memory;
    for (size_t i = 0; i < memory.words.size(); ++i)
        memory.words[i] = uint32_t(41 * i + 1);
    assert(vm.handle_index_.allocate());
    for (size_t i = 0; i < Slots; ++i) {
        vm.mappings_[i] = {i + 1, Start + i * Spacing, &memory};
        vm.handle_index_.insert(i + 1, uint32_t(i));
    }
    for (const auto &m : vm.storage) {
        std::array<uint32_t, 28> a{}, b{};
        assert(!vm.peekWordsLinear(m.iova + 56, a.data(), a.size()));
        assert(!vm.peekWords(m.handle, m.iova + 56, b.data(), b.size()));
        assert(a == b && a.front() == memory.words[14]);
    }
    assert(linearVisits == Slots * (Slots + 1) / 2 && indexProbes < linearVisits / 100);
    std::printf("full mapping sweep: %zu linear slot visits, %zu hash probes\n", linearVisits, indexProbes);

    const uint64_t endMapping = vm.storage.back().iova;
    uint32_t priorCache, priorDram, currentCache, currentDram;
    assert(!vm.sampleWordLinear(endMapping + 4160, &priorCache, &priorDram));
    const auto oldReads = visits;
    visits.clear();
    assert(!vm.sampleWord(Slots, endMapping + 4160, &currentCache, &currentDram));
    assert(currentDram == priorDram && currentCache == priorCache && visits == oldReads);
    assert((visits == decltype(visits){{0, 0x2c040, 4}, {1, 0x2c040, 4}}));

    for (const bool fail : {false, true}) {
        failAudit = fail;
        uint32_t oldLines = 1, oldDirty = 2, oldStale = 3;
        uint32_t newLines = 1, newDirty = 2, newStale = 3;
        visits.clear();
        const auto previous = vm.auditRangeLinear(endMapping + 4080, 96, &oldLines, &oldDirty, &oldStale);
        const auto oldAudits = visits;
        visits.clear();
        const auto current = vm.auditRange(Slots, endMapping + 4080, 96, &newLines, &newDirty, &newStale);
        assert(previous == current && current == (fail ? kIOReturnIOError : kIOReturnSuccess));
        assert(oldAudits == visits && visits.size() == 2);
        assert(oldLines == newLines && oldDirty == newDirty && oldStale == newStale);
    }

    std::array<uint32_t, 2> tail{2, 3};
    assert(!vm.peekWords(Slots, endMapping + memory.bytes() - 4, tail.data(), tail.size()));
    assert(tail[0] == memory.words.back() && !tail[1]);
    for (const uint64_t invalid : {endMapping - 1, endMapping + memory.bytes(), Start}) {
        assert(vm.peekWords(Slots, invalid, tail.data(), tail.size()) == kIOReturnBadArgument);
        assert(!tail[0] && !tail[1]);
    }
    visits.clear();
    assert(vm.sampleWord(1, endMapping, &currentCache, &currentDram) == kIOReturnBadArgument);
    assert(currentCache == ~0u && currentDram == ~0u && visits.empty());
    uint32_t lines = 0, dirty = 0, stale = 0;
    assert(vm.auditRange(1, endMapping, 64, &lines, &dirty, &stale) == kIOReturnBadArgument);
    assert(vm.auditRange(Slots, UINT64_MAX - 32, 64, &lines, &dirty, &stale) == kIOReturnBadArgument);
    memory.wc = false;
    assert(!vm.auditRange(Slots, endMapping, 64, &lines, &dirty, &stale) && visits.empty());
    zorn_direct_line_audit = nullptr;
    assert(vm.auditRange(Slots, endMapping, 64, &lines, &dirty, &stale) == kIOReturnUnsupported);
    memory.cpuMapping = false;
    assert(vm.peekWords(Slots, endMapping, tail.data(), tail.size()) == kIOReturnBadArgument);
    vm.handle_index_.erase(Slots);
    vm.handle_index_.insert(Slots + 1, Slots - 1);
    vm.mappings_[Slots - 1].handle = Slots + 1;
    assert(!vm.findAt(Slots, endMapping) && vm.findAt(Slots + 1, endMapping));
    vm.poisoned_ = true;
    assert(vm.sampleWord(Slots + 1, endMapping, &currentCache, &currentDram) == kIOReturnNotReady);
    assert(visits.empty());
    std::puts("PASS valid diagnostics, DMA/cache callback order, bounds, stale handles and failure parity");
}
