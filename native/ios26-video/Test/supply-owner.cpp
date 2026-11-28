/* SPDX-License-Identifier: GPL-2.0-only */
// Host boundary test: production board-owner methods, synthetic IOKit/ARC
// boundaries. These fixtures do not qualify RSC transport or physical voltage.
#include <cassert>
#include <climits>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#include <cstdio>
using IOReturn = int;
enum { kIOReturnSuccess, kIOReturnNotReady, kIOReturnBadArgument, kIOReturnNoMemory };
struct Lock { bool held=false; };
void IOLockLock(Lock *p) { assert(p && !p->held); p->held=true; }
void IOLockUnlock(Lock *p) { assert(p && p->held); p->held=false; }
bool IORecursiveLockHaveLock(Lock *p) { return p && p->held; }
void IORecursiveLockLock(Lock *p) { IOLockLock(p); }
void IORecursiveLockUnlock(Lock *p) { IOLockUnlock(p); }
struct OSObject { virtual ~OSObject()=default; };
struct OSData : OSObject {
    std::vector<uint8_t> data;
    unsigned getLength() const { return unsigned(data.size()); }
    const void *getBytesNoCopy() const { return data.data(); }
};
struct IORegistryEntry : OSObject {};
struct IOService : IORegistryEntry {
    IORegistryEntry *parent=nullptr;
    std::map<std::string,OSData> properties;
    IORegistryEntry *copyParentEntry(int) { return parent; }
    OSObject *copyProperty(const char *key) {
        const auto p=properties.find(key); return p==properties.end()?nullptr:&p->second;
    }
};
constexpr int OSNoRetain=0,gIOServicePlane=0;
template<class T> struct OSSharedPtr {
    T *value; OSSharedPtr(T *p,int):value(p){} T *get() const { return value; }
};
#define OSDynamicCast(T,p) dynamic_cast<T *>(p)
static Lock *startup,*globalVdd;
static unsigned calls,failAt=UINT_MAX;
static bool unavailable;
static std::vector<std::string> trace;
namespace ZornGen7Rpmh {
enum class OwnedCoreAssessment { CoreFieldsPrepared };
struct NativeCoreConsumer {
    NativeCoreConsumer *next=nullptr; int32_t min_value=0,max_value=0,load_uA=0;
    uint32_t enable_count=0;
};
struct NativeOwnedArcCore {
    Lock gate;
    Lock *dependent_=&gate;
    struct { OwnedCoreAssessment assessment=OwnedCoreAssessment::CoreFieldsPrepared; } result_;
    NativeOwnedArcCore *supply_=nullptr;
    NativeCoreConsumer supply_consumer_,*consumers_=nullptr;
    unsigned open_count_=0,use_count_=0,valid_ops_=9,n_resolved_=1,n_coupled_=1;
    bool exclusive_=false;
    int voltage_=0,enable_=0,disable_=0,notifiers_=0;
    struct { int arc=0,voter=0; } supplier_;
};
struct Result { bool source_return_available=true; int source_return=0; };
static Result call(const char *kind) {
    assert(!startup->held && globalVdd->held); trace.emplace_back(kind);
    return calls++==failAt?Result{!unavailable,-5}:Result{};
}
struct UncoupledArcCoreDisable {
    NativeCoreConsumer *consumer;
    UncoupledArcCoreDisable(int,int,int,NativeCoreConsumer *c,int,int *,int &,int &,int &):consumer(c){}
};
struct NativeOwnedArcEnable {
    NativeOwnedArcCore &core; NativeCoreConsumer &consumer;
    NativeOwnedArcEnable(NativeOwnedArcCore &c,NativeCoreConsumer &r,int &,int &,Lock *):core(c),consumer(r){}
    bool prepareActualHeldStartup() { assert(startup->held); return true; }
    static void enable(NativeOwnedArcCore &c,NativeCoreConsumer &r) {
        if (!c.use_count_ && c.supply_) enable(*c.supply_,c.supply_consumer_);
        ++c.use_count_; ++r.enable_count;
    }
    Result enableActual() {
        auto r=call("enable"); if(r.source_return_available && !r.source_return)enable(core,consumer); return r;
    }
    Result disableActual(UncoupledArcCoreDisable *const *ops,size_t count) {
        auto r=call("disable"); if(!r.source_return_available || r.source_return)return r;
        size_t i=0; auto *c=&core; auto *ref=&consumer;
        while(c) {
            assert(i<count && ops[i++]->consumer==ref && ref->enable_count && c->use_count_);
            --ref->enable_count; if(--c->use_count_)break;
            ref=&c->supply_consumer_; c=c->supply_;
        }
        return r;
    }
};
struct NativeOwnedArcVoltage {
    NativeOwnedArcEnable &owner;
    NativeOwnedArcVoltage(NativeOwnedArcEnable &o,int &,int &):owner(o){}
    Result setActualRange(int32_t min,int32_t max) {
        assert((min==0 || min==48) && max==INT32_MAX);
        auto r=call(min?"raise":"lower");
        if(r.source_return_available && !r.source_return) {
            owner.consumer.min_value=min; owner.consumer.max_value=max;
        }
        return r;
    }
};
}
#include "../IrisSupplyStorage26.inc"
#ifdef TEST_IRIS_PLL_RAIL
namespace ZornGen7Rpmh {
struct NativeVddRail {
    NativeCoreConsumer *consumer;
    NativeVddRail(Lock *gate,int,int,NativeCoreConsumer *c,int,int *,int &,int &,int &,int *):consumer(c)
    {assert(gate==globalVdd && startup->held);}
};
struct NativeVddClassVote {Lock *gate;NativeVddRail *rail;};
}
namespace ZornGen7Clock {
struct NativeGmuPhysicalClockBindings {
    struct Class {
        const int levels=10;int current=levels;int votes[10]{};
        ZornGen7Rpmh::NativeVddClassVote vote;
        Class(Lock *gate,ZornGen7Rpmh::NativeVddRail &rail):vote{gate,&rail}{}
    };
};
}
#include "../IrisPllRailStorage26.inc"
#endif
struct Rsc { bool allowed=true; bool forwardAllowed()const{return allowed;} };
class ZornGen7DarwinBoardOwner {
public:
    enum class Stage { CpuReady };
    struct Storage {
        Lock startupGate,global;
        struct { Lock *startup; } gates{&startupGate};
        Stage stage=Stage::CpuReady;
        IOService *platform=nullptr,*arc_parent_devices[5]{};
        struct Arc {
            struct { bool source_forward_returned=true; } result;
            void *nodes[5][4]{}; IOService *devices[5][4]{};
        } arc;
        Arc *arc_startup=&arc;
        Lock *owned_global_vdd_gate=&global;
        Rsc rsc; Rsc *rsc_storage=&rsc;
        int cache=0,reservation=0,*rsc_cache=&cache,*rsc_reservation=&reservation;
        ZornGen7Rpmh::NativeOwnedArcCore *upstream_arc_cores[2]{},*owned_arc_cores[3]{},*owned_sibling_cores[3][4]{};
        IrisSupplyStorage26 iris_supplies;
#ifdef TEST_IRIS_PLL_RAIL
        IrisPllRailStorage26 iris_pll_rail;
#endif
    } storage;
    Storage *storage_=&storage;
    std::vector<void *> allocations;
    unsigned failAllocation=UINT_MAX;
    ~ZornGen7DarwinBoardOwner(){for(auto *p:allocations)::operator delete(p);}
    void *allocate(size_t bytes,size_t) {
        if(allocations.size()==failAllocation)return nullptr;
        auto *p=::operator new(bytes);allocations.push_back(p);return p;
    }
    bool callable()const{return true;}
    bool retainDependency(OSObject &){return true;}
    bool actualArcParentBound(unsigned,IOService &)const{return true;}
    #include "../IrisSupplyMethods26.inc"
#ifdef TEST_IRIS_PLL_RAIL
    #include "../IrisPllRailMethods26.inc"
#endif
};
#include "../IrisSupplyOwner26.inc"
#ifdef TEST_IRIS_PLL_RAIL
#include "../IrisPllRailOwner26.inc"
#endif
using namespace ZornGen7Rpmh;
static void cells(IOService &s,const char *key,std::initializer_list<uint32_t> values) {
    auto &out=s.properties[key].data;out.clear();
    for(auto v:values)for(int i=0;i<4;++i)out.push_back(uint8_t(v>>(8*i)));
}
static void nativeReg(IOService &s,uint64_t address,uint64_t size) {
    auto &out=s.properties["reg"].data;out.clear();
    for(auto v:{address,size})for(int i=0;i<8;++i)out.push_back(uint8_t(v>>(8*i)));
}
#ifdef IRIS_ADT_FIXTURE
// Generated from the produced native ADT, not hand-entered byte order/handles.
#include IRIS_ADT_FIXTURE
#endif
struct Fixture {
    ZornGen7DarwinBoardOwner owner;
    IOService platform,clock,gdsc,suppliers[3],parents[5];
    NativeOwnedArcCore cx,mmcx,mxc,parent;
    NativeCoreConsumer other[4];
    Fixture(bool withPeers=true) {
        startup=&owner.storage.startupGate;globalVdd=&owner.storage.global;
        calls=0;failAt=UINT_MAX;unavailable=false;trace.clear();
        auto &s=owner.storage; s.platform=&platform; clock.parent=gdsc.parent=&platform;
        nativeReg(clock,0xaaf0000,0x10000); nativeReg(gdsc,0xaaf804c,4);
        cells(clock,"vdd_mm-supply",{49});cells(clock,"vdd_mxc-supply",{52});cells(gdsc,"parent-supply",{235});
        const unsigned groups[]={3,2,2},voters[]={0,0,2},handles[]={49,52,235};
        for(unsigned i=0;i<3;++i) {
            cells(suppliers[i],"phandle",{handles[i]});
            s.arc.devices[groups[i]][voters[i]]=&suppliers[i];s.arc.nodes[groups[i]][voters[i]]=&suppliers[i];
        }
#ifdef IRIS_ADT_FIXTURE
        loadActualAdtFixture(clock,gdsc,suppliers);
#endif
        for(unsigned i=0;i<5;++i)s.arc_parent_devices[i]=&parents[i];
        s.upstream_arc_cores[0]=&mmcx;s.owned_arc_cores[2]=&mxc;s.owned_sibling_cores[2][2]=&parent;
        s.owned_sibling_cores[0][2]=&cx;mmcx.supply_=&cx;parent.supply_=&mmcx;
        NativeOwnedArcCore *cores[]={&cx,&mmcx,&mxc,&parent};
        if(withPeers)for(unsigned i=0;i<4;++i) {
            other[i].enable_count=1;other[i].min_value=128;other[i].max_value=INT32_MAX;
            cores[i]->consumers_=&other[i];cores[i]->use_count_=cores[i]->open_count_=1;
        }
    }
    void prepare(){assert(owner.prepareIrisSupplies26(clock,gdsc)==0);assert(calls==0);}
    void enableAll(){int32_t error;for(unsigned i=0;i<3;++i)assert(owner.enableIrisSupply26(i,error)==0);}
    void disableAll(){int32_t error;for(unsigned i:{2u,0u,1u})assert(owner.disableIrisSupplyAfterQuiescence26(i,error)==0);}
};
int main() {
    for(bool peers:{false,true}) {
        Fixture f(peers);startup->held=true;
        assert(f.owner.prepareIrisSupplies26(f.clock,f.gdsc)==kIOReturnNotReady);
        startup->held=false;f.prepare();auto &iris=f.owner.storage.iris_supplies;
        assert(iris.rails[0].depth==2 && iris.rails[1].depth==1 && iris.rails[2].depth==3);
        f.enableAll();assert(calls==5);int32_t error;
        assert(f.owner.disableIrisSupplyAfterQuiescence26(0,error)==kIOReturnNotReady);
        assert(f.owner.releaseIrisSupplyConsumers26()==kIOReturnNotReady && calls==5);
        iris.controllerOwnsParent=true;
        assert(f.owner.disableIrisSupplyAfterQuiescence26(2,error)==kIOReturnNotReady && calls==5);
        assert(iris.rails[2].state==IrisSupplyStorage26::Enabled && !iris.retained);
        iris.controllerOwnsParent=false;
        f.disableAll();assert(calls==10);
        assert(f.owner.releaseIrisSupplyConsumers26()==0);
        assert(f.mmcx.open_count_==unsigned(peers) && f.mxc.open_count_==unsigned(peers) && f.parent.open_count_==unsigned(peers));
        assert(f.cx.use_count_==unsigned(peers) && f.mmcx.use_count_==unsigned(peers));
        if(peers)for(auto &r:f.other)assert(r.min_value==128 && r.enable_count==1);
        assert(f.owner.enableIrisSupply26(0,error)==kIOReturnNotReady);
        assert(f.owner.prepareIrisSupplies26(f.clock,f.gdsc)==kIOReturnNotReady);
    }
    for(unsigned point=0;point<10;++point)for(bool unknown:{false,true}) {
        Fixture f;f.prepare();failAt=point;unavailable=unknown;int32_t error=0;bool failed=false;
        for(unsigned i=0;i<3 && !failed;++i)failed=f.owner.enableIrisSupply26(i,error)!=0;
        if(!failed)for(unsigned i:{2u,0u,1u})if(f.owner.disableIrisSupplyAfterQuiescence26(i,error)!=0){failed=true;break;}
        assert(failed && calls==point+1 && f.owner.storage.iris_supplies.retained);
        assert(error==(unknown?INT32_MIN:-5));
        assert(f.owner.releaseIrisSupplyConsumers26()==kIOReturnNotReady);
        assert(f.owner.enableIrisSupply26(0,error)==kIOReturnNotReady && calls==point+1);
        assert(f.mmcx.open_count_==2 && f.mxc.open_count_==2 && f.parent.open_count_==2);
        for(auto &r:f.other)assert(r.min_value==128 && r.enable_count==1);
    }
    for(unsigned kind=0;kind<5;++kind) {
        Fixture f;
        if(kind==0)cells(f.gdsc,"parent-supply",{52});
        if(kind==1)f.clock.parent=nullptr;
        if(kind==2)nativeReg(f.clock,0xaaf0000,4);
        if(kind==3)cells(f.suppliers[0],"phandle",{0});
        if(kind==4)f.mmcx.supply_=&f.mxc;
        assert(f.owner.prepareIrisSupplies26(f.clock,f.gdsc)==kIOReturnNotReady && !calls);
        assert(f.mmcx.open_count_==1);
    }
    for(unsigned allocation=0;allocation<13;++allocation) {
        Fixture f;f.owner.failAllocation=allocation;
        assert(f.owner.prepareIrisSupplies26(f.clock,f.gdsc)!=0 && !calls);
        assert(f.owner.storage.iris_supplies.retained);
        assert(f.owner.releaseIrisSupplyConsumers26()==kIOReturnNotReady);
    }
    for(unsigned bad=0;bad<6;++bad) {
        Fixture f;
        if(bad==0)f.clock.properties["reg"].data={0x0a,0xaf,0,0,0,1,0,0}; // raw FDT
        if(bad==1)cells(f.clock,"reg",{0xaaf0000,0x10000}); // wrong native cell width
        if(bad==2)nativeReg(f.clock,UINT64_C(0x10aaf0000),0x10000); // high bits must survive
        if(bad==3)nativeReg(f.clock,0xaaf0000,UINT64_C(0x100010000));
        if(bad==4)f.clock.properties["reg"].data.pop_back();
        if(bad==5)nativeReg(f.clock,0xaaf0004,0x10000);
        assert(f.owner.prepareIrisSupplies26(f.clock,f.gdsc)==kIOReturnNotReady);
        assert(!calls && f.owner.allocations.empty() && f.mxc.open_count_==1);
    }
#ifdef TEST_IRIS_PLL_RAIL
    {
        Fixture f;assert(f.owner.prepareIrisPllRail26()==kIOReturnNotReady);
        f.prepare();assert(f.owner.prepareIrisPllRail26()==0 && !calls);
        auto &pll=f.owner.storage.iris_pll_rail;
        assert(pll.rail->consumer==&pll.consumer && pll.vote->rail==pll.rail && f.mxc.open_count_==3);
        assert(pll.consumer.next==&f.owner.storage.iris_supplies.rails[1].consumer);
        assert(f.owner.prepareIrisPllRail26()==kIOReturnNotReady);
        assert(f.owner.retireUnusedIrisPllRail26()==0 && pll.retired && !pll.ready && f.mxc.open_count_==2);
        assert(f.owner.retireUnusedIrisPllRail26()==kIOReturnNotReady && !calls);
        assert(f.other[2].enable_count==1 && f.other[2].min_value==128);
        assert(f.owner.releaseIrisSupplyConsumers26()==0 && f.mxc.open_count_==1);
    }
    for(unsigned fail=0;fail<2;++fail) {
        Fixture f;f.prepare();f.owner.failAllocation=unsigned(f.owner.allocations.size())+fail;
        assert(f.owner.prepareIrisPllRail26()==kIOReturnNoMemory && !calls && f.mxc.open_count_==2);
        assert(f.owner.storage.iris_pll_rail.retained && f.owner.retireUnusedIrisPllRail26()==kIOReturnNotReady);
    }
    for(unsigned bad=0;bad<4;++bad) {
        Fixture f;f.prepare();
        if(bad==0)cells(f.clock,"vdd_mxc-supply",{49});
        if(bad==1)f.mxc.supply_=&f.mmcx;
        if(bad==2)f.mxc.exclusive_=true;
        if(bad==3)f.owner.storage.rsc.allowed=false;
        assert(f.owner.prepareIrisPllRail26()==kIOReturnNotReady && !calls && f.mxc.open_count_==2);
    }
    for(unsigned bad=0;bad<3;++bad) {
        Fixture f;f.prepare();assert(f.owner.prepareIrisPllRail26()==0);
        auto &pll=f.owner.storage.iris_pll_rail;
        if(bad==0)pll.published=true;
        if(bad==1)pll.consumer.enable_count=1;
        if(bad==2)static_cast<ZornGen7Clock::NativeGmuPhysicalClockBindings::Class *>(pll.class_storage)->votes[2]=1;
        assert(f.owner.retireUnusedIrisPllRail26()==kIOReturnNotReady && !calls && f.mxc.open_count_==3);
    }
    puts("PASS Iris PLL MXC owner: distinct consumer/class, CPU construction, unused retirement, peers and failure retention; synthetic boundaries");
#endif
    puts("PASS Iris owner wiring: independent consumers, 3-level parent release, peer retention, error/unknown boundaries, identity and allocation rejection");
}
