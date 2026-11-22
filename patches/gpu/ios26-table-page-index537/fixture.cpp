#include <cassert>
#include <cstddef>
#include <cstdint>
#include <vector>
constexpr int kIOReturnSuccess=0;
struct Page {
    Page *next=nullptr,*physicalNext=nullptr,*mappingNext=nullptr;
    uint64_t physical=0,mapping=0,owned_bytes=0;
    bool held=false,published=false;
    struct Memory {
        unsigned calls=0;
        int result=0;
        int publishForDevice(unsigned offset,unsigned bytes,bool write) {
            assert(!offset && bytes==4096 && !write); ++calls; return result;
        }
    } memory;
};
bool overlap(uint64_t a,uint64_t bytes,uint64_t b,uint64_t other) {
    return a<b+other && b<a+bytes;
}
struct ZornGen7SmmuTablePages26 {
    struct Storage {
        Page *pages=nullptr;
        bool stopped=false,busy=false;
        int last_native=0;
        // INDEX
    } data;
    Storage *storage_=&data;
    bool provider() const {return !data.stopped && !data.busy && data.pages;}
    bool quarantined() const {return data.stopped;}
    static volatile uint64_t *find(void*,uint64_t);
    static int publish(void*,volatile uint64_t*,size_t);
    static int overlaps(void*,uint64_t,uint64_t);
    bool overlaps(uint64_t,size_t) const;
};
// LOOKUPS
int main() {
    ZornGen7SmmuTablePages26 owner;
    std::vector<Page> pages(320);
    uint64_t base=UINT64_C(1)<<38;
    for (size_t i=0;i<pages.size();++i) {
        auto &p=pages[i];
        p.owned_bytes=(i%3)?4096:16384;
        p.physical=base+i*0x8000+(i%3)*4096;
        p.mapping=base*2+(pages.size()-i)*0x8000+(i%3)*4096;
        p.held=p.published=true;
        p.next=owner.data.pages;owner.data.pages=&p;owner.data.indexPage(&p);
    }
    auto check=[&](uint64_t addr,size_t n){
        bool expected=addr>UINT64_MAX-n;
        if(n && !expected)for(const auto &p:pages)expected|=overlap(addr,n,p.physical,p.owned_bytes);
        assert(owner.overlaps(addr,n)==expected);
        assert(bool(owner.overlaps(&owner,addr,n))==expected);
    };
    for(auto &p:pages) {
        auto *pointer=reinterpret_cast<volatile uint64_t*>(p.mapping);
        assert(owner.find(&owner,p.physical)==pointer && !owner.find(&owner,p.physical+4095));
        assert(!owner.publish(&owner,pointer,4096) && p.memory.calls==1);
        assert(owner.publish(&owner,pointer+1,4096) && owner.publish(&owner,pointer,16384));
        for(auto delta:{-1,0,4095,4096,16383,16384})
            for(size_t n:{0,1,2,4096,16384,65536,262144})check(p.physical+delta,n);
    }
    check(UINT64_MAX,0);check(UINT64_MAX,1);check(0,UINT64_MAX);
    auto &last=pages.back();last.held=false;
    assert(!owner.find(&owner,last.physical));check(last.physical,last.owned_bytes);
    last.held=true;last.memory.result=1;
    assert(owner.publish(&owner,reinterpret_cast<volatile uint64_t*>(last.mapping),4096));
    assert(owner.data.stopped && !owner.find(&owner,last.physical) && owner.overlaps(0,0));
}
