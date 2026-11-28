// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "resource-fixture.h"
struct OSSymbol:OSObject {
    std::string value;
    bool isEqualTo(const char *name)const{return value==name;}
};
#include "../IrisVideoResources26.cpp"
#include <cstdio>
#include "../IrisResourcesStorage26.inc"
inline void IORecursiveLockLock(IOLock *p){IOLockLock(p);}
inline void IORecursiveLockUnlock(IOLock *p){IOLockUnlock(p);}

// Same friend boundary as production; no returned hardware/resource success
// is substituted for the actual resource owner's implementation.
class ZornGen7DarwinBoardOwner {
public:
    enum class Stage {CpuReady};
    struct Storage {
        IOLock gate;
        struct {IOLock *startup;} gates{&gate};
        Stage stage=Stage::CpuReady;
        IOService *platform=nullptr;
        struct {bool attempted=false;} iris_supplies,iris_pll_rail;
        IrisResourcesStorage26 iris_resources;
    } storage;
    Storage *storage_=&storage;
    unsigned supplyCalls=0,pllCalls=0,failCallback=0;
    bool callable()const{return context && !storage.gate.held;}
    int prepareIrisSupplies26(IOService &clock,IOService &domain,int32_t * = nullptr){
        assert(!storage.gate.held && storage.iris_resources.borrowed && storage.iris_resources.map && storage.iris_resources.vidcMap);
        assert(&clock==storage.iris_resources.providers[0] && &domain==storage.iris_resources.providers[1]);
        ++supplyCalls;storage.iris_supplies.attempted=true;return failCallback==1?kIOReturnError:0;
    }
    int prepareIrisPllRail26(){++pllCalls;storage.iris_pll_rail.attempted=true;return failCallback==2?kIOReturnError:0;}
    #include "../IrisResourcesMethods26.inc"
    static int create(IOService &p,IORegistryEntry &r,OSObject &t,IrisVideoResources26 *&o){return IrisVideoResources26::create(p,r,t,o);}
    static int prepare(IrisVideoResources26 &o){return o.prepare();}
    static int retire(IrisVideoResources26 &o){return o.retireUnused();}
    static bool borrow(IrisVideoResources26 &o,IOService &p,IOService *(&v)[4],IOMemoryMap *&m,IOMemoryMap *&d){return o.borrow(p,v,m,d);}
};
#include "../IrisResourcesOwner26.inc"
using Owner=ZornGen7DarwinBoardOwner;
struct Fixture {
    IODTPlatformExpert platform;IORegistryEntry root;OSObject stable;
    IrisVideoResources26 *owner=nullptr;
    OSArray names,specs;OSData spec;OSSymbol controller;
    Fixture(){
        failure=None;context=true;unmappedBases.clear();maps=unmaps=opens=closes=resources=initNubs=0;
        IOService::platform=&platform;
        auto addNode = [](const IrisVideoDt26::Node &n, IORegistryEntry *parent) {
            auto *node=new IOService;
            node->dtParent=parent;
            tree[n.path]=node;
            for(size_t i=0;i<n.count;++i){const auto &p=n.properties[i];node->properties[p.key].bytes.assign(p.bytes,p.bytes+p.count);}
            return node;
        };
        for(const auto &n:IrisVideoDt26::nodes)addNode(n,&root);
        IORegistryEntry *parent=&root;
        for(const auto &n:IrisVideoDt26::irqAncestors)parent=addNode(n,parent);
        // Independent synthetic products of IODeviceTreeSupport.
        uint32_t handle=0;
        memcpy(&handle,parent->properties.at("AAPL,phandle").getBytesNoCopy(),sizeof(handle));
        char symbol[48];snprintf(symbol,sizeof(symbol),"IOInterruptController%08X",handle);
        controller.value=symbol;names.objects={&controller};
        spec.bytes=tree["vidc"]->properties.at("interrupts").bytes;specs.objects={&spec};
        tree["vidc"]->resolved={{gIOInterruptControllersKey,&names},{gIOInterruptSpecifiersKey,&specs}};
    }
    ~Fixture(){
        tree.clear();for(void *p:objectAllocations)delete static_cast<OSObject *>(p);objectAllocations.clear();
        for(void *p:rawAllocations)std::free(p);rawAllocations.clear();
    }
    int create(){return Owner::create(platform,root,stable,owner);}
    int prepare(){assert(create()==0);return Owner::prepare(*owner);}
};
int main(){
    {
        Fixture f;assert(f.prepare()==0);assert(maps==2 && resources==2 && opens==4);
        assert(Owner::prepare(*f.owner)==kIOReturnNotReady);
        assert(Owner::retire(*f.owner)==0 && unmaps==2 && closes==4);
        IOService *providers[4]{};IOMemoryMap *map=nullptr,*vidc=nullptr;
        assert(!Owner::borrow(*f.owner,f.platform,providers,map,vidc));
        assert(Owner::retire(*f.owner)==kIOReturnNotReady);
    }
    {
        Fixture f;assert(f.prepare()==0);IOService *providers[4]{};IOMemoryMap *map=nullptr,*vidc=nullptr;
        assert(!Owner::borrow(*f.owner,f.platform,providers,map,map));
        IOService foreign;assert(!Owner::borrow(*f.owner,foreign,providers,map,vidc));
        assert(Owner::borrow(*f.owner,f.platform,providers,map,vidc));assert(map && vidc && vidc!=map && vidc->getPhysicalAddress()==0xaa00000 && vidc->getLength()==0xf0000 && providers[3] && providers[0]!=providers[1] && providers[1]!=providers[2]);
        assert(Owner::retire(*f.owner)==kIOReturnNotReady && unmaps==0 && closes==0);
    }
    for(Failure fail:{StorageAllocation,GateAllocation,NubInit,NubAttach,Open,Resources,MemoryType,
                      MissingDescriptor,DuplicateDescriptor,MapNull,MapAddress,MapLength,MapCache,
                      MapDescriptor,MapZero,MapOverflow,MapPM}) {
        Fixture f;failure=fail;int status=f.create();if(!status)status=Owner::prepare(*f.owner);
        assert(status!=0 && !unmaps && !closes);
        if(fail==StorageAllocation || fail==GateAllocation){
            assert(!f.owner && rawAllocations.empty() && f.platform.refs==1 && f.root.refs==1 && f.stable.refs==1);
            continue;
        }
        assert(f.owner);
        IOService *providers[4]{};IOMemoryMap *map=nullptr,*vidc=nullptr;
        assert(!Owner::borrow(*f.owner,f.platform,providers,map,vidc));
        assert(Owner::retire(*f.owner)!=0);
    }
    for(unsigned bad=0;bad<16;++bad){
        Fixture f;
        if(bad==0)tree["videocc"]->dtParent=nullptr;
        if(bad==1)tree["videocc"]->properties["reg"].bytes.pop_back();
        if(bad==2)tree["video-mvs0c-gdsc"]->serviceParent=&f.platform;
        if(bad==3)tree.erase("video-mvs0-gdsc");
        if(bad==4)tree["vidc"]->properties["reg"].bytes=tree["videocc"]->properties["reg"].bytes;
        if(bad==5)tree["vidc"]->properties["interrupts"].bytes[8]=1;
        if(bad==6)tree["vidc"]->properties["interrupt-parent"].bytes[0]^=1;
        if(bad==7)tree["arm-io/gic"]->properties["phandle"].bytes[0]^=1;
        if(bad==8)tree["arm-io/gic"]->dtParent=&f.root;
        if(bad==9)tree["arm-io"]->properties["ranges"].bytes.pop_back();
        if(bad==10)tree.erase("arm-io/gic");
        if(bad==11)tree["arm-io/gic"]->properties.erase("AAPL,phandle");
        if(bad==12)f.controller.value="IOPrimaryInterruptController";
        if(bad==13)f.spec.bytes[4]=175;
        if(bad==14)f.names.objects.clear();
        if(bad==15)f.specs.objects.push_back(&f.spec);
        assert(f.prepare()!=0 && !initNubs && !maps);
    }
    for(Failure fail:{VidcMapNull,VidcWrongWindow,MapAlias}){
        Fixture f;failure=fail;assert(f.prepare()!=0 && !closes);
        assert(unmaps==(fail==MapAlias?2u:1u) && unmappedBases.back()==0xaaf0000);
        IOService *providers[4]{};IOMemoryMap *map=nullptr,*vidc=nullptr;
        assert(!Owner::borrow(*f.owner,f.platform,providers,map,vidc) && !map && !vidc);
    }
    for(Failure fail:{Unmap,ClockUnmap,Close}) {
        Fixture f;assert(f.prepare()==0);failure=fail;
        assert(Owner::retire(*f.owner)!=0 && unmaps==(fail==Unmap?1u:2u) && closes==(fail==Close?1u:0u) && unmappedBases.front()==0xaa00000);
        assert(Owner::retire(*f.owner)!=0);
    }
    {
        Fixture f;context=false;assert(f.create()!=0 && !f.owner && !maps);
        context=true;assert(f.prepare()==0);context=false;assert(Owner::retire(*f.owner)!=0 && !unmaps);
    }
    for(unsigned fail=0;fail<3;++fail){
        Fixture f;Owner board;board.storage.platform=&f.platform;board.failCallback=fail;
        assert(board.prepareIrisSuppliesFromResources26()==kIOReturnNotReady);
        assert(board.prepareIrisResources26(f.root,f.stable)==0);
        assert(board.prepareIrisResources26(f.root,f.stable)==kIOReturnNotReady);
        assert(board.prepareIrisSuppliesFromResources26()==(fail?kIOReturnError:0));
        assert(board.supplyCalls==1 && board.pllCalls==(fail==1?0u:1u));
        assert(board.storage.iris_resources.borrowed && board.storage.iris_resources.retained==bool(fail));
        assert(board.retireUnusedIrisResources26()==kIOReturnNotReady && !unmaps);
        assert(board.prepareIrisSuppliesFromResources26()==kIOReturnNotReady);
    }
    {
        Fixture f;Owner board;board.storage.platform=&f.platform;
        assert(board.prepareIrisResources26(f.root,f.stable)==0);
        assert(board.retireUnusedIrisResources26()==0 && unmaps==2 && closes==4);
        assert(board.prepareIrisSuppliesFromResources26()==kIOReturnNotReady);
    }
    puts("PASS actual video resource owner: resolved VIDC GIC/INTID 206, exclusive nubs, distinct VIDC and VIDEOCC maps, borrow/unused retirement and injected failures; synthetic IOKit only");
}
