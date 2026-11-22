#include <algorithm>
#include <cassert>
#include <cstdint>
#include <vector>
#include <utility>
using IOReturn=int;
enum {kIOReturnSuccess,kIOReturnBadArgument,kIOReturnNotReady,kIOReturnUnsupported,kIOReturnIOError};
struct NativeAdrenoPhysicalSpan {uint64_t offset,physical,bytes;};
struct Memory {
    std::vector<NativeAdrenoPhysicalSpan> records;
    size_t length=0;
    bool wc=true;
    size_t bytes() const {return length;}
    bool writeCombined() const {return wc;}
    auto spans() const {return records.data();}
    size_t spanCount() const {return records.size();}
};
struct Vm {
    struct Mapping {Memory *memory;uint64_t iova;};
    Memory memory;
    Mapping mapping{&memory,0x2000000};
    bool attached_=true, poisoned_=false;
    const Mapping *findAt(uint64_t handle,uint64_t iova) const {
        return handle==1 && iova>=mapping.iova && iova-mapping.iova<memory.bytes()?&mapping:nullptr;
    }
    IOReturn prior(uint64_t,uint64_t,size_t,uint32_t*,uint32_t*,uint32_t*) const;
    IOReturn current(uint64_t,uint64_t,size_t,uint32_t*,uint32_t*,uint32_t*) const;
};
using Chunk=std::pair<uint64_t,size_t>;
std::vector<Chunk> calls;
size_t fail;
int audit(uint64_t physical,size_t bytes,uint32_t *dirty,uint32_t *stale) {
    assert(bytes && !(bytes%64) && bytes<=4096-(physical&4095));
    calls.emplace_back(physical,bytes);++*dirty;*stale+=2;
    return fail && calls.size()==fail;
}
auto zorn_direct_line_audit=&audit;
// ROUTINES
int main() {
    Vm vm;
    for(unsigned i=0;i<257;++i) {
        uint64_t bytes=4096*(1+i%3);
        vm.memory.records.push_back({vm.memory.length,0x20000000+(256-i)*0x8000,bytes});
        vm.memory.length+=bytes;
    }
    auto compare=[&](uint64_t offset,size_t bytes) {
        std::vector<Chunk> reference;
        uint32_t oldCounts[3]{},newCounts[3]{};
        calls.clear();
        auto old=vm.prior(1,vm.mapping.iova+offset,bytes,oldCounts,oldCounts+1,oldCounts+2);
        reference.swap(calls);
        auto current=vm.current(1,vm.mapping.iova+offset,bytes,newCounts,newCounts+1,newCounts+2);
        assert(old==current && reference==calls && std::equal(oldCounts,oldCounts+3,newCounts));
    };
    for(size_t failure:{0,1,3}) {
        fail=failure;
        for(auto &span:vm.memory.records)for(size_t delta:{0,4,60,64,4092})
            for(size_t n:{1,4,65,4096,16384})compare(span.offset+delta,n);
        compare(vm.memory.length-4,256*1024);
        compare(vm.memory.length,4);compare(0,0);
    }
    vm.memory.wc=false;compare(4,8192);
    vm.memory.wc=true;zorn_direct_line_audit=nullptr;compare(4,8192);
}
