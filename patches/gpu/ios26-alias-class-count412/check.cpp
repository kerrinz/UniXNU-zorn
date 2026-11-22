#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>
#include "ZornGen7DirectVm26Alias.h"

using IOReturn = int;
constexpr IOReturn kIOReturnSuccess = 0, kIOReturnBadArgument = 1, kIOReturnIOError = 2;
constexpr unsigned ZornSmmuSparse4KPrivileged = 8;
static size_t countScans = 0;
static uint64_t zorn_direct_vm_alias_paths[2];

constexpr size_t Page = 4096;
struct ZornSmmuSparse4KRange {
    uint64_t physical;
    size_t bytes;
    unsigned permissions, writeback, shareability;
};
struct Memory {
    std::vector<ZornSmmuSparse4KRange> physical;
    size_t spanCount() const {return physical.size();}
    const ZornSmmuSparse4KRange *spans() const {return physical.data();}
};
struct Arena {
    uint32_t *alias_scratch = nullptr;
    size_t alias_scratch_entries = 0;
};

struct ZornGen7DirectVm26 {
    size_t capacity_, count = 0;
    std::vector<ZornSmmuSparse4KRange> storage;
    std::vector<uint32_t> scratch;
    ZornSmmuSparse4KRange *ranges_;
    uint32_t *alias_scratch_;
    size_t alias_class_spans_[16]{};
    explicit ZornGen7DirectVm26(size_t capacity) : capacity_(capacity), storage(capacity), scratch(capacity),
        ranges_(storage.data()), alias_scratch_(scratch.data()) {}

    size_t spanCount() const {return count;}
    void rebuildSeeds();
    void reset();
    void commitMap(size_t spans, unsigned permissions, unsigned writeback, unsigned shareability);
    bool commitUnmap(size_t spans, unsigned permissions, unsigned writeback, unsigned shareability);
    IOReturn current(const Memory *, const Arena *, unsigned, unsigned, unsigned) const;
    IOReturn previous(const Memory *, const Arena *, unsigned, unsigned, unsigned) const;
};

#include "methods.inc"

int main()
{
    constexpr size_t MaxSpans = 262144;
    ZornGen7DirectVm26 vm(MaxSpans);
    const Arena arena{};
    const unsigned ordinary = 3, privileged = 3 | ZornSmmuSparse4KPrivileged;
    vm.count = MaxSpans;
    for (size_t i = 0; i < vm.count; ++i) vm.ranges_[i] = {(16+2*i)*Page,Page,ordinary,0,2};
    vm.rebuildSeeds();
    const Memory repeated{{{16*Page,Page,ordinary,0,2}}};
    for (unsigned n = 0; n < 256; ++n) {
        assert(vm.previous(&repeated,&arena,ordinary,0,2) == kIOReturnSuccess);
        assert(vm.current(&repeated,&arena,ordinary,0,2) == kIOReturnSuccess);
    }
    assert(countScans == MaxSpans * 256);
    std::printf("%zu old classification visits for 256 homogeneous checks; new checks read one class counter each\n",
                countScans);
    assert(vm.current(&repeated,&arena,ordinary,1,2) == kIOReturnBadArgument);
    assert(vm.current(&repeated,&arena,privileged,0,2) == kIOReturnBadArgument);
    vm.reset();
    assert(!vm.alias_class_spans_[aliasClass(ordinary,0,2)]);

    vm.count = 1;
    vm.ranges_[0] = {16*Page,Page,ordinary,0,2};
    vm.rebuildSeeds();
    std::mt19937 random(412);
    size_t accepted = 0, rejected = 0, indexed = 0, pairwise = 0;
    for (unsigned test = 0; test < 32768; ++test) {
        const unsigned permissions = random()%2 ? ordinary : privileged;
        const unsigned wb = random()%2, share = 2+random()%2;
        Memory candidate;
        for (unsigned n = 0, count = 1+random()%5; n < count; ++n) {
            const uint64_t pa = (8+random()%160)*Page;
            candidate.physical.push_back({pa,(1+random()%2)*Page,permissions,wb,share});
        }
        vm.alias_scratch_ = test%2 ? vm.scratch.data() : nullptr;
        const auto old = vm.previous(&candidate,&arena,permissions,wb,share);
        const auto indexCount=zorn_direct_vm_alias_paths[0], pairCount=zorn_direct_vm_alias_paths[1];
        const auto live = vm.current(&candidate,&arena,permissions,wb,share);
        indexed += zorn_direct_vm_alias_paths[0] - indexCount;
        pairwise += zorn_direct_vm_alias_paths[1] - pairCount;
        assert(live==old);
        if (live==kIOReturnSuccess && vm.count+candidate.spanCount()<=48) {
            std::memcpy(vm.ranges_+vm.count,candidate.spans(),candidate.spanCount()*sizeof(*vm.ranges_));
            vm.commitMap(candidate.spanCount(),permissions,wb,share);
            vm.count += candidate.spanCount();
            ++accepted;
        } else if (live==kIOReturnBadArgument) ++rejected;
        if (test%3==0 && vm.count>1) {
            const auto at = 1 + random()%(vm.count-1);
            const auto &oldRange = vm.ranges_[at];
            assert(vm.commitUnmap(1,oldRange.permissions,oldRange.writeback,oldRange.shareability));
            vm.ranges_[at]=vm.ranges_[--vm.count];
        }
        std::array<size_t,16> expected{};
        for (size_t i=0;i<vm.count;++i) ++expected[aliasClass(vm.ranges_[i])];
        for (size_t i=0;i<expected.size();++i) assert(vm.alias_class_spans_[i]==expected[i]);
    }
    assert(accepted && rejected && indexed && pairwise);
    assert(!vm.commitUnmap(vm.count+1,ordinary,0,2));
    vm.alias_class_spans_[aliasClass(ordinary,0,2)] = vm.count+1;
    assert(vm.current(&repeated,&arena,ordinary,0,2) == kIOReturnIOError);
    std::printf("32768 alias preflight comparisons; lifecycle accepted=%zu rejected=%zu indexed=%zu pairwise=%zu\n",
                accepted,rejected,indexed,pairwise);
}
