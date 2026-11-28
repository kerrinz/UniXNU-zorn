/* SPDX-License-Identifier: GPL-2.0-only */
#include "resource-fixture.h"
#include "../IrisDividerClock26.cpp"
#include <cstdio>
#include <type_traits>
void IORecursiveLockLock(IORecursiveLock *p){assert(p && !p->held);p->held=true;}
void IORecursiveLockUnlock(IORecursiveLock *p){assert(p && p->held);p->held=false;}
using namespace ZornGen7Clock;
IORecursiveLock *startup,*prepare;std::vector<std::string> events;
unsigned coreCalls=0,readyCalls=0,coreFail=0,readyFail=0;bool unknown=false;
namespace ZornGen7Clock {
class NativeClockRoot {
public:
    static void check(NativeClockHardware &hw,NativeClockHardware &parent,const volatile bool *pm,const volatile bool *sync){
        auto &init=*hw.init_;auto &provider=*init.provider;auto &d=*provider.divider;
        assert(init.flags==4 && init.num_parents==1 && init.parent_hws_capacity==1 && init.parent_hws[0]==&parent);
        assert(!init.parent_names && !init.parent_data && init.runtime_pm_enabled==pm && init.provider_has_sync_state==sync);
        assert(!provider.vdd && !provider.rate_hooks && !provider.rcg_rate && !provider.atomic.rcg && !provider.atomic.pll);
        assert(provider.controller.mapped==reinterpret_cast<void *>(0x100000) && provider.controller.bytes==0x10000);
        assert(d.gpucc_.mapped==provider.controller.mapped && d.gpucc_.bytes==provider.controller.bytes && d.gate_==prepare);
        assert(d.device_pm_enabled_==pm && d.source_==nativeDividerSource(init.ops->rate));
        assert(!std::strcmp(init.name.bytes,readOnlyDividerName(d.source_)) && init.name.extent==std::strlen(init.name.bytes)+1);
    }
    ClockCoreFactoryResult registerActual(NativeClockHardware &hw,OSObject &){
        assert(startup->held && prepare->held && hw.init_);++coreCalls;
        events.push_back(std::string("register:")+hw.init_->name.bytes);
        ClockCoreFactoryResult r{};r.source_return_available=!(coreCalls==coreFail && unknown);
        r.source_return=coreCalls==coreFail?-5:0;r.core_initialized=r.source_return_available && !r.source_return;return r;
    }
    bool actualCoreReady(NativeClockHardware &hw,const char *name,size_t bytes,NativeRateOps ops){
        assert(startup->held && prepare->held && bytes==std::strlen(name)+1);++readyCalls;
        if(hw.init_)assert(hw.init_->ops->rate==ops && !std::strcmp(hw.init_->name.bytes,name));
        events.push_back(std::string("ready:")+name);return readyCalls!=readyFail;
    }
};
}
#include "../IrisDividerClocksStorage26.inc"
struct TestRcg {NativeClockHardware hardware_{nullptr};};
struct IrisRcgClocksStorage26 {enum Phase {Prepared,Registered,Retained};Phase phase=Prepared;TestRcg *clocks[5]{};};
struct IrisInterfaceStorage26 {enum Phase {Enabled,Retained};Phase phase=Enabled;};
struct IrisClockProbeStorage26 {enum Phase {ParentsRegistered,Retained};Phase phase=ParentsRegistered;};
struct TestController {bool runtime_pm_enabled=false,provider_has_sync_state=true;};
struct Storage {
    struct {IORecursiveLock *startup,*clock_prepare;} gates;
    unsigned stage=0;NativeClockRoot *clocks;
    struct {bool borrowed=true,retained=false;IOMemoryMap *map;} iris_resources;
    struct {bool ready=true,retained=false,busy=false;} iris_supplies;
    struct Rail {bool retained=false;};Rail iris_pll_rail;struct {Rail rail;} iris_mmcx_rail;
    struct {bool ready=true,retained=false;TestController *controller;NativeClockFirmwareConsumer consumer;} iris_pll_clocks;
    IrisRcgClocksStorage26 iris_rcg_clocks;IrisInterfaceStorage26 iris_interface;IrisClockProbeStorage26 iris_clock_probe;
    IrisDividerClocksStorage26 iris_divider_clocks;
};
class ZornGen7DarwinBoardOwner:public OSObject {
public:
    struct Stage {static constexpr unsigned CpuReady=0;};Storage *storage_;
    unsigned allocations=0,failAt=0;bool allowed=true;std::vector<void *> memory;
    explicit ZornGen7DarwinBoardOwner(Storage &s):storage_(&s){}
    bool callable(){return allowed && !startup->held && !prepare->held;}
    void *allocate(size_t n,size_t alignment){
        assert(startup->held && !prepare->held && alignment<=alignof(std::max_align_t));
        if(++allocations==failAt)return nullptr;void *p=std::calloc(1,n);memory.push_back(p);return p;
    }
    void inspect(){
        auto &s=*storage_;
        for(unsigned i=0;i<4;++i){auto &p=*s.iris_divider_clocks.clocks[i];
            NativeClockRoot::check(p.hardware_,s.iris_rcg_clocks.clocks[i<2?1:2]->hardware_,
                &s.iris_pll_clocks.controller->runtime_pm_enabled,&s.iris_pll_clocks.controller->provider_has_sync_state);
            assert(p.init_.firmware_consumer==&s.iris_pll_clocks.consumer);
        }
    }
    ~ZornGen7DarwinBoardOwner(){
        for(auto *p:storage_->iris_divider_clocks.clocks)if(p)p->~IrisDividerClock26();
        for(auto *p:memory)std::free(p);
    }
#include "../IrisDividerClocksMethods26.inc"
};
#include "../IrisDividerClocksOwner26.inc"
struct Fixture {
    IORecursiveLock start,gate;NativeClockRoot root;IOMemoryMap map{nullptr};TestRcg mvs0,mvs1;TestController controller;
    Storage s{};ZornGen7DarwinBoardOwner owner{s};
    Fixture(){failure=None;coreCalls=readyCalls=coreFail=readyFail=0;unknown=false;events.clear();
        startup=&start;prepare=&gate;s.gates={&start,&gate};s.clocks=&root;s.iris_resources.map=&map;
        s.iris_pll_clocks.controller=&controller;s.iris_rcg_clocks.clocks[1]=&mvs0;s.iris_rcg_clocks.clocks[2]=&mvs1;}
    void prepared(){assert(!owner.prepareIrisDividerClocks26() && owner.allocations==4 && events.empty());owner.inspect();
        assert(s.iris_divider_clocks.phase==IrisDividerClocksStorage26::Prepared && !start.held && !gate.held);}
    void registeredParents(){prepared();s.iris_rcg_clocks.phase=IrisRcgClocksStorage26::Registered;}
    void rejected(){assert(owner.prepareIrisDividerClocks26()!=0 && !owner.allocations && events.empty() && !start.held && !gate.held);}
};
int main(){
    using P=IrisDividerClocksStorage26;std::vector<std::string> expected;
    {Fixture f;f.registeredParents();int32_t raw;assert(!f.owner.registerIrisDividerClocks26(raw) && !raw);
     assert(coreCalls==4 && readyCalls==6 && f.s.iris_divider_clocks.phase==P::Registered);expected=events;
     assert(f.owner.registerIrisDividerClocks26(raw)!=0 && events==expected);
     f.controller.runtime_pm_enabled=true;f.controller.provider_has_sync_state=false;f.owner.inspect();}
    for(unsigned i=1;i<=4;++i)for(bool unavailable:{false,true}){Fixture f;f.registeredParents();coreFail=i;unknown=unavailable;int32_t raw;
        assert(f.owner.registerIrisDividerClocks26(raw)!=0 && raw==(unavailable?INT32_MIN:-5) && coreCalls==i);
        assert(f.s.iris_divider_clocks.phase==P::Retained && f.s.iris_rcg_clocks.phase==IrisRcgClocksStorage26::Retained);
        assert(f.s.iris_interface.phase==IrisInterfaceStorage26::Retained && !f.start.held && !f.gate.held);
        assert(std::equal(events.begin(),events.end(),expected.begin()));auto saved=events;
        assert(f.owner.registerIrisDividerClocks26(raw)!=0 && events==saved);}
    for(unsigned i=1;i<=6;++i){Fixture f;f.registeredParents();readyFail=i;int32_t raw;
        assert(f.owner.registerIrisDividerClocks26(raw)!=0 && readyCalls==i && f.s.iris_divider_clocks.phase==P::Retained);
        assert(std::equal(events.begin(),events.end(),expected.begin()) && !f.start.held && !f.gate.held);}
    for(unsigned i=1;i<=4;++i){Fixture f;f.owner.failAt=i;assert(f.owner.prepareIrisDividerClocks26()==kIOReturnNoMemory);
        assert(f.s.iris_divider_clocks.phase==P::Retained && f.owner.allocations==i && events.empty());
        assert(f.owner.prepareIrisDividerClocks26()!=0 && f.owner.allocations==i);}
    for(auto code:{MapZero,MapOverflow,MapLength,MapAddress,MapCache}){Fixture f;failure=code;f.rejected();}
    {Fixture f;f.owner.allowed=false;f.rejected();}
    {Fixture f;f.controller.runtime_pm_enabled=true;f.rejected();}
    {Fixture f;f.s.iris_resources.borrowed=false;f.rejected();}
    {Fixture f;f.s.iris_supplies.busy=true;f.rejected();}
    {Fixture f;f.s.iris_rcg_clocks.clocks[1]=nullptr;f.rejected();}
    {Fixture f;f.s.iris_rcg_clocks.phase=IrisRcgClocksStorage26::Retained;f.rejected();}
    {Fixture f;f.prepared();int32_t raw;assert(f.owner.registerIrisDividerClocks26(raw)!=0 && events.empty() && raw==INT32_MIN);}
    static_assert(!std::is_copy_constructible<IrisDividerClock26>::value);
    assert(!maps && !resources && !opens && !closes);
    puts("PASS actual divider constructor/objects/board: source parents, stable PM/map aliases, registration ordering,fault retention and no replay; synthetic CCF boundary");
}
