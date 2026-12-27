/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7ArcCoreVoltage.h"
#include <IOKit/IOLib.h>
#include <kern/clock.h>
namespace ZornGen7Rpmh {
namespace {
bool cell(const volatile void *p,size_t width)
{const uintptr_t at=reinterpret_cast<uintptr_t>(p);return at && !(at&(width-1u)) && at<=UINTPTR_MAX-(width-1u);}
bool span(const void *p,size_t count,size_t width,size_t alignment)
{const uintptr_t at=reinterpret_cast<uintptr_t>(p);return at && !(at&(alignment-1u)) && count && count<=SIZE_MAX/width && count*width-1u<=UINTPTR_MAX-at;}
bool integer(int64_t raw,int32_t &value)
{if (raw<INT32_MIN || raw>INT32_MAX) return false;value=int32_t(raw);return true;}
}
UncoupledArcCoreVoltage::UncoupledArcCoreVoltage(const ActualCoreVoltageFields &c,NativeCoreConsumer *consumer,
    const ActualArcFields &f,ArcVoter *voter,NativeCommandCache &cache,NativeReservation &reservation,
    NativeRegulatorNotifiers &notifiers):core_(c),consumer_(consumer),fields_(f),voter_(voter),
    notifiers_(notifiers),driver_(f,voter,cache,reservation){}
bool UncoupledArcCoreVoltage::inputs(int32_t &levels) const
{
    const auto &c=core_;const auto &f=fields_;
    if (!c.dependent_lock || !cell(c.consumers,8) || !consumer_ || !cell(c.valid_ops_mask,4) ||
        !cell(c.constraint_min,4) || !cell(c.constraint_max,4) || !cell(c.offset,4) || !cell(c.max_step,4) ||
        !cell(c.n_coupled,4) || !cell(c.n_resolved,4) || !cell(c.has_custom_balancer,1) ||
        !cell(c.has_supply,1) || !cell(c.min_dropout,4) || !cell(c.constraint_ramp,4) ||
        !cell(c.descriptor_ramp,4) || !cell(c.settling,4) || !cell(c.settling_up,4) || !cell(c.settling_down,4) ||
        !f.aggregate_lock || c.dependent_lock==f.aggregate_lock || !cell(f.level_count,4) ||
        !cell(f.voter_count,4)) return false;
    if (*c.has_supply && !cell(c.supply_valid_ops_mask,4)) return false;
    levels=*f.level_count;const int32_t voters=*f.voter_count;
    if (levels<=0 || levels>16 || size_t(levels)>f.levels_capacity || voters<=0 ||
        size_t(voters)>f.voters_capacity || !span(f.levels,size_t(levels),4,4) ||
        !span(f.voters,size_t(voters),sizeof(ArcVoter),alignof(ArcVoter))) return false;
    bool member=false;for (int32_t i=0;i<voters;++i) if (&f.voters[i]==voter_) member=true;
    if (!member) return false;
    for (int32_t i=0;i<levels;++i) if (f.levels[i]>UINT16_MAX) return false; // Actual2byte aux producer.
    member=false;for (auto *p=*c.consumers;p;p=p->next) if (p==consumer_) member=true;
    return member;
}
bool UncoupledArcCoreVoltage::getSourceVoltage(int32_t levels,int32_t &value) const
{
    IOLockLock(fields_.aggregate_lock);
    const int32_t selector=int32_t(voter_->req.reg[0]);
    IOLockUnlock(fields_.aggregate_lock);
    if (selector<0) {value=selector;return true;}
    const int32_t listed=selector<levels?int32_t(fields_.levels[selector]):0;
    return integer(int64_t(listed)-*core_.offset,value);
}
bool UncoupledArcCoreVoltage::sourceEnabled() const
{
    // init_vreg removes ARC is_enabled when actual OFF level is unsupported;
    // core then returns1. This is source software state,not physical rail proof.
    if (fields_.levels[0]!=0) return true;
    IOLockLock(fields_.aggregate_lock);const bool enabled=voter_->req.reg[1]!=0;
    IOLockUnlock(fields_.aggregate_lock);return enabled;
}
void UncoupledArcCoreVoltage::returnSource(int32_t raw)
{result_.assessment=CoreVoltageAssessment::SourceReturned;result_.source_return_available=true;result_.source_return=raw;}
bool UncoupledArcCoreVoltage::notify(uint64_t action,const NativePreVoltageData *pre,bool scalar,uint64_t bits)
{
    const NativeVoltageNotification notification{action,pre,scalar,bits};
    result_.last_notification=notifiers_.callActual(notification);
    if (!result_.last_notification.actual_return_available) {
        result_.assessment=CoreVoltageAssessment::NativeNotifierUnavailable;return false;
    }
    return true;
}
void UncoupledArcCoreVoltage::settle(uint32_t delay)
{
    uint32_t ms=delay/1000u,us=delay%1000u;
    if (ms>0) {if (ms<20) us+=ms*1000u;else IOSleep(ms);}
    if (us>=10) delay_for_interval_with_leeway(us,100,1000);else IODelay(us);
    result_.settling_call_returned=true;
}
void UncoupledArcCoreVoltage::setDriverRange(int32_t min_value,int32_t max_value,int32_t levels)
{
    int32_t old=0;if (!getSourceVoltage(levels,old)) return;
    int32_t low=0,high=0;
    if (!integer(int64_t(min_value)+*core_.offset,low) || !integer(int64_t(max_value)+*core_.offset,high)) return;
    int32_t best=INT32_MAX,selector=0;
    for (int32_t i=0;i<levels;++i) {
        const int32_t value=int32_t(fields_.levels[i]);
        if (value<best && value>=low && value<=high) {best=value;selector=i;}
    }
    if (best==INT32_MAX) {returnSource(-22);return;}
    if (!(low<=best && high>=best)) {returnSource(-22);return;}
    int32_t before=0;if (!getSourceVoltage(levels,before)) return;
    const NativePreVoltageData pre{uint64_t(int64_t(before)),uint64_t(int64_t(best)),uint64_t(int64_t(best))};
    if (!notify(0x100,&pre,false,0)) return;
    if (result_.last_notification.actual_return&0x8000) {returnSource(-22);return;}
    result_.driver_called=true;result_.arc=driver_.setActualAdmittedSelector(uint32_t(selector));
    if (!result_.arc.source_return_available) {result_.assessment=CoreVoltageAssessment::NativeArcUnavailable;return;}
    if (result_.arc.source_return) {
        const int32_t raw=result_.arc.source_return;
        if (!notify(0x200,nullptr,true,pre.old_value)) return;
        returnSource(raw);return;
    }
    uint32_t delay=0;
    if (old!=best) {
        uint32_t ramp=*core_.constraint_ramp;
        if (!ramp) ramp=*core_.descriptor_ramp;
        if (ramp) {
            const int64_t difference=int64_t(best)-old;
            const uint64_t distance=difference<0?uint64_t(-difference):uint64_t(difference);
            // Preserve admitted original abs(int) domain,not a new voltage limit.
            if (distance>INT32_MAX) return;
            delay=uint32_t((distance+ramp-1u)/ramp);
        } else if (*core_.settling) delay=*core_.settling;
        else if (*core_.settling_up && best>old) delay=*core_.settling_up;
        else if (*core_.settling_down && best<old) delay=*core_.settling_down;
    }
    settle(delay);
    if (best>=0 && !notify(0x40,nullptr,true,uint64_t(uint32_t(best)))) return;
    returnSource(0); // Actual source driver return+settling+notification calls only.
}
CoreVoltageResult UncoupledArcCoreVoltage::setActualRange(int32_t min_value,int32_t max_value)
{
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    if ((__builtin_arm_rsr64("DAIF")&aif)!=0) return {};
    if(attempted_)return result_;
    if(!core_.dependent_lock){attempted_=true;return result_;}
    IOLockLock(core_.dependent_lock);
    const CoreVoltageResult saved=setActualRangeLocked(min_value,max_value);
    IOLockUnlock(core_.dependent_lock);return saved;
}
CoreVoltageResult UncoupledArcCoreVoltage::setActualRangeLocked(int32_t min_value,int32_t max_value)
{
    if(attempted_)return result_;attempted_=true;
    int32_t levels=0;
    if(!inputs(levels) || min_value>max_value)return result_;
    const int32_t old_min=consumer_->min_value,old_max=consumer_->max_value;
    if (old_min==min_value && old_max==max_value) {returnSource(0);return result_;}
    if (!(*core_.valid_ops_mask&1u)) {
        int32_t current=0;
        if (!getSourceVoltage(levels,current)) {return result_;}
        if (min_value<=current && current<=max_value) {
            consumer_->min_value=min_value;consumer_->max_value=max_value;result_.consumer_range_changed=true;
            returnSource(0);return result_;
        }
        returnSource(-1);return result_;
    }
    if (max_value>*core_.constraint_max) max_value=*core_.constraint_max;
    if (min_value<*core_.constraint_min) min_value=*core_.constraint_min;
    if (min_value>max_value) {returnSource(-22);return result_;}
    consumer_->min_value=min_value;consumer_->max_value=max_value;result_.consumer_range_changed=true;
    do {
        if (*core_.n_resolved<*core_.n_coupled) {returnSource(-1);break;}
        if (*core_.has_custom_balancer || *core_.n_coupled!=1) {
            result_.assessment=CoreVoltageAssessment::NeedsActualCoupledVoltage;break;
        }
        int32_t low=*core_.constraint_min,high=*core_.constraint_max;
        for (auto *p=*core_.consumers;p;p=p->next) {
            if (!p->min_value && !p->max_value) continue;
            if (high>p->max_value) high=p->max_value;
            if (low<p->min_value) low=p->min_value;
        }
        if (low>high) {returnSource(-22);break;}
        int32_t balance_current=-1;
        if (*core_.max_step && sourceEnabled()) {
            if (!getSourceVoltage(levels,balance_current)) break;
            if (balance_current<0) {returnSource(balance_current);break;}
            const int64_t change=int64_t(low)-balance_current;
            const uint64_t distance=change<0?uint64_t(-change):uint64_t(change);
            if (*core_.max_step<0 || distance>uint32_t(*core_.max_step)) {
                result_.assessment=CoreVoltageAssessment::NeedsActualStepSequence;break;
            }
        }
        // Actual max-step helper may have populated current;otherwise source-1.
        // Source balance delta0 chooses no candidate/no notifier/driver operation.
        if (low==balance_current) {returnSource(0);break;}
        if (*core_.has_supply && (*core_.supply_valid_ops_mask&1u) && *core_.min_dropout) {
            result_.assessment=CoreVoltageAssessment::NeedsActualSupplyVoltage;break;
        }
        setDriverRange(low,high,levels);
    } while (false);
    if (result_.source_return_available && result_.source_return<0) {
        consumer_->min_value=old_min;consumer_->max_value=old_max;
    }
    return result_;
}
}
