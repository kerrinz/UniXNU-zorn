/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7OwnedArcCore.h"
#include "ZornGen7OwnedArcEnable.h"
#include "ZornGen7CoreSourceMetadata.inc"
namespace ZornGen7Rpmh {
NativeOwnedArcCore::NativeOwnedArcCore(NativeOwnedArcSource &a,IOLock *dependent,IORWLock *notifier):
 NativeOwnedArcCore(a,dependent,notifier,0){}
NativeOwnedArcCore::NativeOwnedArcCore(NativeOwnedArcSource &a,IOLock *dependent,IORWLock *notifier,size_t voter):
 arc_(a),dependent_(dependent),notifier_lock_(notifier),
 voltage_{dependent,&consumers_,&valid_ops_,&min_,&max_,&offset_,&max_step_,&n_coupled_,&n_resolved_,
 &custom_balancer_,&has_supply_,&supply_ops_,&min_dropout_,&ramp_,&descriptor_ramp_,&settling_,&settling_up_,&settling_down_},
 enable_{&use_count_,&has_gpio_,&gpio_state_,&enable_time_,&descriptor_enable_time_,&off_on_delay_,&poll_,&last_off_},
 disable_{&has_constraints_,&always_on_},notifiers_(notifier,&notifications_),
 supplier_{voltage_,enable_,a.fields_,a.voters_[voter],notifiers_,&disable_},voter_(voter){}
OwnedCoreResult NativeOwnedArcCore::prepareFirstActualCore(IORecursiveLock *startup)
{return prepareActualCore(startup);}
OwnedCoreResult NativeOwnedArcCore::prepareActualCore(IORecursiveLock *startup)
{
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    if((__builtin_arm_rsr64("DAIF")&aif) || !startup || !IORecursiveLockHaveLock(startup) || !dependent_ || !notifier_lock_)return {};
    IOLockLock(dependent_);auto done=[&]{const auto saved=result_;IOLockUnlock(dependent_);return saved;};
    if(attempted_)return done();attempted_=true;
    if((arc_.result_.assessment!=OwnedArcAssessment::FirstVoterPrepared && arc_.result_.assessment!=OwnedArcAssessment::LaterVoterPrepared) ||
       arc_.group_>=ZornGen7CoreSourceMetadata::group_count || !arc_.aggregate_lock_ || voter_>=ZornGen7CoreSourceMetadata::counts[arc_.group_] ||
       voter_>=arc_.result_.voters_initialized)return done();
    const auto &source=ZornGen7CoreSourceMetadata::groups[arc_.group_][voter_];
    if(source.upstream && (!has_supply_ || !supply_ || supply_->result_.assessment!=OwnedCoreAssessment::CoreFieldsPrepared)) {
        result_.assessment=OwnedCoreAssessment::NeedsActualSupply;return done();
    }
    if(!source.upstream && (has_supply_ || supply_))return done();
    // Fresh constraint storage from exact of_get_regulation_constraints and
    // RPMh ops augmentation. No init_data callback/of_match/GPIO
    // override exists for this exact driver + admitted source node metadata.
    min_=source.min_value;max_=source.max_value;valid_ops_=source.valid_ops;has_constraints_=true;
    if(source.apply_uV && min_ && max_) {
        IOLockLock(arc_.aggregate_lock_);
        const uint32_t selector=arc_.voters_[voter_].req.reg[0];
        if(arc_.level_count_<=0 || arc_.level_count_>16 || selector>=uint32_t(arc_.level_count_)) {
            IOLockUnlock(arc_.aggregate_lock_);return done();
        }
        // Actual ARC get-selector/list-voltage source reads, not a supplied
        // getter result or assumed initial voltage. All levels were decoded
        // from this same owned source object's actual retained file bytes.
        const int32_t current=int32_t(arc_.levels_[selector]);
        IOLockUnlock(arc_.aggregate_lock_);
        result_.source_voltage_read=true;result_.source_voltage=current;
        if(current<min_ || current>max_) {
            result_.assessment=OwnedCoreAssessment::NeedsActualMachineVoltage;return done();
        }
    }
    // Exact machine_constraints_voltage subset intersection over every
    // supported positive level; no monotonic-table or fixed-voltage assumption.
    const int32_t count=arc_.level_count_;if(count<=0 || count>16)return done();
    int32_t cmin=min_,cmax=max_;
    if(count==1 && !cmin){cmin=1;cmax=INT32_MAX;min_=cmin;max_=cmax;}
    if(cmin || cmax) {
        if(cmin<=0 || cmax<=0 || cmax<cmin) {
            result_.assessment=OwnedCoreAssessment::SourceErrorRetained;result_.source_error_available=true;result_.source_error=-22;return done();
        }
        int32_t low=INT32_MAX,high=INT32_MIN;
        for(int32_t i=0;i<count;++i) {
            const int32_t value=int32_t(arc_.levels_[i]);if(value<=0)continue;
            if(value>=cmin && value<low)low=value;if(value<=cmax && value>high)high=value;
        }
        if(high<low) {
            result_.assessment=OwnedCoreAssessment::SourceErrorRetained;result_.source_error_available=true;result_.source_error=-22;return done();
        }
        if(min_<low)min_=low;if(max_>high)max_=high;
    }
    // Exact missing-enable source inherits a real resolved upstream's
    // constraint, rather than turning a supplied regulator into always_on.
    // Any required upstream enable is performed outside startup by the owned
    // persistent operation before this child's use-count/coupling publication.
    if(arc_.levels_[0]!=0) {
        always_on_=supply_?supply_->always_on_:true;
        if(always_on_ && supply_) {
            result_.assessment=OwnedCoreAssessment::NeedsActualMachineSupplyEnable;return done();
        }
        if(always_on_){result_.source_no_enable_einval_ignored=true;use_count_+=1u;}
    }
    // Actual native self-coupling record mirrors successful no-phandle init.
    coupled_[0]=this;n_coupled_=1;n_resolved_+=1u;
    result_.assessment=OwnedCoreAssessment::CoreFieldsPrepared;return done();
}
OwnedCoreResult NativeOwnedArcCore::completeActualSupplyMachineConstraints(IORecursiveLock *startup,
    const NativeOwnedArcEnable &operation)
{
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    if((__builtin_arm_rsr64("DAIF")&aif) || !startup || !IORecursiveLockHaveLock(startup) || !dependent_)return {};
    IOLockLock(dependent_);auto done=[&]{const auto saved=result_;IOLockUnlock(dependent_);return saved;};
    if(result_.assessment!=OwnedCoreAssessment::NeedsActualMachineSupplyEnable || !always_on_ || !has_supply_ || !supply_ ||
       &operation.root_!=supply_ || &operation.consumer_!=&supply_consumer_ || !operation.attempted_ ||
       operation.result_.assessment!=OwnedSupplyEnableAssessment::ForwardReturned ||
       !operation.result_.source_return_available || operation.result_.source_return!=0)return done();
    // No-enable ARC _regulator_do_enable returns original ignored-EINVAL only
    // AFTER the real upstream regulator_enable. The borrowed operation result
    // belongs to this exact private core's embedded supply consumer.
    result_.source_no_enable_einval_ignored=true;use_count_+=1u;
    coupled_[0]=this;n_coupled_=1;n_resolved_+=1u;
    result_.assessment=OwnedCoreAssessment::CoreFieldsPrepared;return done();
}

}
