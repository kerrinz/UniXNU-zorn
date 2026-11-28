/* SPDX-License-Identifier: GPL-2.0-only */
IOReturn ZornGen7DarwinBoardOwner::prepareIrisRcgClocks26()
{
    using P=IrisRcgClocksStorage26;
    if(!callable())return kIOReturnNotReady;
    auto &s=*storage_;IORecursiveLockLock(s.gates.startup);
    auto finish=[&](IOReturn r){IORecursiveLockUnlock(s.gates.startup);return r;};
    auto &p=s.iris_rcg_clocks;auto &pll=s.iris_pll_clocks;auto &r=s.iris_resources;
    auto &mm=s.iris_mmcx_rail.rail;auto &mxc=s.iris_pll_rail;
    if(s.stage!=Stage::CpuReady || p.phase!=P::Empty || !s.gates.clock_prepare ||
       !pll.ready || pll.retained || !pll.controller || !pll.pll[0] || !pll.pll[1] ||
       !mm.ready || mm.retained || mm.published || !mm.vote || !s.iris_mmcx_rail.backend ||
       !mxc.ready || mxc.retained || !mxc.published || !mxc.vote || mxc.vote==mm.vote ||
       !r.borrowed || r.retained || !r.map || !r.providers[0] || s.iris_supplies.retained ||
       !s.iris_supplies.ready || s.iris_supplies.busy || pll.controller->runtime_pm_enabled)
        return finish(kIOReturnNotReady);
    const auto va=r.map->getVirtualAddress();
    if(!va || (va&7u) || va>UINTPTR_MAX-0x10000u || r.map->getLength()!=0x10000 ||
       r.map->getPhysicalAddress()!=0xaaf0000 || (r.map->getMapOptions()&kIOMapCacheMask)!=kIOMapInhibitCache)
        return finish(kIOReturnNotReady);
    // A firmware reference alone is not a registered parent. Bind the existing
    // fixed-clock backend to the real native sleep node before any RCG borrow.
    using namespace ZornGen7Clock;
    const auto *sleep=irisClockParent26(pll.node,"sleep_clk");
    if(!sleep || !sleep->provider || sleep->argument_count || sleep->provider->clock_cells ||
       !irisClockText26(sleep->provider->full_name,sleep->provider->full_name_extent,"/soc/clocks/sleep_clk"))
        return finish(kIOReturnBadArgument);
    OSSharedPtr<IORegistryEntry> node(IORegistryEntry::fromPath("/soc/clocks/sleep_clk",gIODTPlane),OSNoRetain);
    if(!node)return finish(kIOReturnNotFound);
    auto word=[&](const char *key,uint32_t &value,bool optional=false) {
        OSSharedPtr<OSObject> raw(node.get()->copyProperty(key),OSNoRetain);
        if(!raw)return optional;
        auto *data=OSDynamicCast(OSData,raw.get());
        if(!data || data->getLength()!=4 || !data->getBytesNoCopy())return false;
        memcpy(&value,data->getBytesNoCopy(),4);return true;
    };
    auto text=[&](const char *key,const char *expected,size_t extent) {
        OSSharedPtr<OSObject> raw(node.get()->copyProperty(key),OSNoRetain);
        auto *data=OSDynamicCast(OSData,raw.get());
        return data && data->getLength()==extent && data->getBytesNoCopy() &&
            !memcmp(data->getBytesNoCopy(),expected,extent);
    };
    uint32_t frequency=0,accuracy=0,handle=0,cells=0;
    OSSharedPtr<OSObject> clocks(r.providers[0]->copyProperty("clocks"),OSNoRetain);
    auto *data=OSDynamicCast(OSData,clocks.get());uint32_t reference=0;
    if(!data || data->getLength()!=28 || !data->getBytesNoCopy())return finish(kIOReturnBadArgument);
    memcpy(&reference,static_cast<const uint8_t *>(data->getBytesNoCopy())+16,4);
    if(!text("compatible","fixed-clock",sizeof("fixed-clock")) ||
       !text("clock-output-names","sleep_clk",sizeof("sleep_clk")) ||
       !word("#clock-cells",cells) || cells || !word("clock-frequency",frequency) || !frequency ||
       !word("clock-accuracy",accuracy,true) || !word("phandle",handle) || !handle || handle!=reference)
        return finish(kIOReturnBadArgument);
    p.phase=P::Transition;
    if(!retainDependency(*node.get())){p.phase=P::Retained;return finish(kIOReturnNoMemory);}
    p.sleep_node=node.get();p.sleep_provider=sleep->provider;
    void *fixed=allocate(sizeof(OwnedBoardXo),alignof(OwnedBoardXo));
    if(!fixed){p.phase=P::Retained;return finish(kIOReturnNoMemory);}
    p.sleep=::new(fixed) OwnedBoardXo(frequency,accuracy);
    p.sleep->init.name={"sleep_clk",sizeof("sleep_clk")};
    p.sleep_hardware[0]=&p.sleep->hardware;
    mm.published=true;
    for(unsigned i=0;i<5;++i) {
        void *memory=allocate(sizeof(IrisRcgClock26),alignof(IrisRcgClock26));
        if(!memory){p.phase=P::Retained;return finish(kIOReturnNoMemory);}
        p.clocks[i]=::new(memory) IrisRcgClock26(i,{reinterpret_cast<volatile void *>(va),0x10000,0},
            *s.gates.clock_prepare,*mm.vote,*mxc.vote,pll.pll[0]->hardware_,pll.pll[1]->hardware_,
            pll.consumer,pll.controller->runtime_pm_enabled,pll.controller->provider_has_sync_state);
    }
    p.phase=P::Prepared;return finish(kIOReturnSuccess);
}

IOReturn ZornGen7DarwinBoardOwner::registerIrisRcgClocks26(int32_t &sourceError, int32_t *stepOut)
{
    using namespace ZornGen7Clock;using P=IrisRcgClocksStorage26;using C=IrisClockProbeStorage26;using I=IrisInterfaceStorage26;
    sourceError=INT32_MIN;if(!callable()){if(stepOut)*stepOut=300;return kIOReturnNotReady;}
    auto &s=*storage_;IORecursiveLockLock(s.gates.startup);
    auto finish=[&](IOReturn r){IORecursiveLockUnlock(s.gates.startup);return r;};
    auto &p=s.iris_rcg_clocks;auto &pll=s.iris_pll_clocks;
    if(s.stage!=Stage::CpuReady || p.phase!=P::Prepared || !s.clocks || !s.gates.clock_prepare ||
       s.iris_clock_probe.phase!=C::ParentsRegistered || s.iris_interface.phase!=I::Enabled ||
       !s.iris_resources.borrowed || s.iris_resources.retained || s.iris_supplies.retained ||
       s.iris_pll_rail.retained || s.iris_mmcx_rail.rail.retained || !pll.ready || pll.retained ||
       !pll.pll[0] || !pll.pll[1] || !pll.controller || pll.controller->runtime_pm_enabled ||
       !p.sleep || !p.sleep_node || !p.sleep_provider || p.sleep_hardware[0]!=&p.sleep->hardware) {
        if(stepOut)*stepOut=301;
        return finish(kIOReturnNotReady);
    }
    for(auto *clock:p.clocks)if(!clock){if(stepOut)*stepOut=302;return finish(kIOReturnNotReady);}
    IORecursiveLockLock(s.gates.clock_prepare);
    auto stop=[&]{p.phase=P::Retained;s.iris_interface.phase=I::Retained;s.iris_clock_probe.phase=C::Retained;
        IORecursiveLockUnlock(s.gates.clock_prepare);return finish(kIOReturnNotReady);};
    p.phase=P::Transition;
    if(!s.clocks->actualCoreReady(pll.pll[0]->hardware_,"video_cc_pll0",sizeof("video_cc_pll0"),NativeRateOps::MiCodeVideoPll0LucidOle) ||
       !s.clocks->actualCoreReady(pll.pll[1]->hardware_,"video_cc_pll1",sizeof("video_cc_pll1"),NativeRateOps::MiCodeVideoPll1LucidOle)){if(stepOut)*stepOut=303;return stop();}
    p.sleep_core=s.clocks->registerActual(p.sleep->hardware,*this);
    if(p.sleep_core.source_return_available)sourceError=p.sleep_core.source_return;
    if(!p.sleep_core.core_initialized || !p.sleep_core.source_return_available || p.sleep_core.source_return ||
       !s.clocks->actualCoreReady(p.sleep->hardware,"sleep_clk",sizeof("sleep_clk"),NativeRateOps::MiCodeRegisteredFixedRate)){if(stepOut)*stepOut=304;return stop();}
    const auto published=s.clocks->publishFirmwareProvider(*p.sleep_provider,NativeClockProviderKind::Simple,
        p.sleep_hardware,1,*this);
    p.sleep_namespace=published.record;p.sleep_orphans=published.orphan_scan_returned;
    if(p.sleep_namespace!=ClockNamespaceAssessment::RecordPublished || !p.sleep_orphans){sourceError=INT32_MIN;if(stepOut)*stepOut=305;return stop();}
    for(unsigned i=0;i<5;++i) {
        sourceError=INT32_MIN;auto &clock=*p.clocks[i];p.cores[i]=s.clocks->registerActual(clock.hardware_,*this);
        const auto &r=p.cores[i];if(r.source_return_available)sourceError=r.source_return;
        if(!r.core_initialized || !r.source_return_available || r.source_return ||
           !s.clocks->actualCoreReady(clock.hardware_,clock.init_.name.bytes,clock.init_.name.extent,clock.init_.ops->rate)){if(stepOut)*stepOut=310+int32_t(i);return stop();}
    }
    p.phase=P::Registered;IORecursiveLockUnlock(s.gates.clock_prepare);
    // Divider/branch registration and complete provider publication follow.
    // Retain the real interface lease until that normal probe work completes.
    return finish(kIOReturnSuccess);
}
