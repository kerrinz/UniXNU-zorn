/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7RpmhCompletion.h"
#include "ZornGen7DarwinCompletionImports.h"
#include <IOKit/IOInterruptEventSource.h>
#include <IOKit/IOService.h>
#include <IOKit/IOWorkLoop.h>
#include <kern/clock.h>
#include <libkern/OSAtomic.h>
#include <libkern/OSByteOrder.h>
#include <string.h>
namespace ZornGen7Rpmh {
namespace {
struct Layout {uint32_t stride,wait,control,enable;};
constexpr Layout old{672,0x10,0x14,0x1c},modern{672,0x20,0x24,0x2c},channel{336,0x20,0x24,0x2c};
const Layout *layout(ActualLayout v)
{
    switch(v) {case ActualLayout::Source2_7:return &old;case ActualLayout::Source3_0:return &modern;
    case ActualLayout::Source3_0HardwareChannel:return &channel;default:return nullptr;}
}
bool cell(const volatile void *p,size_t width)
{const uintptr_t at=reinterpret_cast<uintptr_t>(p);return at && !(at&(width-1u)) && at<=UINTPTR_MAX-(width-1u);}
}
NativeReservation::NativeReservation(CompletionRegistry &registry,const ActualReservationFields &fields)
    :registry_(registry),fields_(fields){}
bool NativeReservation::baseFits(size_t byte) const
{
    const auto &region=fields_.drv_base;const uintptr_t base=reinterpret_cast<uintptr_t>(region.mapped);
    if (!base || (base&3u) || (byte&3u) || byte<region.source_byte_origin) return false;
    const size_t at=byte-region.source_byte_origin;
    return at<=region.bytes && 4u<=region.bytes-at && base<=UINTPTR_MAX-at && base+at<=UINTPTR_MAX-3u;
}
ReservationResult NativeReservation::reserveActual(const TcsCommand *commands,uint32_t count,
    uint32_t &index,uint32_t &total,uint32_t &capacity,uint32_t &actual_active_count)
{
    // Actual requester already holds SAME sender/IRQ gate,commands persistent.
    ReservationResult out{};auto &r=registry_;const auto &f=fields_;
    if (!r.context(true) || !r.baseInputs() || !commands || !count || count>16 ||
        !cell(f.num_channels,4) || !cell(f.total_tcs,4) || !cell(f.rsc_in_solver_mode,1)) return out;
    const uint32_t channels=*f.num_channels,tcs_total=*f.total_tcs;
    const uintptr_t channel_at=reinterpret_cast<uintptr_t>(f.channels);
    if (!channels || channels>2 || channels>f.channels_capacity || !channel_at ||
        channel_at%alignof(ActualRscChannel) ||
        channel_at>UINTPTR_MAX-(size_t(channels)*sizeof(ActualRscChannel)-1u) ||
        !tcs_total || tcs_total>32) return out;
    const auto *l=layout(r.layout_);uint32_t command_stride=0,status=0,address=0;
    switch (r.layout_) {
    case ActualLayout::Source2_7:command_stride=20;status=0x18;address=0x34;break;
    case ActualLayout::Source3_0:
    case ActualLayout::Source3_0HardwareChannel:command_stride=24;status=0x28;address=0x38;break;
    default:return out;
    }
    uint32_t selected_channel=0;
    if (channels!=1) {
        // Exact source revision tables use0for2.7 channel registers;not assumed absence.
        const size_t update=r.layout_==ActualLayout::Source2_7?0:0x498;
        const size_t busy=r.layout_==ActualLayout::Source2_7?0:0x49c;
        if (!baseFits(update) || !baseFits(busy)) return out;
        do {
            channel_update_=OSReadLittleInt32(f.drv_base.mapped,update-f.drv_base.source_byte_origin);
            channel_busy_=OSReadLittleInt32(f.drv_base.mapped,busy-f.drv_base.source_byte_origin);
            actual_channel_words_available_=true;
        } while (channel_busy_!=channel_update_);
        if (channel_busy_&1u) selected_channel=1;
        else if (channel_busy_&2u) selected_channel=0;
        else {out.assessment=ReservationAssessment::SourceChannelRejected;
            out.source_error_available=true;out.source_error=-16;return out;}
    }
    const auto &actual_channel=f.channels[selected_channel];
    if (!cell(actual_channel.initialized,1) || !*actual_channel.initialized ||
        !cell(actual_channel.active.num_tcs,4)) return out;
    const uint32_t active_count=*actual_channel.active.num_tcs;
    const auto &group=active_count?actual_channel.active:actual_channel.wake;
    if (!cell(group.offset,4) || !cell(group.num_tcs,4) || !cell(group.commands_per_tcs,4)) return out;
    const uint32_t offset=*group.offset,n=*group.num_tcs,ncpt=*group.commands_per_tcs;
    if (offset>tcs_total || n>tcs_total-offset || offset+n>32 || !ncpt || ncpt>31 || count>ncpt) return out;
    // Prove every actually consumed register extent before forming cursors.
    for (uint32_t i=offset;i<offset+n;++i) {
        const size_t at=size_t(l->stride)*i;
        if (!r.fits(at+l->enable) || !r.fits(at+status)) return out;
        for (uint32_t j=0;j<ncpt;++j) if (!r.fits(at+size_t(command_stride)*j+address)) return out;
    }
    IOInterruptState prior=IOSimpleLockLockDisableInterrupt(r.guard_);
    if (*f.rsc_in_solver_mode) {
        IOSimpleLockUnlockEnableInterrupt(r.guard_,prior);
        out.assessment=ReservationAssessment::SourceSolverRejected;
        out.source_error_available=true;out.source_error=-16;return out;
    }
    for (;;) {
        if (r.forwardWorkStopped()) {IOSimpleLockUnlockEnableInterrupt(r.guard_,prior);return out;}
        bool conflict=false;
        const uint64_t used=__atomic_load_n(r.in_use_,__ATOMIC_RELAXED);
        for (uint32_t i=offset;i<offset+n && !conflict;++i) {
            if (!(used&(uint64_t(1)<<i))) continue;
            const size_t at=size_t(l->stride)*i;const uint32_t enabled=r.read(at+l->enable);
            for (uint32_t j=0;j<ncpt && !conflict;++j) {
                if (!(enabled&(uint32_t(1)<<j))) continue;
                const uint32_t actual_address=r.read(at+size_t(command_stride)*j+address);
                for (uint32_t k=0;k<count;++k) {
                    const uint32_t requested=commands[k].addr;
                    if ((((requested>>16)&0xfu)==4u && (actual_address&~0xfu)==(requested&~0xfu)) ||
                        actual_address==requested) {conflict=true;break;}
                }
            }
        }
        uint32_t chosen=offset;
        if (!conflict) {
            for (;chosen<offset+n;++chosen) if (!(used&(uint64_t(1)<<chosen))) break;
            if (chosen<offset+n) {
                // Same native pending IRQ identity cannot be replaced on CPU0-bit.
                if (r.slots_[chosen] || r.async_slots_[chosen]) conflict=true;
                else {
                    uint32_t remaining=100;
                    while (remaining) {
                        last_status_=r.read(size_t(l->stride)*chosen+status);actual_status_available_=true;
                        if (last_status_) break;
                        --remaining;delay_for_interval_with_leeway(1,0,1000);
                    }
                    if (remaining) {
                        index=chosen;total=tcs_total;capacity=ncpt;actual_active_count=active_count;
                        __atomic_fetch_or(r.in_use_,uint64_t(1)<<chosen,__ATOMIC_RELAXED);
                        IOSimpleLockUnlockEnableInterrupt(r.guard_,prior);
                        out.assessment=ReservationAssessment::Reserved;return out;
                    }
                    conflict=true;
                }
            }
        }
        // Source wait_event_lock_irq busy path:register wait before releasing
        // guard/gate,allow real IRQ then recheck same first-zero candidate.
        wait_result_t raw=assert_wait(&r.slot_event_,THREAD_UNINT);
        IOSimpleLockUnlockEnableInterrupt(r.guard_,prior);
        IOLockUnlock(r.gate_);
        if (raw==THREAD_WAITING) raw=thread_block(THREAD_CONTINUE_NULL);
        IOLockLock(r.gate_);
        prior=IOSimpleLockLockDisableInterrupt(r.guard_);
        out.native_wait_return=raw;out.native_wait_return_available=true;
        if (raw!=THREAD_AWAKENED) {
            IOSimpleLockUnlockEnableInterrupt(r.guard_,prior);
            out.assessment=ReservationAssessment::NativeWaitUnavailable;return out;
        }
    }
}
CompletionRegistry::CompletionRegistry(const TcsRegion &region,ActualLayout source,
    IOSimpleLock *guard,IOLock *gate,volatile uint64_t *in_use)
    :region_(region),layout_(source),guard_(guard),gate_(gate),in_use_(in_use){}
bool CompletionRegistry::context(bool normal) const
{
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    const uint64_t state=__builtin_arm_rsr64("DAIF")&aif;
    return guard_ && gate_ && (state==0 || (!normal && state==aif));
}
bool CompletionRegistry::fits(size_t byte) const
{
    const uintptr_t base=reinterpret_cast<uintptr_t>(region_.mapped);
    if (!base || (base&3u) || (byte&3u) || byte<region_.source_byte_origin) return false;
    const size_t at=byte-region_.source_byte_origin;
    return at<=region_.bytes && 4u<=region_.bytes-at && base<=UINTPTR_MAX-at && base+at<=UINTPTR_MAX-3u;
}
bool CompletionRegistry::baseInputs() const
{return layout(layout_) && cell(in_use_,8) && fits(0) && fits(4) && fits(8);}
uint32_t CompletionRegistry::read(size_t byte)
{return OSReadLittleInt32(region_.mapped,byte-region_.source_byte_origin);}
void CompletionRegistry::write(size_t byte,uint32_t value)
{OSWriteLittleInt32(region_.mapped,byte-region_.source_byte_origin,value);}
bool CompletionRegistry::syncWrite(size_t byte,uint32_t value,uint32_t &last)
{
    OSSynchronizeIO();write(byte,value);
    for (uint32_t left=1000000;left>0;--left) {
        last=read(byte);OSSynchronizeIO();
        if (last==value) return true;
        delay_for_interval_with_leeway(1,0,1000);
    }
    return false; // Real nonobservation,not an inferred native/Linux errno.
}
BindingResult CompletionRegistry::installDisabled(OSObject *owner,IOService *provider,
    IOWorkLoop *loop,int irq)
{
    if (install_attempted_) return binding_;install_attempted_=true;
    if (!context(true) || !baseInputs() || !owner || !provider || !loop || irq<0) return binding_;
    owner_=owner;provider_=provider;workloop_=loop;
    owner_->retain();provider_->retain();workloop_->retain();
    event_=ObservedInterruptSource::createRetained(owner_,action,provider_,irq,*this);
    if (!event_ || !event_->actualResult().initialized) {
        binding_.assessment=BindingAssessment::FactoryUnavailable;return binding_;
    }
    event_->setRefcon(this);event_->disable();
    const auto observed=event_->actualResult();
    if(!observed.initial_disable_returned || observed.initial_disable!=kIOReturnSuccess) {
        binding_.assessment=BindingAssessment::NativeDisableUnavailable;return binding_;
    }
    binding_.native_return=workloop_->addEventSource(event_);binding_.native_return_available=true;
    binding_.assessment=binding_.native_return==kIOReturnSuccess?
        BindingAssessment::DisabledSourceInstalled:BindingAssessment::WorkloopRefused;
    return binding_;
}
EnableResult CompletionRegistry::enableForActualOwner()
{
    if (enable_attempted_) return enabled_;enable_attempted_=true;
    if (!context(true) || !baseInputs() || nativeInterruptFailed() || !event_ || !workloop_ ||
        binding_.assessment!=BindingAssessment::DisabledSourceInstalled ||
        workloop_->onThread() || workloop_->inGate()) return enabled_;
    event_->enable();enabled_.call_returned=true;enabled_.software_enabled=event_->isEnabled();
    const auto observed=event_->actualResult();
    enabled_.provider_return_available=observed.initial_enable_returned;
    enabled_.software_enabled=enabled_.software_enabled && observed.initial_enable_returned &&
        observed.initial_enable==kIOReturnSuccess && !nativeInterruptFailed();
    return enabled_;
}
InterruptResult CompletionRegistry::actualInterruptResult() const
{
    return event_?event_->actualResult():InterruptResult{};
}
void CompletionRegistry::noteNativeInterruptFailure(InterruptOperation operation,IOReturn raw)
{
    __atomic_store_n(&native_interrupt_failed_,true,__ATOMIC_RELEASE);
    handleActualNativeInterruptUncertainty(operation,raw);
}
bool CompletionRegistry::arm(SynchronousRequest &p)
{
    const auto &f=p.source_fields_;
    if (!baseInputs() || !cell(f.actual_reserved_index,4) || !cell(f.actual_total_tcs,4) ||
        !cell(f.actual_commands_per_tcs,4) || !cell(p.active_count_,4)) return false;
    const uint32_t index=__atomic_load_n(f.actual_reserved_index,__ATOMIC_RELAXED);
    const uint32_t total=__atomic_load_n(f.actual_total_tcs,__ATOMIC_RELAXED);
    const uint32_t capacity=__atomic_load_n(f.actual_commands_per_tcs,__ATOMIC_RELAXED);
    const auto *l=layout(layout_);
    if (!total || index>=total || index>=32 || !capacity || capacity>31 || p.count_>capacity ||
        !fits(size_t(l->stride)*index+l->wait) || !fits(size_t(l->stride)*index+l->enable) ||
        !fits(size_t(l->stride)*index+l->control)) return false;
    const IOInterruptState prior=IOSimpleLockLockDisableInterrupt(guard_);
    if (forwardWorkStopped() || slots_[index] || async_slots_[index] || p.linked_ || p.native_wait_active_ ||
        !(__atomic_load_n(in_use_,__ATOMIC_RELAXED)&(uint64_t(1)<<index))) {
        IOSimpleLockUnlockEnableInterrupt(guard_,prior);return false;
    }
    const uint32_t before=read(4);
    p.result_.actual_irq_status=before;p.result_.actual_irq_status_available=true;
    if (before&(uint32_t(1)<<index)) {
        __atomic_store_n(&forward_stopped_,true,__ATOMIC_RELEASE);p.result_.assessment=SyncAssessment::NativeIrqUncertain;
        IOSimpleLockUnlockEnableInterrupt(guard_,prior);return false;
    }
    // Freeze genuinely observed owner scalars,not an owner/reservation token.
    p.index_=index;p.total_=total;p.capacity_=capacity;
    p.borrowed_wake_=__atomic_load_n(p.active_count_,__ATOMIC_RELAXED)==0;
    p.linked_=true;slots_[index]=&p;
    IOSimpleLockUnlockEnableInterrupt(guard_,prior);return true;
}
bool CompletionRegistry::arm(AsynchronousRequest &p)
{
    const auto &f=p.source_fields_;
    if (!baseInputs() || !cell(f.actual_reserved_index,4) || !cell(f.actual_total_tcs,4) ||
        !cell(f.actual_commands_per_tcs,4) || !cell(p.active_count_,4)) return false;
    const uint32_t index=__atomic_load_n(f.actual_reserved_index,__ATOMIC_RELAXED);
    const uint32_t total=__atomic_load_n(f.actual_total_tcs,__ATOMIC_RELAXED);
    const uint32_t capacity=__atomic_load_n(f.actual_commands_per_tcs,__ATOMIC_RELAXED);
    const auto *l=layout(layout_);
    if (!total || index>=total || index>=32 || !capacity || capacity>31 || p.count_>capacity ||
        !fits(size_t(l->stride)*index+l->wait) || !fits(size_t(l->stride)*index+l->enable) ||
        !fits(size_t(l->stride)*index+l->control)) return false;
    const IOInterruptState prior=IOSimpleLockLockDisableInterrupt(guard_);
    if (forwardWorkStopped() || slots_[index] || async_slots_[index] || p.linked_ ||
        !(__atomic_load_n(in_use_,__ATOMIC_RELAXED)&(uint64_t(1)<<index))) {
        IOSimpleLockUnlockEnableInterrupt(guard_,prior);return false;
    }
    p.irq_status_=read(4);p.irq_status_available_=true;
    if (p.irq_status_&(uint32_t(1)<<index)) {
        __atomic_store_n(&forward_stopped_,true,__ATOMIC_RELEASE);p.uncertain_=true;
        IOSimpleLockUnlockEnableInterrupt(guard_,prior);return false;
    }
    p.index_=index;p.total_=total;p.capacity_=capacity;
    p.borrowed_wake_=__atomic_load_n(p.active_count_,__ATOMIC_RELAXED)==0;
    p.linked_=true;async_slots_[index]=&p;
    IOSimpleLockUnlockEnableInterrupt(guard_,prior);return true;
}
void CompletionRegistry::handleAsynchronousInterrupt(uint32_t index,uint32_t status,uint32_t &unresolved)
{
    // Caller holds SAME sender/IRQ gate,never a reported/simulated IRQ word.
    const uint32_t bit=uint32_t(1)<<index;const auto *l=layout(layout_);
    IOInterruptState prior=IOSimpleLockLockDisableInterrupt(guard_);
    AsynchronousRequest *p=async_slots_[index];
    if (!p || !p->linked_ || !p->borrowed_wake_ || p->index_!=index || &p->registry_!=this ||
        p->cleanup_attempted_ || slots_[index]) {
        __atomic_store_n(&forward_stopped_,true,__ATOMIC_RELEASE);unresolved|=bit;
        IOSimpleLockUnlockEnableInterrupt(guard_,prior);return;
    }
    p->cleanup_attempted_=true;p->irq_status_=status;p->irq_status_available_=true;
    const bool failed=p->issue_failed_ || p->uncertain_;
    IOSimpleLockUnlockEnableInterrupt(guard_,prior);
    if (failed) {
        write(8,bit);
        prior=IOSimpleLockLockDisableInterrupt(guard_);__atomic_store_n(&forward_stopped_,true,__ATOMIC_RELEASE);p->uncertain_=true;
        IOSimpleLockUnlockEnableInterrupt(guard_,prior);unresolved|=bit;return;
    }
    const size_t base=size_t(l->stride)*index;uint32_t last=0;
    uint32_t control=read(base+l->control);control&=~(1u<<24);
    bool returned=syncWrite(base+l->control,control,last);
    if (returned) {control&=~(1u<<16);returned=syncWrite(base+l->control,control,last);}
    if (returned) {write(base+l->enable,0);write(base+l->wait,0);}
    write(8,bit);
    prior=IOSimpleLockLockDisableInterrupt(guard_);
    p->cleanup_word_=last;p->cleanup_word_available_=true;
    if (!returned) {
        __atomic_store_n(&forward_stopped_,true,__ATOMIC_RELEASE);p->uncertain_=true;unresolved|=bit;
        IOSimpleLockUnlockEnableInterrupt(guard_,prior);return;
    }
    __atomic_fetch_and(in_use_,~(uint64_t(1)<<index),__ATOMIC_RELAXED);
    const uint32_t enabled=read(0);write(0,enabled&~bit);
    async_slots_[index]=nullptr;p->linked_=false;
    p->irq_slot_wake_return_=thread_wakeup_prim(&slot_event_,FALSE,THREAD_AWAKENED);
    p->irq_slot_wake_available_=true;
    IOSimpleLockUnlockEnableInterrupt(guard_,prior);
}
void CompletionRegistry::action(OSObject *owner,IOInterruptEventSource *sender,int count)
{
    if (!sender || count<=0) return;
    auto *r=static_cast<CompletionRegistry *>(sender->getRefcon());
    if (!r || r->owner_!=owner || r->event_!=sender) return;
    r->handleNativeInterrupt();
}
void CompletionRegistry::handleNativeInterrupt()
{
    if (!context(true) || !baseInputs()) return;
    IOLockLock(gate_);
    const uint32_t status=read(4);uint32_t unresolved=0;
    const auto *l=layout(layout_);
    for (uint32_t index=0;index<32;++index) {
        const uint32_t bit=uint32_t(1)<<index;if (!(status&bit)) continue;
        IOInterruptState prior=IOSimpleLockLockDisableInterrupt(guard_);
        if (async_slots_[index]) {
            IOSimpleLockUnlockEnableInterrupt(guard_,prior);
            handleAsynchronousInterrupt(index,status,unresolved);continue;
        }
        SynchronousRequest *p=slots_[index];
        if (!p || !p->linked_ || p->index_!=index || &p->registry_!=this || p->cleanup_attempted_) {
            __atomic_store_n(&forward_stopped_,true,__ATOMIC_RELEASE);unresolved|=bit;
            IOSimpleLockUnlockEnableInterrupt(guard_,prior);continue;
        }
        p->cleanup_attempted_=true;p->result_.actual_irq_status=status;p->result_.actual_irq_status_available=true;
        const bool failed=p->issue_failed_ || p->wait_failed_ || p->uncertain_;
        IOSimpleLockUnlockEnableInterrupt(guard_,prior);
        if (failed) {
            write(8,bit); // Real late IRQ W1C;retain actual slot/bitmap/request/resources.
            prior=IOSimpleLockLockDisableInterrupt(guard_);__atomic_store_n(&forward_stopped_,true,__ATOMIC_RELEASE);p->uncertain_=true;
            IOSimpleLockUnlockEnableInterrupt(guard_,prior);unresolved|=bit;continue;
        }
        const size_t base=size_t(l->stride)*index;bool returned=true,readback=false;uint32_t last=0;
        if (p->borrowed_wake_) {
            uint32_t control=read(base+l->control);control&=~(1u<<24);
            returned=syncWrite(base+l->control,control,last);readback=true;
            if (returned) {control&=~(1u<<16);returned=syncWrite(base+l->control,control,last);}
        }
        if (returned) {write(base+l->enable,0);write(base+l->wait,0);}
        write(8,bit);
        prior=IOSimpleLockLockDisableInterrupt(guard_);
        if (readback) {p->result_.actual_cleanup_word=last;p->result_.actual_cleanup_word_available=true;}
        if (!returned || p->wait_failed_) {
            __atomic_store_n(&forward_stopped_,true,__ATOMIC_RELEASE);p->uncertain_=true;unresolved|=bit;
            p->result_.native_wake_return=thread_wakeup_prim(&p->completions_,TRUE,THREAD_AWAKENED);
            p->result_.native_wake_return_available=true;
            IOSimpleLockUnlockEnableInterrupt(guard_,prior);continue;
        }
        if (p->borrowed_wake_) {const uint32_t enabled=read(0);write(0,enabled&~bit);}
        __atomic_fetch_and(in_use_,~(uint64_t(1)<<index),__ATOMIC_RELAXED);
        slots_[index]=nullptr;p->linked_=false;
        if (p->completions_!=UINT32_MAX) ++p->completions_;
        (void)thread_wakeup_prim(&slot_event_,FALSE,THREAD_AWAKENED);
        p->result_.native_wake_return=thread_wakeup_prim(&p->completions_,TRUE,THREAD_AWAKENED);
        p->result_.native_wake_return_available=true;
        IOSimpleLockUnlockEnableInterrupt(guard_,prior);
    }
    IOLockUnlock(gate_);
    if (unresolved) handleActualRscIrqUncertainty(status); // Real required root owner,not default policy.
}
SynchronousRequest::SynchronousRequest(CompletionRegistry &registry,const ActualTcsFields &fields,
    const volatile uint32_t *active_count):registry_(registry),source_fields_(fields),active_count_(active_count),
    captured_fields_{&index_,&total_,&capacity_},issue_(registry.region_,captured_fields_,registry.layout_){}
SynchronousRequest::SynchronousRequest(NativeReservation &producer)
    :registry_(producer.registry_),source_fields_(captured_fields_),active_count_(&captured_active_count_),
    reservation_(&producer),captured_fields_{&index_,&total_,&capacity_},
    issue_(registry_.region_,captured_fields_,registry_.layout_){}
SyncResult SynchronousRequest::beginAndWaitActual(const TcsCommand *commands,uint32_t count)
{
    auto &r=registry_;
    if (attempted_) {
        if (!r.context()) return {};
        const IOInterruptState prior=IOSimpleLockLockDisableInterrupt(r.guard_);
        const SyncResult saved=result_;
        IOSimpleLockUnlockEnableInterrupt(r.guard_,prior);return saved;
    }
    attempted_=true;
    if (!r.context(true) || !r.event_ || !r.workloop_ || !r.enabled_.call_returned ||
        (!r.enabled_.software_enabled || r.nativeInterruptFailed()) || r.workloop_->onThread() || r.workloop_->inGate()) return result_;
    if (!commands || !count || count>16u) {
        result_.assessment=SyncAssessment::SourceInputRejected;
        result_.source_return_available=true;result_.source_return=-22;return result_;
    }
    const uintptr_t at=reinterpret_cast<uintptr_t>(commands);const size_t bytes=size_t(count)*sizeof(TcsCommand);
    if ((at&3u) || at>UINTPTR_MAX-(bytes-1u)) return result_;
    memcpy(commands_,commands,bytes);count_=count; // Actual source __fill_rpmh_msg copy into persistent storage.
    IOLockLock(r.gate_);
    if (reservation_) {
        result_.reservation=reservation_->reserveActual(commands_,count_,index_,total_,capacity_,captured_active_count_);
        if (result_.reservation.assessment!=ReservationAssessment::Reserved) {
            if (result_.reservation.source_error_available) {
                result_.assessment=SyncAssessment::SourceRscRejected;
                result_.source_return_available=true;result_.source_return=result_.reservation.source_error;
            } else result_.assessment=SyncAssessment::NativeIssueUnavailable;
            IOLockUnlock(r.gate_);return result_;
        }
    }
    if (!r.arm(*this)) {IOLockUnlock(r.gate_);return result_;}
    result_.issue=issue_.beginActualSynchronousActive(commands_,count_);
    if (result_.issue.assessment!=IssueAssessment::TriggerStoreReturnedNeedsActualCompletion) {
        const IOInterruptState prior=IOSimpleLockLockDisableInterrupt(r.guard_);
        issue_failed_=true;__atomic_store_n(&r.forward_stopped_,true,__ATOMIC_RELEASE);result_.assessment=SyncAssessment::NativeIssueUnavailable;
        const SyncResult saved=result_;
        IOSimpleLockUnlockEnableInterrupt(r.guard_,prior);IOLockUnlock(r.gate_);return saved;
    }
    IOLockUnlock(r.gate_);return waitActual();
}
SyncResult SynchronousRequest::finishGuard(IOInterruptState prior)
{
    const SyncResult saved=result_;
    IOSimpleLockUnlockEnableInterrupt(registry_.guard_,prior);return saved;
}
SyncResult SynchronousRequest::waitActual()
{
    auto &r=registry_;
    if (!r.context(true)) return {}; // Invalid caller context cannot safely snapshot IRQ-written state.
    uint64_t deadline=0;clock_interval_to_deadline(10000,1000000,&deadline); // Source RPMH_TIMEOUT_MS10s.
    IOInterruptState prior=IOSimpleLockLockDisableInterrupt(r.guard_);
    if (native_wait_active_) {return finishGuard(prior);}
    native_wait_active_=true;
    for (;;) {
        if (completions_) {
            if (completions_!=UINT32_MAX) --completions_;
            native_wait_active_=false;result_.assessment=SyncAssessment::SourceRpmhWriteReturned;
            result_.source_return_available=true;result_.source_return=0;
            return finishGuard(prior);
        }
        if (uncertain_) {
            native_wait_active_=false;wait_failed_=true;__atomic_store_n(&r.forward_stopped_,true,__ATOMIC_RELEASE);
            result_.assessment=SyncAssessment::NativeIrqUncertain;
            return finishGuard(prior);
        }
        wait_result_t raw=assert_wait_deadline(&completions_,THREAD_UNINT,deadline);
        IOSimpleLockUnlockEnableInterrupt(r.guard_,prior);
        if (raw==THREAD_WAITING) raw=thread_block(THREAD_CONTINUE_NULL);
        prior=IOSimpleLockLockDisableInterrupt(r.guard_);
        result_.native_wait_return=raw;result_.native_wait_return_available=true;
        if (completions_ || uncertain_) continue;
        if (raw==THREAD_AWAKENED) continue; // Spurious native wake,same actual deadline.
        native_wait_active_=false;wait_failed_=true;__atomic_store_n(&r.forward_stopped_,true,__ATOMIC_RELEASE);
        if (raw==THREAD_TIMED_OUT) {
            result_.assessment=SyncAssessment::ActualDeadlineReached;
            result_.source_return_available=true;result_.source_return=-110;
        } else result_.assessment=SyncAssessment::NativeWaitUnavailable;
        return finishGuard(prior);
    }
}
AsynchronousRequest::AsynchronousRequest(CompletionRegistry &registry,const ActualTcsFields &fields,
    const volatile uint32_t *active_count):registry_(registry),source_fields_(fields),active_count_(active_count),
    captured_fields_{&index_,&total_,&capacity_},issue_(registry.region_,captured_fields_,registry.layout_){}
AsynchronousRequest::AsynchronousRequest(NativeReservation &producer)
    :registry_(producer.registry_),source_fields_(captured_fields_),active_count_(&captured_active_count_),
    reservation_(&producer),captured_fields_{&index_,&total_,&capacity_},
    issue_(registry_.region_,captured_fields_,registry_.layout_){}
AsyncResult AsynchronousRequest::beginActualActive(const TcsCommand *commands,uint32_t count)
{
    auto &r=registry_;
    if (!r.context(true)) return {};
    if (attempted_) {
        const IOInterruptState prior=IOSimpleLockLockDisableInterrupt(r.guard_);
        const AsyncResult saved=result_;
        IOSimpleLockUnlockEnableInterrupt(r.guard_,prior);return saved;
    }
    attempted_=true;
    if (!r.event_ || !r.workloop_ || !r.enabled_.call_returned || (!r.enabled_.software_enabled || r.nativeInterruptFailed()) ||
        r.workloop_->onThread() || r.workloop_->inGate()) return result_;
    if (!commands || !count || count>16u) {
        result_.assessment=AsyncAssessment::SourceInputRejected;
        result_.source_return_available=true;result_.source_return=-22;return result_;
    }
    const uintptr_t at=reinterpret_cast<uintptr_t>(commands);const size_t bytes=size_t(count)*sizeof(TcsCommand);
    if ((at&3u) || at>UINTPTR_MAX-(bytes-1u)) return result_;
    memcpy(commands_,commands,bytes);count_=count;
    IOLockLock(r.gate_);
    if (reservation_) {
        result_.reservation=reservation_->reserveActual(commands_,count_,index_,total_,capacity_,captured_active_count_);
        if (result_.reservation.assessment!=ReservationAssessment::Reserved) {
            if (result_.reservation.source_error_available) {
                result_.assessment=AsyncAssessment::SourceRscRejected;
                result_.source_return_available=true;result_.source_return=result_.reservation.source_error;
            } else result_.assessment=AsyncAssessment::NativeIssueUnavailable;
            IOLockUnlock(r.gate_);return result_;
        }
    }
    if (!r.arm(*this)) {IOLockUnlock(r.gate_);return result_;}
    result_.issue=issue_.beginActualAsynchronousActive(commands_,count_,borrowed_wake_);
    IOInterruptState prior=IOSimpleLockLockDisableInterrupt(r.guard_);
    if (result_.issue.assessment!=IssueAssessment::TriggerStoreReturnedNeedsActualCompletion) {
        issue_failed_=true;__atomic_store_n(&r.forward_stopped_,true,__ATOMIC_RELEASE);result_.assessment=AsyncAssessment::NativeIssueUnavailable;
        const AsyncResult saved=result_;
        IOSimpleLockUnlockEnableInterrupt(r.guard_,prior);IOLockUnlock(r.gate_);return saved;
    }
    // Source clears only CPU bookkeeping after async trigger,NOT physical idle.
    __atomic_fetch_and(r.in_use_,~(uint64_t(1)<<index_),__ATOMIC_RELAXED);
    result_.cpu_in_use_cleared=true;
    if (!borrowed_wake_) {r.async_slots_[index_]=nullptr;linked_=false;}
    IOSimpleLockUnlockEnableInterrupt(r.guard_,prior);
    IOLockUnlock(r.gate_);
    const kern_return_t wake=thread_wakeup_prim(&r.slot_event_,FALSE,THREAD_AWAKENED);
    prior=IOSimpleLockLockDisableInterrupt(r.guard_);
    result_.native_slot_wake_return=wake;result_.native_slot_wake_return_available=true;
    result_.assessment=AsyncAssessment::SourceRpmhAsyncPosted;
    result_.source_return_available=true;result_.source_return=0;
    const AsyncResult saved=result_;
    IOSimpleLockUnlockEnableInterrupt(r.guard_,prior);return saved;
}
static_assert(__is_abstract(CompletionRegistry),"Actual native RSC fault-owner integration required;no instance");
static_assert(__is_same(OSPtr<IOInterruptEventSource>,IOInterruptEventSource *),"Selected driver-side owning raw factory contract");
}
