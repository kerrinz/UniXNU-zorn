/* SPDX-License-Identifier: GPL-2.0-only */
#include "resource-fixture.h"
#include "../IrisBranchClock26.cpp"
#include <cstdio>
#include <type_traits>
void IORecursiveLockLock(IORecursiveLock *p){assert(p && !p->held);p->held=true;}
void IORecursiveLockUnlock(IORecursiveLock *p){assert(p && p->held);p->held=false;}
using namespace ZornGen7Clock;
IORecursiveLock *startup,*prepare;std::vector<std::string> events;
unsigned coreCalls=0,readyCalls=0,coreFail=0,readyFail=0;bool unknown=false;
static bool IORecursiveLockHaveLock(IORecursiveLock *lock){return lock->held;}
#define __builtin_arm_rsr64(reg) 0ULL
#include "ProviderNamespace.inc"
#undef __builtin_arm_rsr64
unsigned publishes; bool publishRefused, orphanFailure;
namespace ZornGen7Clock {
class NativeClockRoot {
public:
    NativeClockFirmwareNamespace firmware_;
    struct {struct {IORecursiveLock *prepare_gate;} framework_;bool stopped_=false,pending_=false;} registry_;
    bool stopped_=false;
    static bool span(const void *p,size_t n,size_t bytes,size_t alignment){
        return NativeClockFirmwareNamespace::span(p,n,bytes,alignment);
    }
    explicit NativeClockRoot(IORecursiveLock &gate):firmware_(&gate),registry_{{&gate}}{}
#include "../IrisInterfaceRootMethods26.inc"
    void checkGccSlots(OSObject &owner){
        NativeClockFirmwareNode gcc{},videocc{};gcc.clock_cells=1;gcc.lifetime=&owner;
        NativeClockHardware axi{nullptr};
        NativeClockObservedHardware observed[]{ {188,&axi} };
        uint32_t ahb=187;
        IORecursiveLockLock(registry_.framework_.prepare_gate);
        const uint32_t collision=188;
        assert(firmware_.publishObservedProvider(gcc,observed,1,owner,&collision)==ClockNamespaceAssessment::InputUnavailable);
        assert(firmware_.publishObservedProvider(gcc,observed,1,owner,&ahb)==ClockNamespaceAssessment::RecordPublished);
        for(uint32_t id : {186u,187u,188u,189u}){
            const auto r=firmware_.provider({&gcc,&id,1});
            assert(r.returned==(id==187 || id==188));
            if(r.returned)assert(r.source_status==0 && r.hardware==(id==187?nullptr:&axi));
        }
        IORecursiveLockUnlock(registry_.framework_.prepare_gate);
        const char *names[]={"bi_tcxo","bi_tcxo_ao","sleep_clk","iface"};
        size_t sizes[]={8,11,10,6};
        NativeClockFirmwareSpecifier specs[4]{};specs[3]={&gcc,&ahb,1};
        videocc.full_name="/videocc";videocc.full_name_extent=sizeof("/videocc");videocc.lifetime=&owner;
        videocc.clocks_state=ClockPropertyState::Present;videocc.clocks=specs;videocc.clock_names=names;
        videocc.name_extents=sizes;videocc.name_count=videocc.clock_count=4;
        NativeClockFirmwareConsumer input{};input.lifetime=&owner;input.node=&videocc;input.node_state=ClockPropertyState::Present;
        IORecursiveLockLock(startup);
        assert(irisInterfaceIsAlwaysOn26(input,gcc,startup));
        ahb=188;assert(!irisInterfaceIsAlwaysOn26(input,gcc,startup));
        ahb=187;NativeClockFirmwareNode other=gcc;assert(!irisInterfaceIsAlwaysOn26(input,other,startup));
        IORecursiveLockUnlock(startup);
    }
    void checkLookup(const NativeClockFirmwareNode &node, NativeClockHardware *const *expected,size_t slots){
        for(uint32_t i=0;i<slots+1;++i){
            auto result=firmware_.provider({&node,&i,1});
            assert(result.returned && result.source_status==(i<slots?0:-22));
            assert(result.hardware==(i<slots?expected[i]:nullptr));
        }
        uint32_t id=1;
        assert(!firmware_.provider({&node,&id,0}).returned);
    }
    struct Publication { ClockNamespaceAssessment record; bool orphan_scan_returned; };
    Publication publishFirmwareProvider(const NativeClockFirmwareNode &node, NativeClockProviderKind kind,
        NativeClockHardware *const *primary, size_t count, OSObject &owner,
        NativeClockHardware *const *regmap, size_t slots) {
        assert(startup->held && prepare->held && kind == NativeClockProviderKind::Qcom);
        assert(node.lifetime == &owner && !primary && count == 0 && regmap && slots == 22 && coreCalls == 8);
        ++publishes;
        if(publishRefused)failure=StorageAllocation;
        auto record=firmware_.publishProvider(node,kind,primary,count,owner,regmap,slots);
        failure=None;
        assert(record==(publishRefused?ClockNamespaceAssessment::NativeAllocationRefused:ClockNamespaceAssessment::RecordPublished));
        return {record, !publishRefused && !orphanFailure};
    }
    static void check(NativeClockHardware &hw,NativeClockHardware &parent,const volatile bool *pm,const volatile bool *sync){
        auto &init=*hw.init_;auto &provider=*init.provider;auto &binding=*provider.atomic.gcc;
        assert(init.flags==4 && init.num_parents==1 && init.parent_hws_capacity==1 && init.parent_hws[0]==&parent);
        assert(!init.parent_names && !init.parent_data && init.runtime_pm_enabled==pm && init.provider_has_sync_state==sync);
        assert(init.ops->rate==NativeRateOps::MiCodeVideoBranch2 && init.ops->prepare==NativePrepareOps::MiCodeVideoBranch2Regmap);
        assert(!provider.divider && !provider.rcg_rate && !provider.atomic.rcg && !provider.atomic.pll);
        assert(provider.controller.mapped==reinterpret_cast<void *>(0x100000) && provider.controller.bytes==0x10000);
        assert(binding.controller.mapped==provider.controller.mapped && binding.controller.bytes==provider.controller.bytes);
        auto &v=*provider.vdd;assert(v.ccf_prepare_lock==prepare && v.rate_max && !*v.rate_max && !v.actual_current_ccf_rate);
        assert(!*v.num_rate_max && !*v.num_classes && !*v.primary && provider.rate_hooks->vote.rate_max==v.rate_max);
        assert(videoClockBranchData(binding.source) && !std::strcmp(init.name.bytes,videoClockBranchName(binding.source)));
        assert(init.name.extent==std::strlen(init.name.bytes)+1);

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
#include "../IrisInterfaceRoot26.inc"
#include "../IrisBranchClocksStorage26.inc"
struct TestRcg {NativeClockHardware hardware_{nullptr};};
struct TestDivider {NativeClockSourceOps ops{NativeRateOps::MiCodeVideoMvs0ReadOnlyDiv,NativePrepareOps::MiCodeVideoMvs0DivNoPrepare};
    ActualNativeClockInitData init_{};NativeClockHardware hardware_{&init_};
    TestDivider(){init_.name={"fixture-divider",sizeof("fixture-divider")};init_.ops=&ops;}};
struct IrisDividerClocksStorage26 {enum Phase {Prepared,Registered,Retained};Phase phase=Prepared;TestDivider *clocks[4]{};};
struct IrisRcgClocksStorage26 {enum Phase {Prepared,Registered,Retained};Phase phase=Prepared;TestRcg *clocks[5]{};};
struct IrisInterfaceStorage26 {enum Phase {Enabled,Retained};Phase phase=Enabled;};
struct IrisClockProbeStorage26 {enum Phase {ParentsRegistered,Retained};Phase phase=ParentsRegistered;};
struct TestController {const NativeClockFirmwareNode *bound_node=nullptr;bool runtime_pm_enabled=false,provider_has_sync_state=true;};
struct Storage {
    struct {IORecursiveLock *startup,*clock_prepare;} gates;
    unsigned stage=0;NativeClockRoot *clocks;
    struct {bool borrowed=true,retained=false;IOMemoryMap *map;} iris_resources;
    struct {bool ready=true,retained=false,busy=false;} iris_supplies;
    struct Rail {bool retained=false;};Rail iris_pll_rail;struct {Rail rail;} iris_mmcx_rail;
    struct {bool ready=true,retained=false;TestController *controller;NativeClockFirmwareConsumer consumer; NativeClockFirmwareNode node; TestRcg *pll[2];} iris_pll_clocks;
    IrisRcgClocksStorage26 iris_rcg_clocks;IrisInterfaceStorage26 iris_interface;IrisClockProbeStorage26 iris_clock_probe;
    IrisBranchClocksStorage26 iris_branch_clocks;IrisDividerClocksStorage26 iris_divider_clocks;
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
        for(unsigned i=0;i<8;++i){auto &p=*s.iris_branch_clocks.clocks[i];
            NativeClockRoot::check(p.hardware_,(i&1u)?s.iris_rcg_clocks.clocks[4]->hardware_:s.iris_divider_clocks.clocks[i/2]->hardware_,
                &s.iris_pll_clocks.controller->runtime_pm_enabled,&s.iris_pll_clocks.controller->provider_has_sync_state);
            assert(p.init_.firmware_consumer==&s.iris_pll_clocks.consumer);
        }
    }
    void checkBindings(){
        auto &s=*storage_;auto &b=s.iris_branch_clocks;auto &r=s.iris_rcg_clocks;
        auto &d=s.iris_divider_clocks;auto &p=s.iris_pll_clocks;
        NativeClockHardware *expected[]{
            nullptr,&r.clocks[0]->hardware_,&b.clocks[0]->hardware_,&r.clocks[1]->hardware_,
            &d.clocks[0]->hardware_,&b.clocks[1]->hardware_,&b.clocks[2]->hardware_,&d.clocks[1]->hardware_,
            &b.clocks[3]->hardware_,&b.clocks[4]->hardware_,&r.clocks[2]->hardware_,&d.clocks[2]->hardware_,
            &b.clocks[5]->hardware_,&b.clocks[6]->hardware_,&d.clocks[3]->hardware_,&b.clocks[7]->hardware_,
            &p.pll[0]->hardware_,&p.pll[1]->hardware_,nullptr,&r.clocks[3]->hardware_,nullptr,&r.clocks[4]->hardware_
        };
        assert(std::equal(std::begin(expected),std::end(expected),b.regmap));
        IORecursiveLockLock(prepare);
        s.clocks->checkLookup(p.node,expected,std::size(expected));
        IORecursiveLockUnlock(prepare);
    }
    ~ZornGen7DarwinBoardOwner(){
        for(auto *p:storage_->iris_branch_clocks.clocks)if(p)p->~IrisBranchClock26();
        for(auto *p:memory)std::free(p);
    }
#include "../IrisBranchClocksMethods26.inc"
};
#include "../IrisBranchClocksOwner26.inc"
struct Fixture {
    IORecursiveLock start,gate;NativeClockRoot root{gate};IOMemoryMap map{nullptr};TestRcg parents[5],plls[2];TestDivider div[4];TestController controller;
    Storage s{};ZornGen7DarwinBoardOwner owner{s};
    Fixture(){failure=None;coreCalls=readyCalls=coreFail=readyFail=0;unknown=false;events.clear();
        startup=&start;prepare=&gate;s.gates={&start,&gate};s.clocks=&root;s.iris_resources.map=&map;
        s.iris_pll_clocks.controller=&controller;publishes=0;publishRefused=orphanFailure=false;
        for(unsigned i=0;i<5;++i)s.iris_rcg_clocks.clocks[i]=&parents[i];
        for(unsigned i=0;i<2;++i)s.iris_pll_clocks.pll[i]=&plls[i];
        auto &p=s.iris_pll_clocks;p.node.clock_cells=1;p.node.lifetime=&owner;
        controller.bound_node=p.consumer.node=&p.node;for(unsigned i=0;i<4;++i)s.iris_divider_clocks.clocks[i]=&div[i];}
    ~Fixture(){
        // End of the synthetic board lifetime, after all consumer checks.
        while(!rawAllocations.empty())IOFree(rawAllocations.back(),0);
    }
    void prepared(){assert(!owner.prepareIrisBranchClocks26() && owner.allocations==8 && events.empty());owner.inspect();
        assert(s.iris_branch_clocks.phase==IrisBranchClocksStorage26::Prepared && !start.held && !gate.held);}
    void registeredParents(){prepared();s.iris_rcg_clocks.phase=IrisRcgClocksStorage26::Registered;s.iris_divider_clocks.phase=IrisDividerClocksStorage26::Registered;}
    void rejected(){assert(owner.prepareIrisBranchClocks26()!=0 && !owner.allocations && events.empty() && !start.held && !gate.held);}
};
int main(){
    using P=IrisBranchClocksStorage26;std::vector<std::string> expected;
    {Fixture f;f.root.checkGccSlots(f.owner);}
    {Fixture f;f.registeredParents();int32_t raw;assert(!f.owner.registerIrisBranchClocks26(raw) && !raw);
     assert(coreCalls==8 && readyCalls==13 && f.s.iris_branch_clocks.phase==P::Published);expected=events;f.owner.checkBindings();assert(publishes==1);
     assert(f.owner.registerIrisBranchClocks26(raw)!=0 && events==expected);
     f.controller.runtime_pm_enabled=true;f.controller.provider_has_sync_state=false;f.owner.inspect();}
    for (bool refused : {false,true}) {
        Fixture f;f.registeredParents();int32_t raw;
        publishRefused=refused;orphanFailure=!refused;
        assert(f.owner.registerIrisBranchClocks26(raw)!=0 && publishes==1 && raw==INT32_MIN);
        assert(f.s.iris_branch_clocks.phase==P::Retained && f.s.iris_interface.phase==IrisInterfaceStorage26::Retained);
        assert(f.owner.registerIrisBranchClocks26(raw)!=0 && publishes==1);
    }
    {Fixture f;f.registeredParents();f.controller.bound_node=nullptr;int32_t raw;
     assert(f.owner.registerIrisBranchClocks26(raw)!=0 && publishes==0 && coreCalls==0);}
    for(unsigned i=1;i<=8;++i)for(bool unavailable:{false,true}){Fixture f;f.registeredParents();coreFail=i;unknown=unavailable;int32_t raw;
        assert(f.owner.registerIrisBranchClocks26(raw)!=0 && raw==(unavailable?INT32_MIN:-5) && coreCalls==i);
        assert(f.s.iris_branch_clocks.phase==P::Retained && f.s.iris_rcg_clocks.phase==IrisRcgClocksStorage26::Retained);
        assert(f.s.iris_interface.phase==IrisInterfaceStorage26::Retained && !f.start.held && !f.gate.held);
        assert(std::equal(events.begin(),events.end(),expected.begin()));auto saved=events;
        assert(f.owner.registerIrisBranchClocks26(raw)!=0 && events==saved);}
    for(unsigned i=1;i<=13;++i){Fixture f;f.registeredParents();readyFail=i;int32_t raw;
        assert(f.owner.registerIrisBranchClocks26(raw)!=0 && readyCalls==i && f.s.iris_branch_clocks.phase==P::Retained);
        assert(std::equal(events.begin(),events.end(),expected.begin()) && !f.start.held && !f.gate.held);}
    for(unsigned i=1;i<=8;++i){Fixture f;f.owner.failAt=i;assert(f.owner.prepareIrisBranchClocks26()==kIOReturnNoMemory);
        assert(f.s.iris_branch_clocks.phase==P::Retained && f.owner.allocations==i && events.empty());
        assert(f.owner.prepareIrisBranchClocks26()!=0 && f.owner.allocations==i);}
    for(auto code:{MapZero,MapOverflow,MapLength,MapAddress,MapCache}){Fixture f;failure=code;f.rejected();}
    {Fixture f;f.owner.allowed=false;f.rejected();}
    {Fixture f;f.controller.runtime_pm_enabled=true;f.rejected();}
    {Fixture f;f.s.iris_resources.borrowed=false;f.rejected();}
    {Fixture f;f.s.iris_supplies.busy=true;f.rejected();}
    {Fixture f;f.s.iris_rcg_clocks.clocks[4]=nullptr;f.rejected();}
    {Fixture f;f.s.iris_rcg_clocks.phase=IrisRcgClocksStorage26::Retained;f.rejected();}
    {Fixture f;f.prepared();int32_t raw;assert(f.owner.registerIrisBranchClocks26(raw)!=0 && events.empty() && raw==INT32_MIN);}
    static_assert(!std::is_copy_constructible<IrisBranchClock26>::value);
    assert(!maps && !resources && !opens && !closes);
    puts("PASS actual branch constructor/objects/board: source parents, stable PM/map aliases, registration ordering,fault retention and no replay; synthetic CCF boundary");
}
