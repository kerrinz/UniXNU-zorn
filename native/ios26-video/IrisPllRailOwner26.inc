/* SPDX-License-Identifier: GPL-2.0-only */
// Included after IrisSupplyOwner26.inc in the actual linked board owner.
IOReturn ZornGen7DarwinBoardOwner::prepareIrisPllRail26()
{
    using namespace ZornGen7Rpmh;
    using Class=ZornGen7Clock::NativeGmuPhysicalClockBindings::Class;
    if(!callable() || IORecursiveLockHaveLock(storage_->gates.startup))return kIOReturnNotReady;
    auto &s=*storage_;IORecursiveLockLock(s.gates.startup);
    auto finish=[&](IOReturn r){IORecursiveLockUnlock(s.gates.startup);return r;};
    auto &pll=s.iris_pll_rail;auto &iris=s.iris_supplies;
    auto *core=s.owned_arc_cores[2];
    if(s.stage!=Stage::CpuReady || pll.attempted || !iris.ready || iris.retained || iris.busy ||
       !iris.clock || !core || iris.rails[1].core!=core || core->supply_ ||
       core->result_.assessment!=OwnedCoreAssessment::CoreFieldsPrepared ||
       !s.arc_startup || !s.arc_startup->result.source_forward_returned ||
       !s.arc_parent_devices[2] || !actualArcParentBound(2,*s.arc_parent_devices[2]) ||
       !s.arc_startup->devices[2][0] ||
       !irisSupplyEdge26(*iris.clock,"vdd_mxc-supply",*s.arc_startup->devices[2][0]) ||
       !s.owned_global_vdd_gate || !s.rsc_storage || !s.rsc_storage->forwardAllowed() ||
       !s.rsc_cache || !s.rsc_reservation)return finish(kIOReturnNotReady);
    pll.attempted=true;pll.core=core;
    auto fail=[&](IOReturn r){pll.retained=true;return finish(r);};
    void *railMemory=allocate(sizeof(NativeVddRail),alignof(NativeVddRail));
    void *classMemory=allocate(sizeof(Class),alignof(Class));
    if(!railMemory || !classMemory)return fail(kIOReturnNoMemory);
    // These existing constructors retain real fields; neither issues RPMh nor
    // claims a voltage. Both GPUCC and VIDEOCC use VDD_HIGH+1 with vdd_corner.
    pll.rail=::new(railMemory) NativeVddRail(s.owned_global_vdd_gate,core->voltage_,core->enable_,
        &pll.consumer,core->supplier_.arc,&core->supplier_.voter,*s.rsc_cache,*s.rsc_reservation,
        core->notifiers_,&core->disable_);
    auto *cls=::new(classMemory) Class(s.owned_global_vdd_gate,*pll.rail);
    pll.class_storage=cls;pll.vote=&cls->vote;
    IOLockLock(core->dependent_);
    if(core->exclusive_ || core->open_count_==UINT32_MAX || core->valid_ops_!=9u ||
       core->n_resolved_!=core->n_coupled_) {
        IOLockUnlock(core->dependent_);return fail(kIOReturnNotReady);
    }
    pll.consumer.next=core->consumers_;core->consumers_=&pll.consumer;++core->open_count_;
    IOLockUnlock(core->dependent_);pll.ready=true;return finish(kIOReturnSuccess);
}

IOReturn ZornGen7DarwinBoardOwner::retireUnusedIrisPllRail26()
{
    using Class=ZornGen7Clock::NativeGmuPhysicalClockBindings::Class;
    if(!callable() || IORecursiveLockHaveLock(storage_->gates.startup))return kIOReturnNotReady;
    auto &s=*storage_;IORecursiveLockLock(s.gates.startup);
    auto finish=[&](IOReturn r){IORecursiveLockUnlock(s.gates.startup);return r;};
    auto &pll=s.iris_pll_rail;
    if(s.stage!=Stage::CpuReady || !pll.ready || pll.retained || pll.published || !pll.core ||
       !pll.class_storage)return finish(kIOReturnNotReady);
    auto &cls=*static_cast<Class *>(pll.class_storage);
    // No provider has borrowed this class: all votes and the original source
    // sentinel must still be untouched. This is not a hardware shutdown path.
    bool clean=cls.current==cls.levels;
    for(auto count:cls.votes)clean=clean && count==0;
    auto &core=*pll.core;IOLockLock(core.dependent_);
    auto **slot=&core.consumers_;while(*slot && *slot!=&pll.consumer)slot=&(*slot)->next;
    if(!clean || !*slot || !core.open_count_ || pll.consumer.enable_count ||
       pll.consumer.min_value || pll.consumer.max_value || pll.consumer.load_uA) {
        IOLockUnlock(core.dependent_);pll.retained=true;return finish(kIOReturnNotReady);
    }
    *slot=pll.consumer.next;pll.consumer.next=nullptr;--core.open_count_;
    IOLockUnlock(core.dependent_);pll.ready=false;pll.retired=true;
    // CPU storage remains on the existing board allocation ledger. Its rail
    // acquired no request frames and its own real consumer reference is gone.
    return finish(kIOReturnSuccess);
}
