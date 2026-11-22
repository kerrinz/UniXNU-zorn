#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>

struct ZornSmmuSparse4KRange {
    uint64_t iova, physical;
    size_t bytes;
    unsigned permissions = 3, writeback = 0, shareability = 2;
};
constexpr int ZornSmmuSparse4KStateMismatch = 1;
static size_t binaryProbes = 0, linearProbes = 0;

struct ZornGen7DirectVm26 {
    std::vector<ZornSmmuSparse4KRange> storage;
    ZornSmmuSparse4KRange *ranges_;
    size_t lower_count_ = 0, upper_count_ = 0;
    explicit ZornGen7DirectVm26(size_t capacity) : storage(capacity), ranges_(storage.data()) {}
    size_t spanCount() const {return lower_count_ + upper_count_;}
    size_t rangeLowerBound(unsigned, uint64_t) const;
    bool rangeOverlaps(unsigned, uint64_t, size_t) const;
    bool originalOverlap(unsigned, uint64_t, size_t) const;
    int locate(const ZornSmmuSparse4KRange *record, size_t spans, unsigned upper, size_t *out);
    int fail(int code) const {return code;}
    void insert(size_t, unsigned);
    void erase(size_t, size_t, unsigned);
};

#include "methods.inc"

int main()
{
    constexpr uint64_t Page = 4096;
    constexpr uint64_t Upper = UINT64_MAX - (UINT64_C(1) << 32) + 1;
    constexpr uint64_t Last = UINT64_MAX - Page + 1;
    ZornGen7DirectVm26 vm(1024);
    size_t at = 123;
    auto put = [&](unsigned upper, uint64_t iova, size_t pages) {
        assert(!vm.rangeOverlaps(upper, iova, pages * Page));
        for (size_t i = 0; i < pages; ++i)
            vm.ranges_[vm.spanCount() + i] = {iova + i * Page, (i + 1) * Page, Page};
        vm.insert(pages, upper);
    };
    put(1, Last, 1);
    put(0, 12 * Page, 2);
    put(1, Upper, 3);
    put(0, 4 * Page, 2);
    assert(vm.lower_count_ == 4 && vm.upper_count_ == 4 && vm.ranges_[7].iova == Last);
    assert(vm.rangeOverlaps(1, Last - Page, 2 * Page));
    assert(vm.rangeOverlaps(1, Last, Page));
    assert(!vm.rangeOverlaps(1, Last - Page, Page));
    assert(!vm.rangeOverlaps(0, Last, Page));
    assert(vm.locate(&vm.ranges_[3], 2, 0, &at) == ZornSmmuSparse4KStateMismatch);
    assert(vm.locate(&vm.ranges_[4], 1, 0, &at) == ZornSmmuSparse4KStateMismatch);
    auto missing = vm.ranges_[4];
    missing.iova += 8 * Page;
    assert(vm.locate(&missing, 1, 1, &at) == ZornSmmuSparse4KStateMismatch);
    assert(!vm.locate(&vm.ranges_[2], 2, 0, &at) && at == 2);
    vm.erase(at, 2, 0);
    assert(vm.lower_count_ == 2 && vm.ranges_[2].iova == Upper);
    put(0, 8 * Page, 4);

    std::mt19937 random(411);
    for (unsigned i = 0; i < 32768; ++i) {
        const unsigned upper = random() % 2;
        const uint64_t page = 4 + random() % 95;
        const uint64_t iova = (upper ? Upper : 0) + page * Page;
        const size_t span = 1 + random() % 4;
        const bool overlap = vm.rangeOverlaps(upper, iova, span * Page);
        assert(overlap == vm.originalOverlap(upper, iova, span * Page));
        if (!overlap) put(upper, iova, span);
        if (i % 3 == 0 && vm.spanCount()) {
            const size_t slot = random() % vm.spanCount();
            const unsigned region = slot >= vm.lower_count_;
            assert(!vm.locate(&vm.ranges_[slot], 1, region, &at) && at == slot);
            vm.erase(at, 1, region);
        }
        const auto sorted = [](const auto &a, const auto &b) {return a.iova < b.iova;};
        assert(std::is_sorted(vm.ranges_, vm.ranges_ + vm.lower_count_, sorted));
        assert(std::is_sorted(vm.ranges_ + vm.lower_count_, vm.ranges_ + vm.spanCount(), sorted));
    }

    constexpr size_t Split = 131072;
    ZornGen7DirectVm26 full(2 * Split);
    full.lower_count_ = full.upper_count_ = Split;
    for (size_t i = 0; i < Split; ++i) {
        full.ranges_[i] = {2 * i * Page, Page, Page};
        full.ranges_[i + Split] = {Upper + 2 * i * Page, Page, Page};
    }
    binaryProbes = linearProbes = 0;
    for (unsigned i = 0; i < 256; ++i) {
        const unsigned upper = i % 2;
        const uint64_t gap = (upper ? Upper : 0) + (2 * (random() % Split) + 1) * Page;
        assert(!full.originalOverlap(upper, gap, Page));
        assert(!full.rangeOverlaps(upper, gap, Page));
    }
    assert(linearProbes == 256 * 2 * Split && binaryProbes <= 256 * 18);
    std::printf("full range table: %zu v410 slot visits, %zu v411 binary probes\n", linearProbes, binaryProbes);
    std::puts("PASS partition edges, upper-address wrap boundary, and 32768 map/unmap comparisons");
}
