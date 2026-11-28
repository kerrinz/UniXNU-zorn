/* SPDX-License-Identifier: GPL-2.0-only */
IOReturn ZornGen7DarwinBoardOwner::prepareIrisDividerClocks26()
{
    using P=IrisDividerClocksStorage26;using R=IrisRcgClocksStorage26;
    if(!callable())return kIOReturnNotReady;
    auto &s=*storage_;IORecursiveLockLock(s.gates.startup);
    auto finish=[&](IOReturn r){IORecursiveLockUnlock(s.gates.startup);return r;};
    auto &p=s.iris_divider_clocks;auto &rcg=s.iris_rcg_clocks;auto &pll=s.iris_pll_clocks;auto &r=s.iris_resources;
    if(s.stage!=Stage::CpuReady || p.phase!=P::Empty || !s.gates.clock_prepare ||
       (rcg.phase!=R::Prepared && rcg.phase!=R::Registered) || !rcg.clocks[1] || !rcg.clocks[2] ||
       !pll.ready || pll.retained || !pll.controller || pll.controller->runtime_pm_enabled ||
       !r.borrowed || r.retained || !r.map || s.iris_supplies.retained || !s.iris_supplies.ready || s.iris_supplies.busy)
        return finish(kIOReturnNotReady);
    const auto va=r.map->getVirtualAddress();
    if(!va || (va&7u) || va>UINTPTR_MAX-0x10000u || r.map->getLength()!=0x10000 ||
       r.map->getPhysicalAddress()!=0xaaf0000 || (r.map->getMapOptions()&kIOMapCacheMask)!=kIOMapInhibitCache)
        return finish(kIOReturnNotReady);
    p.phase=P::Transition;
    for(unsigned i=0;i<4;++i) {
        void *memory=allocate(sizeof(IrisDividerClock26),alignof(IrisDividerClock26));
        if(!memory){p.phase=P::Retained;return finish(kIOReturnNoMemory);}
        p.clocks[i]=::new(memory) IrisDividerClock26(i,{reinterpret_cast<volatile void *>(va),0x10000,0},
            *s.gates.clock_prepare,rcg.clocks[i<2?1:2]->hardware_,pll.consumer,
            pll.controller->runtime_pm_enabled,pll.controller->provider_has_sync_state);
    }
    p.phase=P::Prepared;return finish(kIOReturnSuccess);
}
IOReturn ZornGen7DarwinBoardOwner::registerIrisDividerClocks26(int32_t &sourceError)
{
    using namespace ZornGen7Clock;using P=IrisDividerClocksStorage26;using R=IrisRcgClocksStorage26;
    using I=IrisInterfaceStorage26;using C=IrisClockProbeStorage26;
    sourceError=INT32_MIN;if(!callable())return kIOReturnNotReady;
    auto &s=*storage_;IORecursiveLockLock(s.gates.startup);
    auto finish=[&](IOReturn r){IORecursiveLockUnlock(s.gates.startup);return r;};
    auto &p=s.iris_divider_clocks;auto &rcg=s.iris_rcg_clocks;auto &pll=s.iris_pll_clocks;
    if(s.stage!=Stage::CpuReady || p.phase!=P::Prepared || !s.clocks || !s.gates.clock_prepare ||
       rcg.phase!=R::Registered || !rcg.clocks[1] || !rcg.clocks[2] ||
       s.iris_interface.phase!=I::Enabled || s.iris_clock_probe.phase!=C::ParentsRegistered ||
       !s.iris_resources.borrowed || s.iris_resources.retained || s.iris_supplies.retained ||
       s.iris_pll_rail.retained || s.iris_mmcx_rail.rail.retained || !pll.ready || pll.retained ||
       !pll.controller || pll.controller->runtime_pm_enabled)return finish(kIOReturnNotReady);
    for(auto *clock:p.clocks)if(!clock)return finish(kIOReturnNotReady);
    IORecursiveLockLock(s.gates.clock_prepare);p.phase=P::Transition;
    auto stop=[&]{p.phase=P::Retained;rcg.phase=R::Retained;s.iris_interface.phase=I::Retained;s.iris_clock_probe.phase=C::Retained;
        IORecursiveLockUnlock(s.gates.clock_prepare);return finish(kIOReturnNotReady);};
    if(!s.clocks->actualCoreReady(rcg.clocks[1]->hardware_,"video_cc_mvs0_clk_src",sizeof("video_cc_mvs0_clk_src"),NativeRateOps::MiCodeVideoMvs0Rcg2) ||
       !s.clocks->actualCoreReady(rcg.clocks[2]->hardware_,"video_cc_mvs1_clk_src",sizeof("video_cc_mvs1_clk_src"),NativeRateOps::MiCodeVideoMvs1Rcg2))return stop();
    for(unsigned i=0;i<4;++i){
        sourceError=INT32_MIN;auto &clock=*p.clocks[i];p.cores[i]=s.clocks->registerActual(clock.hardware_,*this);
        const auto &r=p.cores[i];if(r.source_return_available)sourceError=r.source_return;
        if(!r.core_initialized || !r.source_return_available || r.source_return ||
           !s.clocks->actualCoreReady(clock.hardware_,clock.init_.name.bytes,clock.init_.name.extent,clock.init_.ops->rate))return stop();
    }
    p.phase=P::Registered;IORecursiveLockUnlock(s.gates.clock_prepare);
    // Complete the remaining branches/provider before normal probe release.
    return finish(kIOReturnSuccess);
}
