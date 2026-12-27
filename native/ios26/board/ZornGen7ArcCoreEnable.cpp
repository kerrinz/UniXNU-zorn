/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7ArcCoreEnable.h"
#include "ZornGen7NativeRegulatorTime.h"
#include <IOKit/IOLib.h>
#include <kern/clock.h>
namespace ZornGen7Rpmh {
namespace {
bool cell(const volatile void *p,size_t width)
{const uintptr_t at=reinterpret_cast<uintptr_t>(p);return at && !(at&(width-1u)) && at<=UINTPTR_MAX-(width-1u);}
bool span(const void *p,size_t n,size_t width,size_t alignment)
{const uintptr_t at=reinterpret_cast<uintptr_t>(p);return at && !(at&(alignment-1u)) && n && n<=SIZE_MAX/width && n*width-1u<=UINTPTR_MAX-at;}
}
UncoupledArcCoreEnable::UncoupledArcCoreEnable(const ActualCoreVoltageFields &c,const ActualCoreEnableFields &e,
    NativeCoreConsumer *consumer,const ActualArcFields &f,ArcVoter *voter,NativeCommandCache &cache,
    NativeReservation &reservation,NativeRegulatorNotifiers &notifiers):core_(c),enable_(e),consumer_(consumer),
    fields_(f),voter_(voter),notifiers_(notifiers),driver_(f,voter,cache,reservation){}
bool UncoupledArcCoreEnable::inputs() const
{
    const auto &c=core_;const auto &e=enable_;const auto &f=fields_;
    if (!c.dependent_lock || !cell(c.consumers,8) || !consumer_ || !cell(c.valid_ops_mask,4) ||
        !cell(c.has_supply,1) || !cell(c.n_coupled,4) || !cell(c.n_resolved,4) || !*c.n_coupled ||
        !cell(e.use_count,4) || !cell(e.has_enable_gpio,1) || !cell(e.constraint_enable_time,4) ||
        !cell(e.descriptor_enable_time,4) || !cell(e.off_on_delay,4) || !cell(e.poll_enabled_time,4) ||
        !f.aggregate_lock || f.aggregate_lock==c.dependent_lock || !cell(f.level_count,4) || !cell(f.voter_count,4)) return false;
    if (*e.has_enable_gpio && !cell(e.enable_gpio_state,1)) return false;
    const int32_t levels=*f.level_count,voters=*f.voter_count;
    if (levels<=0 || levels>16 || size_t(levels)>f.levels_capacity || voters<=0 || size_t(voters)>f.voters_capacity ||
        !span(f.levels,size_t(levels),4,4) || !span(f.voters,size_t(voters),sizeof(ArcVoter),alignof(ArcVoter))) return false;
    bool member=false;for (int32_t i=0;i<voters;++i) if (&f.voters[i]==voter_) member=true;
    if (!member) return false;
    member=false;for (auto *p=*c.consumers;p;p=p->next) if (p==consumer_) member=true;
    return member;
}
void UncoupledArcCoreEnable::returned(int32_t raw)
{result_.assessment=CoreEnableAssessment::SourceReturned;result_.source_return_available=true;result_.source_return=raw;}
int32_t UncoupledArcCoreEnable::sourceIsEnabled()
{
    if (*enable_.has_enable_gpio) return *enable_.enable_gpio_state?1:0;
    if (fields_.levels[0]!=0) {result_.source_ops_always_on=true;return 1;}
    IOLockLock(fields_.aggregate_lock);const bool enabled=voter_->req.reg[1]!=0;
    IOLockUnlock(fields_.aggregate_lock);return enabled?1:0;
}
void UncoupledArcCoreEnable::delay(uint32_t value)
{
    uint32_t ms=value/1000u,us=value%1000u;
    if (ms) {if (ms<20) us+=ms*1000u;else IOSleep(ms);}
    if (us>=10) delay_for_interval_with_leeway(us,100,1000);else IODelay(us);
    result_.delay_returned=true;
}
void UncoupledArcCoreEnable::doEnable()
{
    const uint32_t raw=*enable_.constraint_enable_time?*enable_.constraint_enable_time:*enable_.descriptor_enable_time;
    const int32_t time=int32_t(raw);result_.source_enable_time=time;result_.source_enable_time_available=true;
    const int32_t wait=time>=0?time:0; // Original actual negative enable_time warning/nonfatal0.
    if (*enable_.off_on_delay) {
        uint32_t remaining;
        if (!NativeRegulatorTime::remainingMicroseconds(enable_.last_off_nanoseconds,*enable_.off_on_delay,remaining)) {result_.assessment=CoreEnableAssessment::NeedsActualOffOnClock;return;}
        if (remaining) delay(remaining);
    }
    if (*enable_.has_enable_gpio) {result_.assessment=CoreEnableAssessment::NeedsActualEnableGpio;return;}
    result_.driver_called=true;result_.arc=driver_.enableActualVoter();
    if (!result_.arc.source_return_available) {result_.assessment=CoreEnableAssessment::NativeArcUnavailable;return;}
    if (result_.arc.source_return<0) {returned(result_.arc.source_return);return;}
    const uint32_t poll=*enable_.poll_enabled_time;
    if (poll) {
        if (poll>INT32_MAX) return; // Consumed signed-C representation,not a board interval policy.
        int32_t remaining=wait;
        while (remaining>0) {
            delay(poll);
            if (sourceIsEnabled()) break; // ARC has no get_status callback.
            remaining-=int32_t(poll);
        }
        if (remaining<=0) {returned(-110);return;}
    } else delay(uint32_t(wait));
    const NativeVoltageNotification event{0x1000,nullptr,false,0};
    result_.notification=notifiers_.callActual(event);
    if (!result_.notification.actual_return_available) {result_.assessment=CoreEnableAssessment::NativeNotifierUnavailable;return;}
    returned(0); // Actual returned notifier code ignored as original _regulator_enable.
}
CoreEnableResult UncoupledArcCoreEnable::enableActual()
{
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    if ((__builtin_arm_rsr64("DAIF")&aif)!=0) return {};
    if (attempted_) return result_;
    if (!core_.dependent_lock) {attempted_=true;return result_;}
    IOLockLock(core_.dependent_lock);
    if (!inputs()) {attempted_=true;IOLockUnlock(core_.dependent_lock);return result_;}
    if (*enable_.use_count==0 && *core_.has_supply) {
        attempted_=true;result_.assessment=CoreEnableAssessment::NeedsActualSupplyEnable;
        IOLockUnlock(core_.dependent_lock);return result_;
    }
    const CoreEnableResult saved=enableActualLockedAfterSupply();
    IOLockUnlock(core_.dependent_lock);return saved;
}
CoreEnableResult UncoupledArcCoreEnable::enableActualLockedAfterSupply()
{
    if(attempted_)return result_;attempted_=true;
    if(!inputs())return result_;
    do {
        if (*core_.n_coupled>1) {
            if (*core_.n_resolved<*core_.n_coupled) returned(-1);
            else result_.assessment=CoreEnableAssessment::NeedsActualCoupledBalance;
            break;
        }
        consumer_->enable_count+=1u;result_.consumer_charged=true;
        // Exact ARC ops have neither get_optimum_mode nor set_load,so original
        // drms_uA_update returns0 even for actual load/count-first transition.
        if (*enable_.use_count==0) {
            const int32_t enabled=sourceIsEnabled();
            if (enabled==0) {
                if (!(*core_.valid_ops_mask&8u)) returned(-1);
                else doEnable();
                if (!result_.source_return_available) break;
                if (result_.source_return<0) {
                    // Original _handle_consumer_disable underflow refusal is ignored;
                    // otherwise only CPU charge undone,ARC DRMS remains original no-op.
                    if (consumer_->enable_count) consumer_->enable_count-=1u;
                    break;
                }
            }
        }
        *enable_.use_count=*enable_.use_count+1u;result_.use_count_published=true;returned(0);
    } while (false);
    return result_;
}
}
