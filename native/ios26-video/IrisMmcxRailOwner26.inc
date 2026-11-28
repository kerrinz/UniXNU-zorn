/* SPDX-License-Identifier: GPL-2.0-only */
IOReturn ZornGen7DarwinBoardOwner::prepareIrisMmcxRail26()
{
    using namespace ZornGen7Rpmh;
    using Class=ZornGen7Clock::NativeGmuPhysicalClockBindings::Class;
    if(!callable() || IORecursiveLockHaveLock(storage_->gates.startup))return kIOReturnNotReady;
    auto &s=*storage_;IORecursiveLockLock(s.gates.startup);
    auto finish=[&](IOReturn r){IORecursiveLockUnlock(s.gates.startup);return r;};
    auto &storage=s.iris_mmcx_rail;auto &rail=storage.rail;auto &iris=s.iris_supplies;
    auto *core=s.upstream_arc_cores[0];
    if(s.stage!=Stage::CpuReady || rail.attempted || !iris.ready || iris.retained || iris.busy ||
       !iris.clock || !core || iris.rails[0].core!=core ||
       !core->supply_ || core->supply_!=s.owned_sibling_cores[0][2] || !core->has_supply_ ||
       core->result_.assessment!=OwnedCoreAssessment::CoreFieldsPrepared ||
       !s.arc_startup || !s.arc_startup->result.source_forward_returned ||
       !s.arc_parent_devices[3] || !actualArcParentBound(3,*s.arc_parent_devices[3]) ||
       !s.arc_startup->devices[3][0] ||
       !irisSupplyEdge26(*iris.clock,"vdd_mm-supply",*s.arc_startup->devices[3][0]) ||
       !s.owned_global_vdd_gate || !s.rsc_storage || !s.rsc_storage->forwardAllowed() ||
       !s.rsc_cache || !s.rsc_reservation)return finish(kIOReturnNotReady);
    rail.attempted=true;rail.core=core;
    auto fail=[&](IOReturn r){rail.retained=true;return finish(r);};
    void *railMemory=allocate(sizeof(NativeVddRail),alignof(NativeVddRail));
    void *classMemory=allocate(sizeof(Class),alignof(Class));
    void *backendMemory=allocate(sizeof(NativeOwnedVddSupply),alignof(NativeOwnedVddSupply));
    if(!railMemory || !classMemory || !backendMemory)return fail(kIOReturnNoMemory);
    storage.backend=::new(backendMemory) NativeOwnedVddSupply(*core,rail.consumer,*s.rsc_cache,*s.rsc_reservation,s.gates.startup);
    rail.rail=::new(railMemory) NativeVddRail(s.owned_global_vdd_gate,core->voltage_,core->enable_,
        &rail.consumer,core->supplier_.arc,&core->supplier_.voter,*s.rsc_cache,*s.rsc_reservation,
        core->notifiers_,&core->disable_);
    rail.rail->supplied_=storage.backend;
    auto *cls=::new(classMemory) Class(s.owned_global_vdd_gate,*rail.rail);
    rail.class_storage=cls;rail.vote=&cls->vote;
    IOLockLock(core->dependent_);
    if(core->exclusive_ || core->open_count_==UINT32_MAX || core->valid_ops_!=9u ||
       core->n_resolved_!=core->n_coupled_) {
        IOLockUnlock(core->dependent_);return fail(kIOReturnNotReady);
    }
    rail.consumer.next=core->consumers_;core->consumers_=&rail.consumer;++core->open_count_;
    IOLockUnlock(core->dependent_);
    if(!storage.backend->prepareActualHeldStartup())return fail(kIOReturnNotReady);
    rail.ready=true;return finish(kIOReturnSuccess);
}

IOReturn ZornGen7DarwinBoardOwner::retireUnusedIrisMmcxRail26()
{
    using Class=ZornGen7Clock::NativeGmuPhysicalClockBindings::Class;
    if(!callable() || IORecursiveLockHaveLock(storage_->gates.startup))return kIOReturnNotReady;
    auto &s=*storage_;IORecursiveLockLock(s.gates.startup);
    auto finish=[&](IOReturn r){IORecursiveLockUnlock(s.gates.startup);return r;};
    auto &storage=s.iris_mmcx_rail;auto &rail=storage.rail;
    if(s.stage!=Stage::CpuReady || !rail.ready || rail.retained || rail.published || !rail.core ||
       !rail.class_storage || !storage.backend || storage.backend->retained_ ||
       storage.backend->voltages_ || storage.backend->enables_ || storage.backend->disables_)
        return finish(kIOReturnNotReady);
    auto &cls=*static_cast<Class *>(rail.class_storage);bool clean=cls.current==cls.levels;
    for(auto count:cls.votes)clean=clean && count==0;
    auto &core=*rail.core;IOLockLock(core.dependent_);
    auto **slot=&core.consumers_;while(*slot && *slot!=&rail.consumer)slot=&(*slot)->next;
    if(!clean || !*slot || !core.open_count_ || rail.consumer.enable_count ||
       rail.consumer.min_value || rail.consumer.max_value || rail.consumer.load_uA) {
        IOLockUnlock(core.dependent_);rail.retained=true;return finish(kIOReturnNotReady);
    }
    *slot=rail.consumer.next;rail.consumer.next=nullptr;--core.open_count_;
    IOLockUnlock(core.dependent_);rail.ready=false;rail.retired=true;
    return finish(kIOReturnSuccess);
}
