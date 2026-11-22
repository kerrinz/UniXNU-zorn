#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>

using IOReturn = int;
constexpr IOReturn kIOReturnSuccess = 0, kIOReturnNotReady = 1, kIOReturnIOError = 2;
constexpr unsigned ZornSmmuSparse4KWrite = 2, ZornFailureVmCache261 = 1, ZornFailureBackend261 = 2,
                   ZornFailureCache261 = 3, ZornSmmuSparse4KIoError = 4;
constexpr size_t ZornGen7DirectVm26MaxObjects = 4096;
static size_t wordReads, oldVisits;
static uint32_t zorn_direct_coherent_skips[4];
static std::vector<std::array<uint32_t,3>> events;

struct Memory {
    uint32_t id = 0;
    bool external = false, fail = false;
    bool imported() const {return external;}
    size_t bytes() const {return 16384;}
    IOReturn acquireDeviceWrites(size_t offset, size_t length)
    {
        assert(!offset && length == bytes());
        events.push_back({0,id,0});
        return fail ? kIOReturnIOError : kIOReturnSuccess;
    }
};
static bool coherentMapping(unsigned writeback,unsigned shareability)
{return writeback && shareability==3;}
static void zorn_surface_completed246(void *surface,uint32_t fence)
{events.push_back({1,static_cast<Memory *>(surface)->id,fence});}
static void zorn_failure_note261(unsigned quota,uint32_t error,unsigned kind,unsigned stage,uint32_t slot,uint32_t tail)
{
    assert(quota==1 && error==kIOReturnIOError && kind==2 && stage==3 && !tail);
    events.push_back({2,slot,0});
}

struct ZornGen7DirectVm26 {
    struct Mapping {Memory *memory=nullptr;void *surface246=nullptr;unsigned permissions=0,writeback=0,shareability=0;
                    uint64_t handle=0;};
    std::array<Mapping,ZornGen7DirectVm26MaxObjects> records{};
    Mapping *mappings_ = records.data();
    size_t objects_ = 0;
    bool attached_ = true, poisoned_ = false;
    uint64_t next_handle_ = 1;
#include "member.inc"
    struct {
        void erase(uint64_t handle) {assert(handle);}
        void insert(uint64_t handle,uint32_t slot) {assert(handle && slot<ZornGen7DirectVm26MaxObjects);}
    } handle_index_;
    IOReturn fail(unsigned reason) {assert(reason==ZornSmmuSparse4KIoError);poisoned_=true;return kIOReturnIOError;}
    void setWritableImport(size_t slot,const Mapping &mapping);
    size_t nextWritableImport(size_t first) const;
    IOReturn acquireImported();
    void noteSurfaceCompletion246(uint32_t fence);
    IOReturn oldAcquire();
    void oldCompletion(uint32_t fence);
    void publish(Mapping);
    void erase(size_t slot);
    void reset();
};

#include "methods.inc"

int main()
{
    constexpr size_t Capacity = ZornGen7DirectVm26MaxObjects;
    ZornGen7DirectVm26 vm;
    std::array<Memory,Capacity> memories{};
    for (size_t i=0;i<Capacity;++i) {
        auto &entry=memories[i];
        entry.id=uint32_t(i+1);
        entry.external=i==0 || i==63 || i==64 || i==1024 || i==2047 || i==Capacity-1;
        vm.publish({&entry, entry.external ? &entry : nullptr,
                    i==63 ? 1u : 3u, i==1024 ? 1u : 0u, i==1024 ? 3u : 2u});
    }

    auto compare = [&] {
        events.clear();
        zorn_direct_coherent_skips[3]=0;
        const auto old=vm.oldAcquire();
        const auto skips=zorn_direct_coherent_skips[3];
        vm.oldCompletion(91);
        const auto wanted=events;
        const bool poisoned=vm.poisoned_;
        vm.poisoned_=false;
        events.clear();
        zorn_direct_coherent_skips[3]=0;
        assert(vm.acquireImported()==old && vm.poisoned_==poisoned);
        vm.noteSurfaceCompletion246(91);
        assert(zorn_direct_coherent_skips[3]==skips && events==wanted);
        const auto count=events.size();
        vm.noteSurfaceCompletion246(0);
        assert(count==events.size());
        vm.poisoned_=false;
    };
    compare();
    assert(oldVisits==2*Capacity && wordReads<160);
    std::printf("two completion passes: %zu slot visits -> %zu bitmap word reads, five writable imports\n",
                oldVisits,wordReads);
    memories[64].fail=true;
    compare();
    assert(events.back()[0]==2 && events.back()[1]==64);
    memories[64].fail=false;

    vm.erase(1);       // move highest writable slot across many words
    vm.erase(64);      // move an owned tail over a writable import
    vm.erase(vm.objects_ - 1);
    compare();
    std::mt19937 random(413);
    for (unsigned i=0; i<8192; ++i) {
        if (vm.objects_ > 1 && (random()%2 || vm.objects_==Capacity)) vm.erase(random()%vm.objects_);
        else {
            auto &m=memories[random()%memories.size()];
            vm.publish({&m,m.external&&i%3 ? &m : nullptr, i%2 ? 3u : 1u,0,2});
        }
        if (i%8==0) compare();
        size_t indexed=vm.nextWritableImport(0);
        for (size_t slot=0;slot<vm.objects_;++slot) {
            const auto &m=vm.records[slot];
            if (m.memory && m.memory->imported() && (m.permissions&ZornSmmuSparse4KWrite)) {
                assert(indexed==slot);
                indexed=vm.nextWritableImport(indexed+1);
            }
        }
        assert(indexed==vm.objects_);
    }
    vm.reset();
    vm.publish({&memories[2],nullptr,3,0,2});
    compare();
    assert(events.empty());
    std::puts("PASS 8192 lifecycle transitions, packed moves, cache error, coherence and callback order");
}
