/* SPDX-License-Identifier: GPL-2.0-only */
// Production RCG objects and owner methods. IOKit/CCF registration are explicit
// failure-injection boundaries; this suite makes no hardware/CCF execution claim.
#include "resource-fixture.h"
#include "../IrisRcgClock26.cpp"
#include <cstdio>
void IORecursiveLockLock(IORecursiveLock *p){assert(p && !p->held);p->held=true;}
void IORecursiveLockUnlock(IORecursiveLock *p){assert(p && p->held);p->held=false;}
using namespace ZornGen7Clock;
IORecursiveLock *startup,*prepare;
std::vector<std::string> events;
unsigned coreCalls=0,readyCalls=0,coreFail=0,readyFail=0;
bool unknown=false,publishFail=false,orphansFail=false;
namespace ZornGen7Clock {
class NativeClockRoot {
public:
    struct NamespaceResult {ClockNamespaceAssessment record;bool orphan_scan_returned;};
    ClockCoreFactoryResult registerActual(NativeClockHardware &hw,OSObject &){
        assert(startup->held && prepare->held && hw.init_);++coreCalls;
        events.push_back(std::string("register:")+hw.init_->name.bytes);
        ClockCoreFactoryResult r{};r.source_return_available=!(coreCalls==coreFail && unknown);
        r.source_return=coreCalls==coreFail?-5:0;
        r.core_initialized=r.source_return_available && !r.source_return;return r;
    }
    bool actualCoreReady(NativeClockHardware &hw,const char *name,size_t bytes,NativeRateOps ops){
        assert(startup->held && prepare->held && bytes==std::strlen(name)+1);++readyCalls;
        if(hw.init_)assert(hw.init_->ops->rate==ops && !std::strcmp(hw.init_->name.bytes,name));
        events.push_back(std::string("ready:")+name);return readyCalls!=readyFail;
    }
    NamespaceResult publishFirmwareProvider(const NativeClockFirmwareNode &node,NativeClockProviderKind kind,
        NativeClockHardware *const *hardware,size_t count,OSObject &){
        assert(startup->held && prepare->held && kind==NativeClockProviderKind::Simple && count==1);
        assert(!std::strcmp(node.full_name,"/soc/clocks/sleep_clk") && !node.clock_cells);
        assert(hardware && hardware[0]->init_ && !std::strcmp(hardware[0]->init_->name.bytes,"sleep_clk"));
        events.push_back("publish:sleep_clk");
        return {publishFail?ClockNamespaceAssessment::NativeAllocationRefused:ClockNamespaceAssessment::RecordPublished,!orphansFail};
    }
};
}
#include "IrisRcgOwnerActual.inc"
#include "../IrisRcgClocksStorage26.inc"
#include "IrisSleepDtFixture.inc"
struct IrisInterfaceStorage26 {enum Phase {Enabled,Retained};Phase phase=Enabled;};
struct IrisClockProbeStorage26 {enum Phase {ParentsRegistered,Retained};Phase phase=ParentsRegistered;};
struct TestPll {NativeClockHardware hardware_{nullptr};};
struct TestController {bool runtime_pm_enabled=false,provider_has_sync_state=true;};
struct Storage {
    struct {IORecursiveLock *startup,*clock_prepare;} gates;
    unsigned stage=0;NativeClockRoot *clocks;
    struct {bool borrowed=true,retained=false;IOMemoryMap *map;IOService *providers[3];} iris_resources;
    struct {bool ready=true,retained=false,busy=false;} iris_supplies;
    struct Rail {bool ready=true,retained=false,published=false;ZornGen7Rpmh::NativeVddClassVote *vote;};
    Rail iris_pll_rail;struct {Rail rail;void *backend;} iris_mmcx_rail;
    struct {bool ready=true,retained=false;TestController *controller;TestPll *pll[2];
        NativeClockFirmwareConsumer consumer;NativeClockFirmwareNode node;} iris_pll_clocks;
    IrisRcgClocksStorage26 iris_rcg_clocks;IrisInterfaceStorage26 iris_interface;IrisClockProbeStorage26 iris_clock_probe;
};
class ZornGen7DarwinBoardOwner:public OSObject {
public:
    struct Stage {static constexpr unsigned CpuReady=0;};Storage *storage_;
    unsigned allocations=0,failAt=0;bool allowed=true,retainFail=false;
    std::vector<void *> memory;std::vector<OSObject *> retained;
    explicit ZornGen7DarwinBoardOwner(Storage &s):storage_(&s){}
    bool callable(){return allowed && !startup->held && !prepare->held;}
    bool retainDependency(OSObject &o){assert(startup->held);if(retainFail)return false;o.retain();retained.push_back(&o);return true;}
    void *allocate(size_t n,size_t alignment){
        assert(startup->held && !prepare->held && alignment<=alignof(std::max_align_t));
        if(++allocations==failAt)return nullptr;
        void *p=std::calloc(1,n);memory.push_back(p);return p;
    }
    ~ZornGen7DarwinBoardOwner(){
        for(auto *p:storage_->iris_rcg_clocks.clocks)if(p)p->~IrisRcgClock26();
        if(auto *p=storage_->iris_rcg_clocks.sleep)p->~OwnedBoardXo();
        for(auto *p:memory)std::free(p);
        for(auto *p:retained)p->release();
    }
#include "../IrisRcgClocksMethods26.inc"
};
#include "../IrisRcgClocksOwner26.inc"
void word(IORegistryEntry &s,const char *key,uint32_t value){auto &b=s.properties[key].bytes;b.resize(4);std::memcpy(b.data(),&value,4);}
struct Fixture {
    IORecursiveLock start,gate;NativeClockRoot root;IORegistryEntry node;IOService video;IOMemoryMap map{nullptr};
    TestPll pll0,pll1;TestController controller;
    ZornGen7Rpmh::NativeVddClassVote mmcx,mxc;
    NativeClockFirmwareNode sleep{};NativeClockFirmwareSpecifier spec{&sleep,nullptr,0};
    const char *name="sleep_clk";size_t extent=sizeof("sleep_clk");
    Storage s{};ZornGen7DarwinBoardOwner owner{s};
    Fixture(){
        failure=None;coreCalls=readyCalls=coreFail=readyFail=0;unknown=publishFail=orphansFail=false;events.clear();
        startup=&start;prepare=&gate;tree.clear();tree["/soc/clocks/sleep_clk"]=&node;
        loadSleepDtFixture(node);video.properties["clocks"].bytes.resize(28);
        std::memcpy(video.properties["clocks"].bytes.data()+16,node.properties["phandle"].bytes.data(),4);
        s.gates={&start,&gate};s.clocks=&root;s.iris_resources.map=&map;s.iris_resources.providers[0]=&video;
        s.iris_pll_rail.vote=&mxc;s.iris_pll_rail.published=true;s.iris_mmcx_rail.rail.vote=&mmcx;s.iris_mmcx_rail.backend=this;
        s.iris_pll_clocks.controller=&controller;s.iris_pll_clocks.pll[0]=&pll0;s.iris_pll_clocks.pll[1]=&pll1;
        sleep.full_name="/soc/clocks/sleep_clk";sleep.full_name_extent=sizeof("/soc/clocks/sleep_clk");
        s.iris_pll_clocks.node={nullptr,ClockPropertyState::Present,ClockPropertyState::Absent,&spec,1,&name,&extent,1,1,&owner,"/videocc",sizeof("/videocc")};
        s.iris_pll_clocks.consumer.node=&s.iris_pll_clocks.node;
    }
    void prepared(){
        assert(!owner.prepareIrisRcgClocks26());assert(owner.allocations==6 && events.empty());
        auto &p=s.iris_rcg_clocks;
        assert(p.phase==IrisRcgClocksStorage26::Prepared && p.sleep_node==&node && p.sleep_provider==&sleep);
        uint32_t rate=0;std::memcpy(&rate,node.properties["clock-frequency"].bytes.data(),4);
        assert(p.sleep->rate==rate && p.sleep_hardware[0]==&p.sleep->hardware && !std::strcmp(p.sleep->init.name.bytes,"sleep_clk"));
        assert(s.iris_mmcx_rail.rail.published && node.refs==2 && !start.held && !gate.held);
    }
    void rejected(){assert(owner.prepareIrisRcgClocks26()!=0);assert(!owner.allocations && events.empty() && !start.held && !gate.held);}
};
int main(){
    using P=IrisRcgClocksStorage26;std::vector<std::string> expected;
    {Fixture f;f.prepared();int32_t raw;assert(!f.owner.registerIrisRcgClocks26(raw) && raw==0);
     assert(f.s.iris_rcg_clocks.phase==P::Registered && coreCalls==6 && readyCalls==8);
     assert(events[0]=="ready:video_cc_pll0" && events[1]=="ready:video_cc_pll1" && events[2]=="register:sleep_clk" && events[4]=="publish:sleep_clk");
     expected=events;assert(f.owner.registerIrisRcgClocks26(raw)!=0 && events==expected);
     assert(f.owner.prepareIrisRcgClocks26()!=0 && events==expected);}
    for(unsigned index=1;index<=6;++index)for(bool unavailable:{false,true}){
        Fixture f;f.prepared();coreFail=index;unknown=unavailable;int32_t raw;
        assert(f.owner.registerIrisRcgClocks26(raw)!=0 && raw==(unavailable?INT32_MIN:-5));
        assert(coreCalls==index && f.s.iris_rcg_clocks.phase==P::Retained && !f.start.held && !f.gate.held);
        assert(f.s.iris_interface.phase==IrisInterfaceStorage26::Retained && f.s.iris_clock_probe.phase==IrisClockProbeStorage26::Retained);
        assert(std::equal(events.begin(),events.end(),expected.begin()));auto saved=events;
        assert(f.owner.registerIrisRcgClocks26(raw)!=0 && events==saved);
    }
    for(unsigned index=1;index<=8;++index){Fixture f;f.prepared();readyFail=index;int32_t raw;
        assert(f.owner.registerIrisRcgClocks26(raw)!=0 && readyCalls==index && f.s.iris_rcg_clocks.phase==P::Retained);
        assert(std::equal(events.begin(),events.end(),expected.begin()) && !f.start.held && !f.gate.held);}
    for(bool orphan:{false,true}){Fixture f;f.prepared();publishFail=!orphan;orphansFail=orphan;int32_t raw;
        assert(f.owner.registerIrisRcgClocks26(raw)!=0 && raw==INT32_MIN && coreCalls==1 && events.size()==5);}
    for(unsigned i=1;i<=6;++i){Fixture f;f.owner.failAt=i;assert(f.owner.prepareIrisRcgClocks26()==kIOReturnNoMemory);
        assert(f.s.iris_rcg_clocks.phase==P::Retained && f.owner.allocations==i && events.empty());
        assert(f.s.iris_mmcx_rail.rail.published==(i>1));assert(f.owner.prepareIrisRcgClocks26()!=0 && f.owner.allocations==i);}
    {Fixture f;f.owner.retainFail=true;assert(f.owner.prepareIrisRcgClocks26()==kIOReturnNoMemory && !f.owner.allocations && f.node.refs==1);}
    {Fixture f;tree.clear();f.rejected();}
    for(auto key:{"compatible","clock-output-names","#clock-cells","clock-frequency","phandle"}){Fixture f;f.node.properties.erase(key);f.rejected();}
    for(auto key:{"compatible","clock-output-names"}){Fixture f;f.node.properties[key].bytes[0]='x';f.rejected();}
    {Fixture f;word(f.node,"clock-frequency",0);f.rejected();}
    {Fixture f;word(f.node,"clock-accuracy",13);f.prepared();assert(f.s.iris_rcg_clocks.sleep->accuracy==13);}
    {Fixture f;f.node.properties["clock-accuracy"].bytes={1};f.rejected();}
    {Fixture f;word(f.node,"#clock-cells",1);f.rejected();}
    {Fixture f;word(f.node,"phandle",55);f.rejected();}
    {Fixture f;f.video.properties["clocks"].bytes.pop_back();f.rejected();}
    for(auto code:{MapZero,MapOverflow,MapLength,MapAddress,MapCache}){Fixture f;failure=code;f.rejected();}
    {Fixture f;f.s.iris_mmcx_rail.rail.vote=&f.mxc;f.rejected();}
    {Fixture f;f.s.iris_mmcx_rail.rail.published=true;f.rejected();}
    {Fixture f;f.s.iris_pll_rail.published=false;f.rejected();}
    {Fixture f;f.controller.runtime_pm_enabled=true;f.rejected();}
    {Fixture f;f.s.iris_supplies.busy=true;f.rejected();}
    {Fixture f;f.spec.argument_count=1;f.rejected();}
    {Fixture f;f.sleep.clock_cells=1;f.rejected();}
    {Fixture f;f.s.iris_pll_clocks.pll[0]=nullptr;f.rejected();}
    {Fixture f;f.prepared();f.s.iris_pll_clocks.pll[1]=nullptr;int32_t raw;
     assert(f.owner.registerIrisRcgClocks26(raw)!=0 && events.empty() && raw==INT32_MIN);}
    assert(!maps && !resources && !opens && !closes);
    puts("PASS production RCG owner: DT fixed parent identity/rate, persistent allocations, six registrations, parent readiness/publication, fault retention and no replay; synthetic CCF boundary");
}
