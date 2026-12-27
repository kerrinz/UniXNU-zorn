/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7ArcCoreDisable.h"
#include "ZornGen7NativeRegulatorTime.h"
namespace ZornGen7Rpmh {
namespace {
bool cell(const volatile void *p,size_t width)
{const uintptr_t at=reinterpret_cast<uintptr_t>(p);return at && !(at&(width-1u)) && at<=UINTPTR_MAX-(width-1u);}
bool span(const void *p,size_t n,size_t width,size_t alignment)
{const uintptr_t at=reinterpret_cast<uintptr_t>(p);return at && !(at&(alignment-1u)) && n && n<=SIZE_MAX/width && n*width-1u<=UINTPTR_MAX-at;}
}
UncoupledArcCoreDisable::UncoupledArcCoreDisable(const ActualCoreVoltageFields &c,const ActualCoreEnableFields &e,const ActualCoreDisableFields &d,
    NativeCoreConsumer *consumer,const ActualArcFields &f,ArcVoter *voter,NativeCommandCache &cache,NativeReservation &reservation,NativeRegulatorNotifiers &notifiers)
    :core_(c),enable_(e),disable_(d),consumer_(consumer),fields_(f),voter_(voter),cache_(cache),reservation_(reservation),notifiers_(notifiers),driver_(f,voter,cache,reservation){}
bool UncoupledArcCoreDisable::sameActualBindings(const ActualCoreVoltageFields &c,const ActualCoreEnableFields &e,NativeCoreConsumer *consumer,
    const ActualArcFields &f,ArcVoter *voter,NativeCommandCache &cache,NativeReservation &reservation,NativeRegulatorNotifiers &notifiers) const
{
    return consumer_==consumer && voter_==voter && &cache_==&cache && &reservation_==&reservation && &notifiers_==&notifiers &&
        core_.dependent_lock==c.dependent_lock && core_.consumers==c.consumers && core_.valid_ops_mask==c.valid_ops_mask &&
        core_.has_supply==c.has_supply && core_.n_coupled==c.n_coupled && core_.n_resolved==c.n_resolved &&
        enable_.use_count==e.use_count && enable_.has_enable_gpio==e.has_enable_gpio && enable_.enable_gpio_state==e.enable_gpio_state &&
        enable_.off_on_delay==e.off_on_delay && enable_.last_off_nanoseconds==e.last_off_nanoseconds &&
        fields_.aggregate_lock==f.aggregate_lock && fields_.voters==f.voters && fields_.voter_count==f.voter_count &&
        fields_.levels==f.levels && fields_.level_count==f.level_count && fields_.command_db_address==f.command_db_address &&
        fields_.always_wait_for_ack==f.always_wait_for_ack && fields_.next_wait_for_ack==f.next_wait_for_ack &&
        fields_.sleep_request_sent==f.sleep_request_sent && fields_.aggr_active==f.aggr_active && fields_.aggr_sleep==f.aggr_sleep;
}
bool UncoupledArcCoreDisable::inputs() const
{
    const auto &c=core_;const auto &e=enable_;const auto &f=fields_;
    if (!c.dependent_lock || !cell(c.consumers,8) || !consumer_ || !cell(e.use_count,4) ||
        !cell(disable_.has_constraints,1) || !cell(c.has_supply,1) || !cell(c.n_coupled,4) || !*c.n_coupled ||
        !f.aggregate_lock || f.aggregate_lock==c.dependent_lock || !cell(f.level_count,4) || !cell(f.voter_count,4)) return false;
    const int32_t levels=*f.level_count,voters=*f.voter_count;
    if (levels<=0 || levels>16 || size_t(levels)>f.levels_capacity || voters<=0 || size_t(voters)>f.voters_capacity ||
        !span(f.levels,size_t(levels),4,4) || !span(f.voters,size_t(voters),sizeof(ArcVoter),alignof(ArcVoter))) return false;
    bool member=false;for (int32_t i=0;i<voters;++i) if (&f.voters[i]==voter_) member=true;if (!member) return false;
    member=false;for (auto *p=*c.consumers;p;p=p->next) if (p==consumer_) member=true;return member;
}
void UncoupledArcCoreDisable::returned(int32_t raw)
{result_.assessment=CoreDisableAssessment::SourceReturned;result_.source_return_available=true;result_.source_return=raw;}
bool UncoupledArcCoreDisable::notify(uint64_t action)
{
    const NativeVoltageNotification event{action,nullptr,false,0};result_.last_notification=notifiers_.callActual(event);
    if (!result_.last_notification.actual_return_available) {result_.assessment=CoreDisableAssessment::NativeNotifierUnavailable;return false;}return true;
}
bool UncoupledArcCoreDisable::doDisable(int32_t &raw)
{
    const auto &e=enable_;raw=0;
    if (!cell(e.has_enable_gpio,1)) return false;
    if (*e.has_enable_gpio) {
        if (!cell(e.enable_gpio_state,1)) return false;
        if (*e.enable_gpio_state) {result_.assessment=CoreDisableAssessment::NeedsActualDisableGpio;return false;}
    } else if (fields_.levels[0]==0) {
        result_.driver_called=true;result_.arc=driver_.changeActualRegister(1,0,false);
        if (!result_.arc.source_return_available) {result_.assessment=CoreDisableAssessment::NativeArcUnavailable;return false;}
        raw=result_.arc.source_return;if (raw!=0) return true;
    } else result_.source_ops_no_disable=true; // Exact init_vreg removes disable with no OFF level.
    if (!cell(e.off_on_delay,4)) return false;
    if (*e.off_on_delay) {
        if (!cell(e.last_off_nanoseconds,8)) {result_.assessment=CoreDisableAssessment::NativeLastOffUnavailable;return false;}
        uint64_t actual;if (!NativeRegulatorTime::nowNanoseconds(actual)) {result_.assessment=CoreDisableAssessment::NativeLastOffUnavailable;return false;}
        __atomic_store_n(e.last_off_nanoseconds,actual,__ATOMIC_RELAXED);result_.last_off_recorded=true;
    }
    return true;
}
CoreDisableResult UncoupledArcCoreDisable::disableActual()
{
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    if ((__builtin_arm_rsr64("DAIF")&aif)!=0 || attempted_) return {};
    if (!core_.dependent_lock) {attempted_=true;return result_;}
    IOLockLock(core_.dependent_lock);
    const CoreDisableResult saved=disableActualLocked();
    IOLockUnlock(core_.dependent_lock);
    return saved;
}
CoreDisableResult UncoupledArcCoreDisable::disableActualLocked()
{
    if (attempted_) return {};
    attempted_=true;
    auto finish=[&] {return result_;};
    if (!inputs()) return finish();const uint32_t count=*enable_.use_count;
    if (!count) {returned(-5);return finish();}
    bool may_disable=false;
    if (count==1 && *disable_.has_constraints) {
        if (!cell(disable_.constraint_always_on,1)) return finish();may_disable=!*disable_.constraint_always_on;
    }
    int32_t raw=0;
    if (count==1 && may_disable) {
        if (!cell(core_.valid_ops_mask,4)) return finish();
        if (*core_.valid_ops_mask&8u) {
            if (!notify(0x400)) return finish();
            if (result_.last_notification.actual_return&0x8000) {returned(-22);return finish();}
            if (!doDisable(raw)) return finish();
            if (raw<0) {if (!notify(0x800)) return finish();returned(raw);return finish();}
            if (!notify(0x80)) return finish(); // Actual code ignored as source;raw positive stays positive.
        }
        *enable_.use_count=0;result_.use_count_published=true;
    } else if (count>1) {*enable_.use_count=count-1u;result_.use_count_published=true;}
    if (raw==0) {
        if (!consumer_->enable_count) {returned(-22);return finish();}
        consumer_->enable_count-=1u;result_.consumer_decremented=true;
        // Exact ARC ops has neither get_optimum_mode nor set_load;source DRMS
        // returns0 even when actual load is removed at consumer count0.
    }
    if (raw==0 && *core_.n_coupled>1) {result_.assessment=CoreDisableAssessment::NeedsActualCoupledBalance;return finish();}
    if (raw==0 && *enable_.use_count==0 && *core_.has_supply) {result_.assessment=CoreDisableAssessment::NeedsActualSupplyDisable;return finish();}
    returned(raw);return finish();
}
}
