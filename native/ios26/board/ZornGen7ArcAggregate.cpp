/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7ArcAggregate.h"
namespace ZornGen7Rpmh {
namespace {
bool span(const volatile void *p,size_t count,size_t width,size_t alignment)
{
    const uintptr_t at=reinterpret_cast<uintptr_t>(p);
    return at && !(at&(alignment-1u)) && count && width &&
        count<=SIZE_MAX/width && count*width-1u<=UINTPTR_MAX-at;
}
}
ArcOperation::ArcOperation(const ActualArcFields &f,ArcVoter *v,NativeCommandCache &cache,NativeReservation &reservation)
    :fields_(f),voter_(v),cache_(cache),synchronous_(reservation),asynchronous_(reservation){}
bool ArcOperation::inputs(int32_t &voters,int32_t &levels) const
{
    const auto &f=fields_;
    if (!f.aggregate_lock || !span(f.voter_count,1,4,4) || !span(f.level_count,1,4,4) ||
        !span(f.command_db_address,1,4,4) || !span(f.always_wait_for_ack,1,1,1) ||
        !span(f.next_wait_for_ack,1,1,1) || !span(f.sleep_request_sent,1,1,1) ||
        !span(f.aggr_active,1,sizeof(ArcRequest),alignof(ArcRequest)) ||
        !span(f.aggr_sleep,1,sizeof(ArcRequest),alignof(ArcRequest))) return false;
    voters=*f.voter_count;levels=*f.level_count;
    if (voters<=0 || size_t(voters)>f.voters_capacity || levels<=0 || levels>16 ||
        size_t(levels)>f.levels_capacity ||
        !span(f.voters,size_t(voters),sizeof(ArcVoter),alignof(ArcVoter)) ||
        !span(f.levels,size_t(levels),4,4) || !*f.command_db_address) return false;
    for (int32_t i=0;i<voters;++i) if (&f.voters[i]==voter_) return true;
    return false; // Shape/membership never native rail/resource ownership.
}
void ArcOperation::aggregate(int32_t count)
{
    // Exact source req_active/req_sleep zero initialization for this attempt.
    // These zeros are max-reduction identities,NOT chosen native initial votes.
    active_={};sleep_={};
    for (int32_t i=0;i<count;++i) {
        const auto &v=fields_.voters[i];
        if (v.set_active) {
            for (uint32_t j=0;j<2;++j) if (v.req.reg[j]>active_.reg[j]) active_.reg[j]=v.req.reg[j];
            active_.valid|=v.req.valid;
        }
        if (v.set_sleep) {
            for (uint32_t j=0;j<2;++j) if (v.req.reg[j]>sleep_.reg[j]) sleep_.reg[j]=v.req.reg[j];
            sleep_.valid|=v.req.valid;
        }
    }
    ArcRequest *requests[2]={&active_,&sleep_};
    for (ArcRequest *p : requests) {
        if (fields_.levels[0]==0) {
            if (p->valid&2u) {if (!p->reg[1]) p->reg[0]=0;}
            else p->valid&=~1u;
        }
        p->valid&=~2u;
    }
}
bool ArcOperation::cacheActualCommand(NativeCacheState state)
{
    result_.last_cache=cache_.cacheActual(state,&command_,1);
    const auto &cached=result_.last_cache;
    if (!cached.source_return_available || (cached.source_return==0 &&
        cached.assessment!=NativeCacheAssessment::SourceCacheReturned)) {
        result_.assessment=ArcAssessment::NativeCacheUnavailable;return false;
    }
    if (cached.source_return) {
        result_.assessment=ArcAssessment::SourceCallbackReturned;
        result_.source_return_available=true;result_.source_return=cached.source_return;return false;
    }
    return true;
}
void ArcOperation::sendActualAggregate(uint32_t address)
{
    auto &f=fields_;
    bool differs=*f.sleep_request_sent;
    bool wait=*f.always_wait_for_ack || *f.next_wait_for_ack;
    bool resend=false;
    // ARC max_reg_index==2 after pseudo-enable invalidation. No VRM reordering.
    if (!*f.sleep_request_sent) {
        for (uint32_t i=0;i<2;++i) {
            if (active_.reg[i]!=sleep_.reg[i] && (sleep_.valid&(1u<<i))) {
                differs=true;resend=true;break;
            }
        }
    }
    if (differs) {
        for (uint32_t i=0;i<2;++i) {
            if ((sleep_.valid&(1u<<i)) && (!(f.aggr_sleep->valid&(1u<<i)) ||
                f.aggr_sleep->reg[i]!=sleep_.reg[i])) {
                command_.addr=address+i*4u;command_.data=sleep_.reg[i];command_.wait=1;
                if (!cacheActualCommand(NativeCacheState::Sleep)) return;
                *f.sleep_request_sent=true;*f.aggr_sleep=sleep_;
                result_.sleep_cache_updated=true;
                break; // ARC only register0 survives;source real_max==1.
            }
        }
    }
    // Only real ARC register0 survives pseudo-enable invalidation.
    const bool changed=(active_.valid&1u) && (!(f.aggr_active->valid&1u) ||
        f.aggr_active->reg[0]!=active_.reg[0] || resend);
    result_.active_command_needed=changed;
    if (!changed) {
        result_.assessment=ArcAssessment::SourceCallbackReturned;
        result_.source_return_available=true;result_.source_return=0;return;
    }
    if (active_.reg[0]>f.aggr_active->reg[0]) wait=true;
    command_.addr=address;command_.data=active_.reg[0];command_.wait=1;
    if (differs) {
        if (!cacheActualCommand(NativeCacheState::WakeOnly)) return;
        result_.wake_cache_returned=true;
    }
    if (!cacheActualCommand(NativeCacheState::ActiveOnly)) return;
    if (wait) {
        result_.native_sync_called=true;
        result_.synchronous=synchronous_.beginAndWaitActual(&command_,1);
        const auto &sent=result_.synchronous;
        if (!sent.source_return_available || (sent.source_return==0 &&
            sent.assessment!=SyncAssessment::SourceRpmhWriteReturned)) {
            result_.assessment=ArcAssessment::NativeSyncUnavailable;return;
        }
        result_.source_return_available=true;result_.source_return=sent.source_return;
    } else {
        result_.native_async_called=true;
        result_.asynchronous=asynchronous_.beginActualActive(&command_,1);
        const auto &sent=result_.asynchronous;
        if (!sent.source_return_available || (sent.source_return==0 &&
            sent.assessment!=AsyncAssessment::SourceRpmhAsyncPosted)) {
            result_.assessment=ArcAssessment::NativeAsyncUnavailable;return;
        }
        result_.source_return_available=true;result_.source_return=sent.source_return;
    }
    result_.assessment=ArcAssessment::SourceCallbackReturned;
    if (result_.source_return) return;
    *f.aggr_active=active_;*f.next_wait_for_ack=false;
    result_.active_cache_updated=true;
}
ArcResult ArcOperation::changeActualRegister(uint32_t index,uint32_t value,bool selector)
{
    // Root invokes one native sender once;no concurrent/reentrant calls allowed.
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    if ((__builtin_arm_rsr64("DAIF")&aif)!=0) return {};
    if (attempted_) return result_;attempted_=true;
    if (!fields_.aggregate_lock) return result_;
    IOLockLock(fields_.aggregate_lock);
    int32_t count=0,levels=0;
    if (!inputs(count,levels)) {IOLockUnlock(fields_.aggregate_lock);return result_;}
    if (selector && value>=uint32_t(levels)) {
        result_.assessment=ArcAssessment::ActualSelectorAdmissionUnavailable;
        IOLockUnlock(fields_.aggregate_lock);return result_; // Not invented source errno.
    }
    const uint32_t previous=voter_->req.reg[index];
    voter_->req.reg[index]=value;voter_->req.valid|=1u<<index;
    result_.request_changed=true;
    aggregate(count);sendActualAggregate(*fields_.command_db_address);
    if (result_.source_return_available && result_.source_return) {
        // Original set_reg restoration preserves valid bit;no physical unwind.
        voter_->req.reg[index]=previous;voter_->req.valid|=1u<<index;
    }
    const ArcResult saved=result_;
    IOLockUnlock(fields_.aggregate_lock);return saved;
}
ArcResult ArcOperation::setActualAdmittedSelector(uint32_t selector)
{return changeActualRegister(0,selector,true);}
ArcResult ArcOperation::enableActualVoter()
{return changeActualRegister(1,1,false);}
}
