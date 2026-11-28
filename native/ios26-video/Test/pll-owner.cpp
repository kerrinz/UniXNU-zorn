/* SPDX-License-Identifier: GPL-2.0-only */
// Real PLL/board methods with synthetic IOKit and allocator boundaries only.
// No native CCF operation, voltage vote or MMIO operation may run here.
#include "resource-fixture.h"
#include "../IrisPllClock26.cpp"
#include <cstdio>
struct OSSymbol:OSObject {
    const char *getCStringNoCopy()const{return "videocc";}
    unsigned getLength()const{return 7;}
    void release()const{const_cast<OSSymbol *>(this)->OSObject::release();}
};
bool missingName=false;
struct IrisTestService:IOService {
    OSSymbol symbol;
    const OSSymbol *copyName(int){if(missingName)return nullptr;symbol.retain();return &symbol;}
};
template<class T> struct IrisTestSharedPtr:OSSharedPtr<T> {
    using OSSharedPtr<T>::OSSharedPtr;
    T *operator->()const{return this->p;}
};
#define IOService IrisTestService
#define OSSharedPtr IrisTestSharedPtr
inline void IORecursiveLockLock(IORecursiveLock *p){assert(p && !p->held);p->held=true;}
inline void IORecursiveLockUnlock(IORecursiveLock *p){assert(p && p->held);p->held=false;}
namespace ZornGen7Clock {
// Return type is a boundary placeholder. Calling this fake backend is fatal.
struct ClockSyncStateResult {};
class NativeClockRoot {
public:
    ClockSyncStateResult syncProviderWithActualHeldGate(const NativeClockFirmwareNode &){std::abort();}
};
}
#include "IrisPllOwnerActual.inc"
#include "../IrisPllClocksStorage26.inc"
using namespace ZornGen7Clock;
struct TestGraph {
    struct {NativeClockFirmwareConsumer gcc,rpmh;} graph;
};
struct TestRpmh {IOService &provider;};
struct TestStorage {
    struct {IORecursiveLock *startup,*clock_prepare;} gates;
    unsigned stage=0;
    struct {bool borrowed=true,retained=false;IOMemoryMap *map;IOService *providers[3];} iris_resources;
    struct {bool ready=true,retained=false,published=false;ZornGen7Rpmh::NativeVddClassVote *vote;} iris_pll_rail;
    IrisPllClocksStorage26 iris_pll_clocks;
    bool native_clock_nodes_ready=true;
    TestGraph *owned_native_clock_graph;
    TestRpmh *owned_rpmh_controller;
    IOService *clock_provider_devices[1],*platform;
};
class ZornGen7DarwinBoardOwner:public OSObject {
public:
    struct Stage {static constexpr unsigned CpuReady=0;};
    TestStorage *storage_;
    unsigned allocations=0,failAt=0;bool allowed=true;
    std::vector<void *> memory;
    explicit ZornGen7DarwinBoardOwner(TestStorage &s):storage_(&s){}
    bool callable()const{return allowed && !storage_->gates.startup->held && !storage_->gates.clock_prepare->held;}
    void *allocate(size_t n,size_t alignment){
        assert(storage_->gates.startup->held && alignment<=alignof(std::max_align_t));
        if(++allocations>1)assert(storage_->iris_pll_rail.published);
        if(allocations==failAt)return nullptr;
        void *p=std::calloc(1,n);memory.push_back(p);return p;
    }
    // Fixture cleanup after the tested owner is inaccessible, not a production
    // teardown claim. Real board allocations belong to its pinned lifetime.
    ~ZornGen7DarwinBoardOwner(){
        auto &p=storage_->iris_pll_clocks;
        for(auto *clock:p.pll)if(clock)clock->~IrisPllClock26();
        if(p.controller)p.controller->~OwnedNativeClockController();
        for(auto *allocation:memory)std::free(allocation);
    }
    IOReturn prepareIrisPllClocks26();
};
#include "../IrisPllClocksOwner26.inc"
void property(IOService &s,const char *key,std::initializer_list<uint32_t> words){
    auto &b=s.properties[key].bytes;b.clear();
    for(auto v:words)for(unsigned i=0;i<4;++i)b.push_back(uint8_t(v>>(i*8)));
}
struct Fixture {
    IOService platform,device,rpmhDevice,gccDevice;
    IORecursiveLock startup,prepare;
    ZornGen7Rpmh::NativeVddClassVote videoClass,gpuClass;
    NativeClockFirmwareNode root{},rpmh{},sleep{},gcc{};
    uint32_t xoArg=0,aoArg=1;
    NativeClockFirmwareSpecifier parents[3]{};
    const char *names[3]{"bi_tcxo","bi_tcxo_ao","sleep_clk"};
    size_t extents[3]{sizeof("bi_tcxo"),sizeof("bi_tcxo_ao"),sizeof("sleep_clk")};
    IOMemoryMap map{nullptr};TestGraph graph{};TestRpmh rpmhController{rpmhDevice};
    TestStorage storage{};ZornGen7DarwinBoardOwner owner{storage};
    Fixture(){
        failure=None;missingName=false;
        device.serviceParent=&platform;
        property(device,"reg",{0xaaf0000,0,0x10000,0});
        property(device,"clocks",{15,0,15,1,9,2,187});
        property(rpmhDevice,"phandle",{15});property(gccDevice,"phandle",{2});
        property(gccDevice,"clocks",{15,0,15,1,9});
        root.full_name="/";root.full_name_extent=sizeof("/");
        sleep.full_name="/soc/clocks/sleep_clk";sleep.full_name_extent=sizeof("/soc/clocks/sleep_clk");
        parents[0]={&rpmh,&xoArg,1};parents[1]={&rpmh,&aoArg,1};parents[2]={&sleep,nullptr,0};
        gcc={&root,ClockPropertyState::Present,ClockPropertyState::Absent,parents,3,names,extents,3,1,&owner,"/gcc",sizeof("/gcc")};
        graph.graph.gcc.node=&gcc;graph.graph.rpmh.node=&rpmh;
        storage.gates={&startup,&prepare};storage.platform=&platform;
        storage.iris_resources.map=&map;storage.iris_resources.providers[0]=&device;
        storage.iris_pll_rail.vote=&videoClass;storage.owned_native_clock_graph=&graph;
        storage.owned_rpmh_controller=&rpmhController;storage.clock_provider_devices[0]=&gccDevice;
    }
    void rejected(){
        assert(owner.prepareIrisPllClocks26()!=kIOReturnSuccess);
        assert(!startup.held && !owner.allocations && !storage.iris_pll_clocks.attempted && !storage.iris_pll_rail.published);
    }
};
int main(){
    {Fixture f;assert(f.owner.prepareIrisPllClocks26()==0);auto &p=f.storage.iris_pll_clocks;
     assert(p.ready && !p.retained && p.attempted && f.owner.allocations==3);
     assert(p.pll[0] && p.pll[1] && p.pll[0]!=p.pll[1]);
     assert(p.clocks[0].provider==&f.rpmh && p.clocks[0].arguments==&f.xoArg);
     assert(p.clocks[1].provider==&f.rpmh && p.clocks[1].arguments==&f.aoArg);
     assert(p.clocks[2].provider==&f.sleep && !p.clocks[2].argument_count);
     assert(p.clocks[3].provider==&f.gcc && p.clocks[3].arguments==&p.iface && p.iface==187);
     assert(p.node.parent==&f.root && p.node.lifetime==&f.owner && p.node.clocks==p.clocks && p.node.clock_count==4);
     assert(p.node.ranges_state==ClockPropertyState::Absent && p.consumer.node==&p.node && p.consumer.lifetime==&f.owner);
     assert(p.controller->bound_node==&p.node && !p.controller->sync_attempted && !p.controller->runtime_pm_enabled);
     assert(f.owner.prepareIrisPllClocks26()==kIOReturnNotReady && f.owner.allocations==3);}
    {Fixture f;property(f.device,"clock-ranges",{});assert(f.owner.prepareIrisPllClocks26()==0);
     assert(f.storage.iris_pll_clocks.node.ranges_state==ClockPropertyState::Present);}
    {Fixture f;f.root.full_name="/wrong";f.root.full_name_extent=sizeof("/wrong");f.rejected();}
    {Fixture f;f.parents[0].provider=&f.sleep;f.rejected();}
    {Fixture f;f.xoArg=1;f.rejected();}
    {Fixture f;f.aoArg=0;f.rejected();}
    {Fixture f;f.names[1]=f.names[0];f.extents[1]=f.extents[0];f.rejected();}
    {Fixture f;f.parents[2].argument_count=1;f.rejected();}
    {Fixture f;f.sleep.full_name="/not-sleep";f.sleep.full_name_extent=sizeof("/not-sleep");f.rejected();}
    {Fixture f;f.device.pm_vars=&f;f.rejected();}
    {Fixture f;f.device.state=1;assert(f.owner.prepareIrisPllClocks26()==0);}
    {Fixture f;f.device.serviceParent=&f.gccDevice;f.rejected();}
    {Fixture f;property(f.device,"reg",{0xaaf0000,1,0x10000,0});f.rejected();}
    for(unsigned cell=0;cell<7;++cell){Fixture f;f.device.properties["clocks"].bytes[4*cell]^=2;f.rejected();}
    {Fixture f;property(f.rpmhDevice,"phandle",{44});f.rejected();}
    {Fixture f;property(f.gccDevice,"phandle",{44});f.rejected();}
    {Fixture f;property(f.gccDevice,"clocks",{15,0,15,1,10});f.rejected();}
    {Fixture f;property(f.gccDevice,"clocks",{15,0,15,1});f.rejected();}
    {Fixture f;property(f.gccDevice,"clocks",{15,0,15,1,9,7});f.rejected();}
    for(auto code:{MapZero,MapOverflow,MapLength,MapAddress,MapCache}){Fixture f;failure=code;f.rejected();}
    {Fixture f;f.storage.iris_resources.borrowed=false;f.rejected();}
    {Fixture f;f.storage.iris_resources.retained=true;f.rejected();}
    {Fixture f;f.storage.iris_pll_rail.published=true;assert(f.owner.prepareIrisPllClocks26()==kIOReturnNotReady);}
    {Fixture f;f.storage.iris_pll_rail.ready=false;f.rejected();}
    for(unsigned allocation=1;allocation<=3;++allocation){Fixture f;f.owner.failAt=allocation;
     assert(f.owner.prepareIrisPllClocks26()==kIOReturnNoMemory);
     auto &p=f.storage.iris_pll_clocks;assert(p.retained && !p.ready && p.attempted && !f.startup.held);
     assert(f.storage.iris_pll_rail.published==(allocation>1));
     assert(bool(p.pll[0])==(allocation==3) && !p.pll[1]);
     assert(f.owner.prepareIrisPllClocks26()==kIOReturnNotReady && f.owner.allocations==allocation);}
    {Fixture f;missingName=true;assert(f.owner.prepareIrisPllClocks26()==kIOReturnNotReady);
     assert(f.storage.iris_pll_clocks.retained && !f.storage.iris_pll_rail.published);}
    assert(!maps && !resources && !opens && !closes);
    puts("PASS PLL board owner: real parent identities, native ADT cross-checks, map/PM rejection, allocation faults, stable owner lifetimes, no CCF/MMIO");
}
