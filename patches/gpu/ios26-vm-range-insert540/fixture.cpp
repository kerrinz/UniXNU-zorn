#include <cassert>
#include <cstdint>
#include <cstring>
#include <vector>

struct ZornSmmuSparse4KRange {
    uint64_t iova, physical, bytes;
    unsigned permissions, writeback, shareability;
};
struct ZornGen7DirectVm26 {
    ZornSmmuSparse4KRange *ranges_;
    size_t lower_count_, upper_count_;
    size_t spanCount() const { return lower_count_ + upper_count_; }
    size_t rangeLowerBound(unsigned, uint64_t) const;
    void previous(size_t, unsigned);
    void candidate(size_t, unsigned);
};
// PRODUCTION

ZornSmmuSparse4KRange range(uint64_t page) {
    return {page * 4096, (page ^ 0xbadc0de) * 4096, 4096,
            unsigned(page % 16), unsigned(page % 2), unsigned(page % 3)};
}
int main() {
    for (size_t low : {0,1,23}) for (size_t high : {0,1,29}) {
        std::vector<ZornSmmuSparse4KRange> existing;
        for (size_t i=0; i<low+high; ++i) existing.push_back(range(128*(i+1)));
        for (unsigned upper : {0,1}) {
            const size_t begin = upper ? low : 0, end = upper ? low+high : low;
            for (size_t at=begin; at<=end; ++at) for (size_t n : {1,2,9,64}) {
                std::vector<ZornSmmuSparse4KRange> added;
                for (size_t j=0; j<n; ++j) added.push_back(range(128*at+j+1));
                auto expected = existing;
                expected.insert(expected.begin()+at, added.begin(), added.end());
                for (auto insert : {&ZornGen7DirectVm26::previous,&ZornGen7DirectVm26::candidate}) {
                    auto working = existing;
                    working.insert(working.end(), added.begin(), added.end());
                    ZornGen7DirectVm26 vm{working.data(),low,high};
                    (vm.*insert)(n,upper);
                    assert(vm.lower_count_ == low+(upper?0:n) && vm.upper_count_ == high+(upper?n:0));
                    for (size_t i=0; i<expected.size(); ++i) {
                        const auto &a=working[i], &b=expected[i];
                        assert(a.iova==b.iova && a.physical==b.physical && a.bytes==b.bytes &&
                               a.permissions==b.permissions && a.writeback==b.writeback && a.shareability==b.shareability);
                    }
                }
            }
        }
    }
}
