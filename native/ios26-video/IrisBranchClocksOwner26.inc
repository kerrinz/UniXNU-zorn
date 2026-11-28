/* SPDX-License-Identifier: GPL-2.0-only */
IOReturn ZornGen7DarwinBoardOwner::prepareIrisBranchClocks26()
{
    using P=IrisBranchClocksStorage26;using R=IrisRcgClocksStorage26;using D=IrisDividerClocksStorage26;
    if(!callable())return kIOReturnNotReady;
    auto &s=*storage_;IORecursiveLockLock(s.gates.startup);
    auto finish=[&](IOReturn r){IORecursiveLockUnlock(s.gates.startup);return r;};
    auto &p=s.iris_branch_clocks;auto &rcg=s.iris_rcg_clocks;auto &div=s.iris_divider_clocks;auto &pll=s.iris_pll_clocks;auto &r=s.iris_resources;
    if(s.stage!=Stage::CpuReady || p.phase!=P::Empty || !s.gates.clock_prepare ||
       (rcg.phase!=R::Prepared && rcg.phase!=R::Registered) || !rcg.clocks[4] ||
       (div.phase!=D::Prepared && div.phase!=D::Registered) ||
       !pll.ready || pll.retained || !pll.controller || pll.controller->runtime_pm_enabled ||
       !r.borrowed || r.retained || !r.map || s.iris_supplies.retained || !s.iris_supplies.ready || s.iris_supplies.busy)
        return finish(kIOReturnNotReady);
    const auto va=r.map->getVirtualAddress();
    if(!va || (va&7u) || va>UINTPTR_MAX-0x10000u || r.map->getLength()!=0x10000 ||
       r.map->getPhysicalAddress()!=0xaaf0000 || (r.map->getMapOptions()&kIOMapCacheMask)!=kIOMapInhibitCache)
        return finish(kIOReturnNotReady);
    for(auto *clock:div.clocks)if(!clock)return finish(kIOReturnNotReady);
    p.phase=P::Transition;
    for(unsigned i=0;i<8;++i) {
        void *memory=allocate(sizeof(IrisBranchClock26),alignof(IrisBranchClock26));
        if(!memory){p.phase=P::Retained;return finish(kIOReturnNoMemory);}
        p.clocks[i]=::new(memory) IrisBranchClock26(i,{reinterpret_cast<volatile void *>(va),0x10000,0},
            *s.gates.clock_prepare,(i&1u)?rcg.clocks[4]->hardware_:div.clocks[i/2]->hardware_,pll.consumer,
            pll.controller->runtime_pm_enabled,pll.controller->provider_has_sync_state);
    }
    p.phase=P::Prepared;return finish(kIOReturnSuccess);
}
IOReturn ZornGen7DarwinBoardOwner::registerIrisBranchClocks26(int32_t &sourceError)
{
    using namespace ZornGen7Clock;using P=IrisBranchClocksStorage26;using R=IrisRcgClocksStorage26;using D=IrisDividerClocksStorage26;
    using I=IrisInterfaceStorage26;using C=IrisClockProbeStorage26;
    sourceError=INT32_MIN;if(!callable())return kIOReturnNotReady;
    auto &s=*storage_;IORecursiveLockLock(s.gates.startup);
    auto finish=[&](IOReturn r){IORecursiveLockUnlock(s.gates.startup);return r;};
    auto &p=s.iris_branch_clocks;auto &rcg=s.iris_rcg_clocks;auto &div=s.iris_divider_clocks;auto &pll=s.iris_pll_clocks;
    if(s.stage!=Stage::CpuReady || p.phase!=P::Prepared || !s.clocks || !s.gates.clock_prepare ||
       rcg.phase!=R::Registered || !rcg.clocks[4] || div.phase!=D::Registered ||
       s.iris_interface.phase!=I::Enabled || s.iris_clock_probe.phase!=C::ParentsRegistered ||
       !s.iris_resources.borrowed || s.iris_resources.retained || s.iris_supplies.retained ||
       s.iris_pll_rail.retained || s.iris_mmcx_rail.rail.retained || !pll.ready || pll.retained ||
       !pll.controller || pll.controller->runtime_pm_enabled)return finish(kIOReturnNotReady);
    for(auto *clock:div.clocks)if(!clock)return finish(kIOReturnNotReady);
    for(auto *clock:p.clocks)if(!clock)return finish(kIOReturnNotReady);
    if (pll.node.lifetime != this || pll.node.clock_cells != 1 ||
        pll.consumer.node != &pll.node || pll.controller->bound_node != &pll.node)
        return finish(kIOReturnNotReady);
    for (auto *clock : pll.pll) if (!clock) return finish(kIOReturnNotReady);
    for (auto *clock : rcg.clocks) if (!clock) return finish(kIOReturnNotReady);
    IORecursiveLockLock(s.gates.clock_prepare);p.phase=P::Transition;
    auto stop=[&]{p.phase=P::Retained;div.phase=D::Retained;rcg.phase=R::Retained;s.iris_interface.phase=I::Retained;s.iris_clock_probe.phase=C::Retained;
        IORecursiveLockUnlock(s.gates.clock_prepare);return finish(kIOReturnNotReady);};
    if(!s.clocks->actualCoreReady(rcg.clocks[4]->hardware_,"video_cc_xo_clk_src",sizeof("video_cc_xo_clk_src"),NativeRateOps::MiCodeVideoXoRcg2))return stop();
    for(auto *clock:div.clocks)if(!s.clocks->actualCoreReady(clock->hardware_,clock->init_.name.bytes,clock->init_.name.extent,clock->init_.ops->rate))return stop();
    for(unsigned i=0;i<8;++i){
        sourceError=INT32_MIN;auto &clock=*p.clocks[i];p.cores[i]=s.clocks->registerActual(clock.hardware_,*this);
        const auto &r=p.cores[i];if(r.source_return_available)sourceError=r.source_return;
        if(!r.core_initialized || !r.source_return_available || r.source_return ||
           !s.clocks->actualCoreReady(clock.hardware_,clock.init_.name.bytes,clock.init_.name.extent,clock.init_.ops->rate))return stop();
    }
    // qcom_cc_clk_hw_get consults rclks for this controller. The three
    // always-on gate IDs have no clk_regmap object in videocc-pineapple.c.
    p.regmap[VIDEO_CC_PLL0] = &pll.pll[0]->hardware_;
    p.regmap[VIDEO_CC_PLL1] = &pll.pll[1]->hardware_;
    p.regmap[VIDEO_CC_AHB_CLK_SRC] = &rcg.clocks[0]->hardware_;
    p.regmap[VIDEO_CC_MVS0_CLK_SRC] = &rcg.clocks[1]->hardware_;
    p.regmap[VIDEO_CC_MVS1_CLK_SRC] = &rcg.clocks[2]->hardware_;
    p.regmap[VIDEO_CC_SLEEP_CLK_SRC] = &rcg.clocks[3]->hardware_;
    p.regmap[VIDEO_CC_XO_CLK_SRC] = &rcg.clocks[4]->hardware_;
    p.regmap[VIDEO_CC_MVS0_DIV_CLK_SRC] = &div.clocks[0]->hardware_;
    p.regmap[VIDEO_CC_MVS0C_DIV2_DIV_CLK_SRC] = &div.clocks[1]->hardware_;
    p.regmap[VIDEO_CC_MVS1_DIV_CLK_SRC] = &div.clocks[2]->hardware_;
    p.regmap[VIDEO_CC_MVS1C_DIV2_DIV_CLK_SRC] = &div.clocks[3]->hardware_;
    p.regmap[VIDEO_CC_MVS0_CLK] = &p.clocks[0]->hardware_;
    p.regmap[VIDEO_CC_MVS0_SHIFT_CLK] = &p.clocks[1]->hardware_;
    p.regmap[VIDEO_CC_MVS0C_CLK] = &p.clocks[2]->hardware_;
    p.regmap[VIDEO_CC_MVS0C_SHIFT_CLK] = &p.clocks[3]->hardware_;
    p.regmap[VIDEO_CC_MVS1_CLK] = &p.clocks[4]->hardware_;
    p.regmap[VIDEO_CC_MVS1_SHIFT_CLK] = &p.clocks[5]->hardware_;
    p.regmap[VIDEO_CC_MVS1C_CLK] = &p.clocks[6]->hardware_;
    p.regmap[VIDEO_CC_MVS1C_SHIFT_CLK] = &p.clocks[7]->hardware_;
    const auto result = s.clocks->publishFirmwareProvider(pll.node, NativeClockProviderKind::Qcom,
        nullptr, 0, *this, p.regmap, sizeof(p.regmap) / sizeof(p.regmap[0]));
    if (result.record != ClockNamespaceAssessment::RecordPublished || !result.orphan_scan_returned) {
        sourceError = INT32_MIN; // The namespace API has no Linux integer return.
        return stop();
    }
    p.phase = P::Published;
    IORecursiveLockUnlock(s.gates.clock_prepare);
    return finish(kIOReturnSuccess);
}
