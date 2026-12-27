/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7OwnedArcVoltage.h"
namespace ZornGen7Rpmh {
NativeOwnedArcVoltage::NativeOwnedArcVoltage(NativeOwnedArcEnable &dependencies,
    NativeCommandCache &cache,NativeReservation &reservation):dependencies_(dependencies),
    operation_(dependencies.root_.voltage_,&dependencies.consumer_,dependencies.root_.supplier_.arc,
        &dependencies.root_.supplier_.voter,cache,reservation,dependencies.root_.notifiers_){}
OwnedSupplyVoltageResult NativeOwnedArcVoltage::setActualRange(int32_t min_value,int32_t max_value)
{
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    auto &d=dependencies_;
    if((__builtin_arm_rsr64("DAIF")&aif) || !d.startup_ || IORecursiveLockHaveLock(d.startup_) || !d.prepared_)return result_;
    if(attempted_)return result_;attempted_=true;
    if(!d.lockActualDependencies()){result_.assessment=OwnedSupplyVoltageAssessment::NeedsActualDependencies;return result_;}
    result_.dependencies_locked=uint32_t(d.count_);
    result_.last=operation_.setActualRangeLocked(min_value,max_value);
    d.unlockActualDependencies();
    if(!result_.last.source_return_available){result_.assessment=OwnedSupplyVoltageAssessment::NativeVoltageUnavailable;return result_;}
    result_.source_return_available=true;result_.source_return=result_.last.source_return;
    result_.assessment=result_.source_return?OwnedSupplyVoltageAssessment::ForwardErrorRetained:OwnedSupplyVoltageAssessment::ForwardReturned;
    return result_;
}
}
