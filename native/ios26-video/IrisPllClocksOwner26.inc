/* SPDX-License-Identifier: GPL-2.0-only */
namespace {
bool irisClockText26(const char *a,size_t extent,const char *b)
{
    if(!a || !b || !extent)return false;
    for(size_t i=0;i<extent;++i){if(a[i]!=b[i])return false;if(!a[i])return i+1==extent;}
    return false;
}
const ZornGen7Clock::NativeClockFirmwareSpecifier *irisClockParent26(
    const ZornGen7Clock::NativeClockFirmwareNode &node,const char *name)
{
    using namespace ZornGen7Clock;
    if(node.clocks_state!=ClockPropertyState::Present || node.clock_count!=node.name_count ||
       !node.clocks || !node.clock_names || !node.name_extents)return nullptr;
    const NativeClockFirmwareSpecifier *found=nullptr;
    for(size_t i=0;i<node.name_count;++i)if(irisClockText26(node.clock_names[i],node.name_extents[i],name)) {
        if(found)return nullptr;found=&node.clocks[i];
    }
    return found;
}
}
IOReturn ZornGen7DarwinBoardOwner::prepareIrisPllClocks26()
{
    using namespace ZornGen7Clock;
    if(!callable())return kIOReturnNotReady;
    auto &s=*storage_;IORecursiveLockLock(s.gates.startup);
    auto finish=[&](IOReturn r){IORecursiveLockUnlock(s.gates.startup);return r;};
    auto &p=s.iris_pll_clocks;auto &r=s.iris_resources;auto &v=s.iris_pll_rail;
    if(s.stage!=Stage::CpuReady || p.attempted || !r.borrowed || r.retained || !r.map ||
       !r.providers[0] || !v.ready || v.retained || v.published || !v.vote ||
       !s.native_clock_nodes_ready || !s.owned_native_clock_graph || !s.owned_rpmh_controller ||
       !s.clock_provider_devices[0])return finish(kIOReturnNotReady);
    const auto &graph=s.owned_native_clock_graph->graph;
    if(!graph.gcc.node || !graph.rpmh.node || !graph.gcc.node->parent ||
       !irisClockText26(graph.gcc.node->parent->full_name,graph.gcc.node->parent->full_name_extent,"/"))
        return finish(kIOReturnNotReady);
    const auto *xo=irisClockParent26(*graph.gcc.node,"bi_tcxo"),
        *ao=irisClockParent26(*graph.gcc.node,"bi_tcxo_ao"),
        *sleep=irisClockParent26(*graph.gcc.node,"sleep_clk");
    if(!xo || !ao || !sleep || xo->provider!=graph.rpmh.node || ao->provider!=graph.rpmh.node ||
       xo->argument_count!=1 || ao->argument_count!=1 || !xo->arguments || !ao->arguments ||
       xo->arguments[0]!=0 || ao->arguments[0]!=1 || !sleep->provider || sleep->argument_count ||
       !irisClockText26(sleep->provider->full_name,sleep->provider->full_name_extent,"/soc/clocks/sleep_clk"))
        return finish(kIOReturnBadArgument);
    auto &device=*r.providers[0];
    if(device.pm_vars || !irisSupplyDevice26(device,*s.platform,0xaaf0000,0x10000))
        return finish(kIOReturnNotReady);
    // Resource creation already checked the complete generated ADT. Recheck
    // the native graph's actual provider identities against its clock cells.
    OSSharedPtr<OSObject> raw(device.copyProperty("clocks"),OSNoRetain),
        rpmhRaw(s.owned_rpmh_controller->provider.copyProperty("phandle"),OSNoRetain),
        gccRaw(s.clock_provider_devices[0]->copyProperty("phandle"),OSNoRetain),
        gccClocks(s.clock_provider_devices[0]->copyProperty("clocks"),OSNoRetain);
    auto *cells=OSDynamicCast(OSData,raw.get()),*rpmh=OSDynamicCast(OSData,rpmhRaw.get()),*gcc=OSDynamicCast(OSData,gccRaw.get());
    if(!cells || cells->getLength()!=28 || !rpmh || rpmh->getLength()!=4 || !gcc || gcc->getLength()!=4 ||
       !cells->getBytesNoCopy() || !rpmh->getBytesNoCopy() || !gcc->getBytesNoCopy())return finish(kIOReturnBadArgument);
    const auto *b=static_cast<const uint8_t *>(cells->getBytesNoCopy());
    auto u32=[](const uint8_t *a){return uint32_t(a[0])|(uint32_t(a[1])<<8)|(uint32_t(a[2])<<16)|(uint32_t(a[3])<<24);};
    const auto rpmhHandle=u32(static_cast<const uint8_t *>(rpmh->getBytesNoCopy())),gccHandle=u32(static_cast<const uint8_t *>(gcc->getBytesNoCopy()));
    if(!rpmhHandle || !gccHandle || u32(b)!=rpmhHandle || u32(b+4)!=0 || u32(b+8)!=rpmhHandle ||
       u32(b+12)!=1 || u32(b+20)!=gccHandle || u32(b+24)!=p.iface)return finish(kIOReturnBadArgument);
    auto *gccCells=OSDynamicCast(OSData,gccClocks.get());
    if(!gccCells || !gccCells->getBytesNoCopy() || gccCells->getLength()%4)return finish(kIOReturnBadArgument);
    size_t count=0,sleepIndex=0;
    for(size_t i=0;i<graph.gcc.node->clock_count;++i) {
        const auto &spec=graph.gcc.node->clocks[i];
        if(&spec==sleep)sleepIndex=count;
        if(spec.argument_count>1 || count>=gccCells->getLength()/4)return finish(kIOReturnBadArgument);
        count+=1+spec.argument_count;
    }
    const auto *gccBytes=static_cast<const uint8_t *>(gccCells->getBytesNoCopy());
    if(count!=gccCells->getLength()/4 || !u32(b+16) || u32(b+16)!=u32(gccBytes+4*sleepIndex))
        return finish(kIOReturnBadArgument);
    // Reuse the existing native sleep-provider node with the same real ID;
    // do not instantiate another fixed clock or invent its rate.
    const auto va=r.map->getVirtualAddress();
    if(!va || (va&7u) || va>UINTPTR_MAX-0x10000u || r.map->getLength()!=0x10000 ||
       r.map->getPhysicalAddress()!=0xaaf0000 || (r.map->getMapOptions()&kIOMapCacheMask)!=kIOMapInhibitCache)
        return finish(kIOReturnNotReady);
    p.attempted=true;auto fail=[&](IOReturn error){p.retained=true;return finish(error);};
    void *controller=allocate(sizeof(OwnedNativeClockController),alignof(OwnedNativeClockController));
    if(!controller)return fail(kIOReturnNoMemory);
    p.controller=::new(controller) OwnedNativeClockController(device,&NativeClockRoot::syncProviderWithActualHeldGate);
    if(!p.controller->name || p.controller->runtime_pm_enabled)return fail(kIOReturnNotReady);
    p.clocks[0]=*xo;p.clocks[1]=*ao;p.clocks[2]=*sleep;p.clocks[3]={graph.gcc.node,&p.iface,1};
    OSSharedPtr<OSObject> ranges(device.copyProperty("clock-ranges"),OSNoRetain);
    p.node={graph.gcc.node->parent,ClockPropertyState::Present,ranges?ClockPropertyState::Present:ClockPropertyState::Absent,
        p.clocks,4,p.names,p.extents,4,1,this,"/videocc",sizeof("/videocc")};
    p.consumer={ClockPropertyState::Present,&p.node,p.controller->name->getCStringNoCopy(),
        size_t(p.controller->name->getLength())+1u,this};
    p.controller->bound_node=&p.node;
    // Prevent unused rail retirement before the first persistent clock borrow,
    // including a partial allocation. No clock is registered or enabled here.
    v.published=true;
    for(unsigned i=0;i<2;++i) {
        void *memory=allocate(sizeof(IrisPllClock26),alignof(IrisPllClock26));
        if(!memory)return fail(kIOReturnNoMemory);
        p.pll[i]=::new(memory) IrisPllClock26(i,{reinterpret_cast<volatile void *>(va),0x10000,0},
            *s.gates.clock_prepare,*v.vote,p.consumer,p.controller->runtime_pm_enabled,p.controller->provider_has_sync_state);
    }
    p.ready=true;return finish(kIOReturnSuccess);
}
