/* SPDX-License-Identifier: GPL-2.0-only */
    {
        Fixture f;f.prepare();f.mmcx.has_supply_=true;
        const auto peers=f.mmcx.open_count_;
        assert(f.owner.prepareIrisMmcxRail26()==kIOReturnSuccess && !calls);
        auto &s=f.owner.storage.iris_mmcx_rail;auto &r=s.rail;
        assert(r.ready && r.core==&f.mmcx && r.rail->consumer==&r.consumer);
        assert(r.rail->supplied_==s.backend && s.backend->core_==&f.mmcx && s.backend->consumer_==&r.consumer);
        assert(r.vote->rail==r.rail && f.mmcx.open_count_==peers+1);
        assert(f.owner.prepareIrisMmcxRail26()==kIOReturnNotReady);
        assert(f.owner.retireUnusedIrisMmcxRail26()==kIOReturnSuccess && f.mmcx.open_count_==peers);
        assert(r.retired && !r.ready && !calls);
    }
    for(unsigned fail=0;fail<3;++fail) {
        Fixture f;f.prepare();f.mmcx.has_supply_=true;const auto peers=f.mmcx.open_count_;
        f.owner.failAllocation=unsigned(f.owner.allocations.size())+fail;
        assert(f.owner.prepareIrisMmcxRail26()==kIOReturnNoMemory && !calls);
        assert(f.owner.storage.iris_mmcx_rail.rail.retained && f.mmcx.open_count_==peers);
    }
    for(unsigned bad=0;bad<6;++bad) {
        Fixture f;f.prepare();f.mmcx.has_supply_=true;const auto peers=f.mmcx.open_count_;
        if(bad==0)f.mmcx.has_supply_=false;
        if(bad==1)f.mmcx.supply_=nullptr;
        if(bad==2)f.mmcx.supply_=&f.mxc;
        if(bad==3)cells(f.clock,"vdd_mm-supply",{50});
        if(bad==4)f.owner.storage.rsc.allowed=false;
        if(bad==5)f.mmcx.exclusive_=true;
        assert(f.owner.prepareIrisMmcxRail26()==kIOReturnNotReady && !calls && f.mmcx.open_count_==peers);
    }
    {
        Fixture f;f.prepare();f.mmcx.has_supply_=true;const auto peers=f.mmcx.open_count_;
        mmcxPrepare=false;assert(f.owner.prepareIrisMmcxRail26()==kIOReturnNotReady);mmcxPrepare=true;
        assert(f.owner.storage.iris_mmcx_rail.rail.retained && f.mmcx.open_count_==peers+1 && !calls);
        assert(f.owner.retireUnusedIrisMmcxRail26()==kIOReturnNotReady);
    }
    for(unsigned bad=0;bad<6;++bad) {
        Fixture f;f.prepare();f.mmcx.has_supply_=true;assert(f.owner.prepareIrisMmcxRail26()==0);
        auto &s=f.owner.storage.iris_mmcx_rail;auto &r=s.rail;const auto peers=f.mmcx.open_count_;
        if(bad==0)r.published=true;
        if(bad==1)r.consumer.enable_count=1;
        if(bad==2)static_cast<ZornGen7Clock::NativeGmuPhysicalClockBindings::Class *>(r.class_storage)->votes[2]=1;
        if(bad==3)s.backend->retained_=true;
        if(bad==4)s.backend->voltages_=&f;
        if(bad==5)s.backend->enables_=&f;
        assert(f.owner.retireUnusedIrisMmcxRail26()==kIOReturnNotReady && !calls && f.mmcx.open_count_==peers);
    }
    puts("PASS MMCX board: actual methods, separate consumer/class, supplied backend identity, unused retirement and fault retention; synthetic boundaries");
