/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7HfiPending.h"
#include "ZornGen7DarwinCompletionImports.h"
#include <kern/clock.h>
#include <string.h>
namespace ZornGen7Hfi {
namespace {
bool span(const void *p,size_t bytes,size_t alignment)
{
    const uintptr_t at=reinterpret_cast<uintptr_t>(p);
    return at && !(at&(alignment-1)) && bytes && at<=UINTPTR_MAX-(bytes-1);
}
bool overlap(const void *a,size_t an,const void *b,size_t bn)
{
    const uintptr_t x=reinterpret_cast<uintptr_t>(a),y=reinterpret_cast<uintptr_t>(b);
    return x>=y?x-y<bn:y-x<an;
}
}
PendingRegistry::PendingRegistry(IOSimpleLock *lock):lock_(lock){}
bool PendingRegistry::context(bool enabled) const
{
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    const uint64_t state=__builtin_arm_rsr64("DAIF")&aif;
    return lock_ && (state==0 || (!enabled && state==aif));
}
bool PendingRegistry::owns(const Pending &pending) const
{return pending.owner_==this && pending.linked_;}
PendingAssessment PendingRegistry::link(Pending &pending,uint32_t header)
{
    if (!context() || !span(&pending,sizeof(pending),alignof(Pending)) ||
        overlap(&pending,sizeof(pending),this,sizeof(*this)) ||
        ((header>>8)&0xffu)==0 || (header&0xffu)>=156 || (header&0xffu)==151)
        return PendingAssessment::InputUnavailable;
    const IOInterruptState prior=IOSimpleLockLockDisableInterrupt(lock_);
    if ((pending.owner_ && pending.owner_!=this) || pending.linked_ || pending.native_wait_active_) {
        IOSimpleLockUnlockEnableInterrupt(lock_,prior);return PendingAssessment::Busy;
    }
    pending.sent_header_=header;memset(pending.results_,0,sizeof(pending.results_));
    pending.copied_words_=0;pending.completions_=0;pending.result_available_=false;
    pending.owner_=this;pending.next_=nullptr;pending.linked_=true;
    Pending **at=&head_;while (*at) at=&(*at)->next_;*at=&pending;
    IOSimpleLockUnlockEnableInterrupt(lock_,prior);
    return PendingAssessment::Linked;
}
PendingAssessment PendingRegistry::unlink(Pending &pending)
{return unlinkWithTokenSnapshot(pending,nullptr);}
PendingAssessment PendingRegistry::unlinkWithTokenSnapshot(Pending &pending, bool *token_present,
    bool keep_completed)
{
    if (!context()) return PendingAssessment::InputUnavailable;
    const IOInterruptState prior=IOSimpleLockLockDisableInterrupt(lock_);
    if (!owns(pending)) {IOSimpleLockUnlockEnableInterrupt(lock_,prior);return PendingAssessment::InputUnavailable;}
    if (pending.native_wait_active_) {IOSimpleLockUnlockEnableInterrupt(lock_,prior);return PendingAssessment::Busy;}
    Pending **at=&head_;while (*at && *at!=&pending) at=&(*at)->next_;
    if (!*at) {IOSimpleLockUnlockEnableInterrupt(lock_,prior);return PendingAssessment::InputUnavailable;}
    const bool completed = pending.completions_ != 0;
    if (token_present) *token_present = completed;
    if (keep_completed && completed) {
        IOSimpleLockUnlockEnableInterrupt(lock_, prior);
        return PendingAssessment::Linked;
    }
    *at=pending.next_;pending.next_=nullptr;pending.linked_=false;
    IOSimpleLockUnlockEnableInterrupt(lock_,prior);
    return PendingAssessment::Unlinked;
}
DeliveryResult PendingRegistry::deliver(const uint32_t *frame,size_t words)
{
    DeliveryResult result{DeliveryAssessment::InputUnavailable,0,0};
    if (!context() || words<2 || words>255 || !span(frame,words*4,4) ||
        overlap(frame,words*4,this,sizeof(*this))) return result;
    const uint32_t header=frame[0];
    if (((header>>8)&0xffu)!=words) return result;
    if (((header>>16)&0xfu)!=1 || (frame[1]&0xffu)==151) {
        result.assessment=DeliveryAssessment::NotGenericAck;return result;
    }
    const uint32_t request=frame[1]&~(1u<<19);
    const IOInterruptState prior=IOSimpleLockLockDisableInterrupt(lock_);
    for (Pending *pending=head_;pending;pending=pending->next_) {
        pending->sent_header_&=~(1u<<19); // actual CMP_HFI_ACK_HDR side effect
        if (pending->sent_header_!=request) continue;
        if (overlap(frame,words*4,pending,sizeof(*pending))) break;
        const uint32_t count=words<19?uint32_t(words):19u;
        memcpy(pending->results_,frame,size_t(count)*4);
        pending->copied_words_=count;pending->result_available_=true;
        if (pending->completions_!=UINT32_MAX) ++pending->completions_;
        result.native_wake_return=thread_wakeup_prim(&pending->completions_,TRUE,THREAD_AWAKENED);
        result.native_wake_return_available=1;result.assessment=DeliveryAssessment::ActualAckStored;
        IOSimpleLockUnlockEnableInterrupt(lock_,prior);return result;
    }
    IOSimpleLockUnlockEnableInterrupt(lock_,prior);
    result.assessment=DeliveryAssessment::NoMatchingPending;return result;
}
WaitResult PendingRegistry::waitNative(Pending &pending)
{
    if (!context(true)) return {WaitAssessment::InputUnavailable,0,0};
    uint64_t deadline=0;clock_interval_to_deadline(1000,1000000,&deadline);
    return waitNativeUntil(pending,deadline);
}
WaitResult PendingRegistry::waitNativeUntil(Pending &pending,uint64_t deadline)
{
    WaitResult result{WaitAssessment::InputUnavailable,0,0};
    if (!context(true) || !deadline) return result;
    IOInterruptState prior=IOSimpleLockLockDisableInterrupt(lock_);
    if (!owns(pending)) {IOSimpleLockUnlockEnableInterrupt(lock_,prior);return result;}
    if (pending.native_wait_active_) {
        IOSimpleLockUnlockEnableInterrupt(lock_,prior);result.assessment=WaitAssessment::Busy;return result;
    }
    pending.native_wait_active_=true;
    for (;;) {
        if (pending.completions_) {
            if (pending.completions_!=UINT32_MAX) --pending.completions_;
            pending.native_wait_active_=false;
            IOSimpleLockUnlockEnableInterrupt(lock_,prior);
            result.assessment=WaitAssessment::ActualAckTokenConsumed;return result;
        }
        wait_result_t raw=assert_wait_deadline(&pending.completions_,THREAD_UNINT,deadline);
        IOSimpleLockUnlockEnableInterrupt(lock_,prior);
        if (raw==THREAD_WAITING) raw=thread_block(THREAD_CONTINUE_NULL);
        result.native_wait_return=raw;result.native_wait_return_available=1;
        prior=IOSimpleLockLockDisableInterrupt(lock_);
        // unlink refuses this live native wait; the real lock/pending must survive.
        if (pending.completions_) continue;
        if (raw==THREAD_AWAKENED) continue; // source completion's spurious-wakeup loop, same deadline
        pending.native_wait_active_=false;
        IOSimpleLockUnlockEnableInterrupt(lock_,prior);
        result.assessment=raw==THREAD_TIMED_OUT?WaitAssessment::DeadlineReachedNeedsFinalDispatch:
            WaitAssessment::NativeWaitUnavailable;
        return result;
    }
}
InspectAssessment PendingRegistry::finishAfterActualFinalDispatch(Pending &pending, bool keep_completed)
{
    bool completed = false;
    const auto result = unlinkWithTokenSnapshot(pending, &completed, keep_completed);
    if (result != PendingAssessment::Linked && result != PendingAssessment::Unlinked)
        return InspectAssessment::InputUnavailable;
    return completed ? InspectAssessment::ActualTokenPresent : InspectAssessment::NoTokenObserved;
}
CopyResult PendingRegistry::copyActualResult(Pending &pending,uint32_t *output,size_t capacity)
{
    CopyResult result{CopyAssessment::InputUnavailable,0};
    if (!context() || !capacity || capacity>19 || !span(output,capacity*4,4) ||
        overlap(output,capacity*4,&pending,sizeof(pending)) || overlap(output,capacity*4,this,sizeof(*this))) return result;
    const IOInterruptState prior=IOSimpleLockLockDisableInterrupt(lock_);
    if (pending.owner_!=this) result.assessment=CopyAssessment::InputUnavailable;
    else if (!pending.result_available_) result.assessment=CopyAssessment::NoActualResult;
    else if (capacity<pending.copied_words_) result.assessment=CopyAssessment::CapacityUnavailable;
    else {
        memcpy(output,pending.results_,size_t(pending.copied_words_)*4);
        result.assessment=CopyAssessment::Copied;result.actual_words=pending.copied_words_;
    }
    IOSimpleLockUnlockEnableInterrupt(lock_,prior);return result;
}
GenericResult PendingRegistry::checkGenericActualResult(Pending &pending)
{
    GenericResult result{GenericAssessment::InputUnavailable,0,0};
    if (!context()) return result;
    const IOInterruptState prior=IOSimpleLockLockDisableInterrupt(lock_);
    if (pending.owner_==this && pending.result_available_) {
        if (pending.copied_words_<3 || ((pending.results_[0]>>8)&0xffu)<3)
            result.assessment=GenericAssessment::ShortActualResult;
        else {
            result.raw_value=pending.results_[2];result.raw_value_available=1;
            result.assessment=result.raw_value==UINT32_MAX?GenericAssessment::SourceRejected:GenericAssessment::SourceAccepted;
        }
    }
    IOSimpleLockUnlockEnableInterrupt(lock_,prior);return result;
}
}
