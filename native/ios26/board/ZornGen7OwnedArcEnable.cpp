/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7OwnedArcEnable.h"
#include "ZornGen7CoreSupplyPresence333.h"
namespace ZornGen7Rpmh {
NativeOwnedArcEnable::Frame::Frame(NativeOwnedArcCore &c,NativeCoreConsumer &consumer,
    NativeCommandCache &cache,NativeReservation &reservation):core(c),consumer(consumer),
    operation(c.voltage_,c.enable_,&consumer,c.arc_.fields_,&c.arc_.voters_[c.voter_],cache,reservation,c.notifiers_){}
NativeOwnedArcEnable::NativeOwnedArcEnable(NativeOwnedArcCore &core,NativeCoreConsumer &consumer,
    NativeCommandCache &cache,NativeReservation &reservation,IORecursiveLock *startup):
    root_(core),consumer_(consumer),cache_(cache),reservation_(reservation),startup_(startup){}
bool NativeOwnedArcEnable::prepareActualHeldStartup()
{
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    if((__builtin_arm_rsr64("DAIF")&aif) || !startup_ || !IORecursiveLockHaveLock(startup_) || prepared_ || count_)return false;
    size_t source_nodes=0;
    for(size_t i=0;i<ZornGen7CoreSourceMetadata::group_count;++i)source_nodes+=ZornGen7CoreSourceMetadata::counts[i];
    static_assert(capacity==13,"retained native source composition");
    if(source_nodes!=capacity)return false;
    auto *core=&root_;auto *consumer=&consumer_;
    while(core) {
        if(count_==capacity || !core->dependent_ || core->result_.assessment!=OwnedCoreAssessment::CoreFieldsPrepared)return false;
        for(size_t i=0;i<count_;++i)if(&frames_[i]->core==core || locks_[i]==core->dependent_)return false;
        // The metadata and live registered supply fields must agree. Missing
        // acquisition cannot be hidden by passing an absent-supply view.
        bool hasUpstream = false;
        if (!ZornGen7CoreSourceMetadata::readSupplyPresence(core->arc_.group_, core->voter_, hasUpstream) ||
            hasUpstream != core->has_supply_ || core->has_supply_ != (core->supply_ != nullptr)) {
            result_.assessment=OwnedSupplyEnableAssessment::NeedsActualSupply;return false;
        }
        frames_[count_]=::new(slots_[count_].bytes) Frame(*core,*consumer,cache_,reservation_);
        locks_[count_]=core->dependent_;++count_;
        consumer=&core->supply_consumer_;core=core->supply_;
    }
    for(size_t i=1;i<count_;++i) {
        auto *key=locks_[i];size_t j=i;
        while(j && reinterpret_cast<uintptr_t>(locks_[j-1])>reinterpret_cast<uintptr_t>(key)) {
            locks_[j]=locks_[j-1];--j;
        }
        locks_[j]=key;
    }
    prepared_=true;return true;
}
bool NativeOwnedArcEnable::enableAt(size_t i)
{
    auto &f=*frames_[i];
    if(!f.operation.inputs())return false;
    if(f.core.use_count_==0 && f.core.has_supply_) {
        if(i+1u==count_ || &frames_[i+1u]->core!=f.core.supply_ ||
           &frames_[i+1u]->consumer!=&f.core.supply_consumer_) {
            result_.assessment=OwnedSupplyEnableAssessment::NeedsActualSupply;return false;
        }
        if(!enableAt(i+1u))return false;
    }
    result_.last=f.operation.enableActualLockedAfterSupply();
    if(!result_.last.source_return_available) {
        result_.assessment=OwnedSupplyEnableAssessment::NativeEnableUnavailable;return false;
    }
    ++result_.enable_calls_returned;
    if(result_.last.source_return) {
        result_.assessment=OwnedSupplyEnableAssessment::ForwardErrorRetained;
        result_.source_return_available=true;result_.source_return=result_.last.source_return;return false;
    }
    return true;
}
OwnedSupplyEnableResult NativeOwnedArcEnable::enableActual()
{
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    if((__builtin_arm_rsr64("DAIF")&aif) || !startup_ || IORecursiveLockHaveLock(startup_) || !prepared_)return result_;
    if(attempted_)return result_;attempted_=true;
    if(!lockActualDependencies()){result_.assessment=dependency_assessment_;return result_;}
    result_.dependencies_locked=uint32_t(count_);
    if(enableAt(0)) {
        result_.assessment=OwnedSupplyEnableAssessment::ForwardReturned;
        result_.source_return_available=true;result_.source_return=0;
    }
    unlockActualDependencies();return result_;
}
OwnedSupplyDisableResult NativeOwnedArcEnable::disableActual(
    UncoupledArcCoreDisable *const *operations, size_t count)
{
    OwnedSupplyDisableResult out{};
    if (!operations || count != count_ || !count ||
        result_.assessment != OwnedSupplyEnableAssessment::ForwardReturned ||
        !result_.source_return_available || result_.source_return || !lockActualDependencies()) return out;

    // Validate the full normal-release chain before allowing a leaf change.
    // Its locks stay held across the leaf's use-count transition and the
    // corresponding disable of the real parent consumer, if triggered.
    for (size_t i = 0; i < count; ++i) {
        auto &frame = *frames_[i];
        auto *operation = operations[i];
        if (!operation || operation->attempted_ ||
            !operation->sameActualBindings(frame.core.voltage_, frame.core.enable_, &frame.consumer,
                frame.core.supplier_.arc, &frame.core.supplier_.voter, cache_, reservation_, frame.core.notifiers_) ||
            operation->disable_.has_constraints != frame.core.disable_.has_constraints ||
            operation->disable_.constraint_always_on != frame.core.disable_.constraint_always_on ||
            !operation->inputs()) {
            unlockActualDependencies();
            return out;
        }
    }
    for (size_t i = 0; i < count; ++i) {
        auto &frame = *frames_[i];
        out.last = operations[i]->disableActualLocked();
        if (out.last.source_return_available) {
            ++out.calls_returned;
            out.source_return_available = true;
            out.source_return = out.last.source_return;
            break;
        }
        if (out.last.assessment != CoreDisableAssessment::NeedsActualSupplyDisable ||
            !out.last.consumer_decremented || !out.last.use_count_published || frame.core.use_count_ ||
            i + 1 == count || frame.core.supply_ != &frames_[i + 1]->core ||
            &frame.core.supply_consumer_ != &frames_[i + 1]->consumer) break;
        ++out.calls_returned;
    }
    unlockActualDependencies();
    return out;
}

bool NativeOwnedArcEnable::lockActualDependencies()
{
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    if((__builtin_arm_rsr64("DAIF")&aif) || !startup_ || IORecursiveLockHaveLock(startup_) || !prepared_ || dependency_locks_held_)return false;
    dependency_assessment_=OwnedSupplyEnableAssessment::InputUnavailable;
    for(size_t i=0;i<count_;++i)IOLockLock(locks_[i]);
    dependency_locks_held_=true;bool admitted=true;
    for(size_t i=0;i<count_;++i) {
        auto &c=frames_[i]->core;
        if(c.custom_balancer_ || c.n_coupled_!=1 || c.n_resolved_!=1 || c.coupled_[0]!=&c) {
            dependency_assessment_=OwnedSupplyEnableAssessment::NeedsActualCoupling;admitted=false;break;
        }
        if(!frames_[i]->operation.inputs()){admitted=false;break;}
    }
    if(!admitted)unlockActualDependencies();return admitted;
}
void NativeOwnedArcEnable::unlockActualDependencies()
{
    if(!dependency_locks_held_)return;
    for(size_t i=count_;i>0;--i)IOLockUnlock(locks_[i-1u]);
    dependency_locks_held_=false;
}

}
