/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7RpmhNativeBatch.h"
namespace ZornGen7Rpmh {
namespace {
bool cell(const volatile void *p,size_t n)
{
    const uintptr_t a=reinterpret_cast<uintptr_t>(p);
    return a && !(a&(n-1u)) && a<=UINTPTR_MAX-(n-1u);
}
bool slot(NativeBatchSlot *p)
{
    const uintptr_t a=reinterpret_cast<uintptr_t>(p);
    return a && !(a&(alignof(NativeBatchSlot)-1u)) && a<=UINTPTR_MAX-(sizeof(NativeBatchSlot)-1u);
}
bool commandsFit(const TcsCommand *p,uint32_t count,size_t total)
{
    const uintptr_t a=reinterpret_cast<uintptr_t>(p);
    return count<=total && a && !(a&(alignof(TcsCommand)-1u)) && a<=UINTPTR_MAX-(size_t(count)*sizeof(TcsCommand)-1u);
}
}
void NativeBatchSlot::clear()
{
    for (auto &c:commands_) {c.addr=0;c.data=0;c.wait=0;}
    count_=0;state_=0;wait_for_completion_=false;
}
NativeBatchController::NativeBatchController(NativeCommandCache &c,NativeReservation &r,IORecursiveLock *gate,
    const ActualNativeBatchFields &f):cache_(c),reservation_(r),gate_(gate),fields_(f){}
NativeBatchRequest::NativeBatchRequest(NativeBatchController &c):controller_(c),active_(c.reservation_){}
bool NativeBatchController::context() const
{
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    return gate_ && (__builtin_arm_rsr64("DAIF")&aif)==0;
}
NativeBatchInvalidateResult NativeBatchController::invalidateActual()
{
    NativeBatchInvalidateResult out{};
    if (!context()) return out;
    IORecursiveLockLock(gate_);auto done=[&] {IORecursiveLockUnlock(gate_);return out;};
    if (stopped_ || pending_ || !cell(fields_.standalone,1)) return done();
    if (__atomic_load_n(fields_.standalone,__ATOMIC_RELAXED)) {
        out.source_step_returned=true;out.standalone_source_skip=true;return done();
    }
    const auto &f=cache_.fields_;
    if (!f.guard || !cell(f.dirty,1) || !slot(fields_.sleep) || !slot(fields_.wake) || fields_.sleep==fields_.wake) {
        stopped_=true;return done();
    }
    const IOInterruptState prior=IOSimpleLockLockDisableInterrupt(f.guard);
    fields_.sleep->clear();fields_.wake->clear();*f.dirty=true;
    IOSimpleLockUnlockEnableInterrupt(f.guard,prior);
    out.source_step_returned=true;return done();
}
NativeBatchResult NativeBatchRequest::beginActual(NativeCacheState state,const TcsCommand *commands,uint32_t count,size_t total)
{
    auto &c=controller_;
    if (!c.context()) return result_;
    IORecursiveLockLock(c.gate_);auto done=[&] {IORecursiveLockUnlock(c.gate_);return result_;};
    if (attempted_) return done();attempted_=true;
    if (c.stopped_ || c.pending_) {result_.assessment=NativeBatchAssessment::ForwardRetained;return done();}
    if (!cell(c.fields_.standalone,1)) {c.stopped_=true;return done();}
    // Original branch precedes state/commands/controller validation.
    if (__atomic_load_n(c.fields_.standalone,__ATOMIC_RELAXED)) {
        result_.assessment=NativeBatchAssessment::SourceStandaloneReturned;
        result_.source_return_available=true;result_.source_return=0;result_.standalone_source_skip=true;return done();
    }
    if (state!=NativeCacheState::Sleep && state!=NativeCacheState::WakeOnly && state!=NativeCacheState::ActiveOnly) {
        c.stopped_=true;return done();
    }
    const auto &f=c.cache_.fields_;
    if (state==NativeCacheState::ActiveOnly) {
        if (!f.guard || !cell(f.controller_flags,4)) {c.stopped_=true;return done();}
        if (__atomic_load_n(f.controller_flags,__ATOMIC_RELAXED)&1u) {
            if (!cell(f.in_solver_mode,1)) {c.stopped_=true;return done();}
            const IOInterruptState prior=IOSimpleLockLockDisableInterrupt(f.guard);
            const bool solver=*f.in_solver_mode;IOSimpleLockUnlockEnableInterrupt(f.guard,prior);
            if (solver) {
                c.stopped_=true;result_.assessment=NativeBatchAssessment::SourceSolverRejected;
                result_.source_return_available=true;result_.source_return=-16;return done();
            }
        }
        if (!commands || !count || count>16u) {
            c.stopped_=true;result_.assessment=NativeBatchAssessment::SourceInputRejected;
            result_.source_return_available=true;result_.source_return=-22;return done();
        }
        if (!commandsFit(commands,count,total)) {c.stopped_=true;return done();}
        for (uint32_t i=0;i<count;++i) commands_[i]=commands[i];
        c.pending_=this;
        result_.native_active=active_.beginAndWaitActual(commands_,count);
        const auto &r=result_.native_active;
        if (r.assessment!=SyncAssessment::SourceRpmhWriteReturned || !r.source_return_available || r.source_return) {
            c.stopped_=true;result_.assessment=NativeBatchAssessment::NativeActiveRetained;
            // Batch BUG_ON timeout has no source returned errno. Preserve raw lower.
            if (r.assessment!=SyncAssessment::ActualDeadlineReached && r.source_return_available) {
                result_.source_return_available=true;result_.source_return=r.source_return;
            }
            return done();
        }
        c.pending_=nullptr; // Actual completed CPU call only;request/resources remain pinned.
    } else {
        NativeBatchSlot *target=state==NativeCacheState::Sleep?c.fields_.sleep:c.fields_.wake;
        if (!f.guard || !cell(f.dirty,1) || !slot(c.fields_.sleep) || !slot(c.fields_.wake) || c.fields_.sleep==c.fields_.wake) {
            c.stopped_=true;return done();
        }
        const IOInterruptState prior=IOSimpleLockLockDisableInterrupt(f.guard);
        target->clear();result_.cache_cleared=true;
        const bool rejected=!commands || !count || count>16u;
        const bool extent=!rejected && commandsFit(commands,count,total);
        if (extent) {
            for (uint32_t i=0;i<count;++i) target->commands_[i]=commands[i];
            target->count_=count;target->state_=uint32_t(state);
        }
        *f.dirty=true;result_.dirty_stored=true;
        IOSimpleLockUnlockEnableInterrupt(f.guard,prior);
        if (rejected) {
            c.stopped_=true;result_.assessment=NativeBatchAssessment::SourceInputRejected;
            result_.source_return_available=true;result_.source_return=-22;return done();
        }
        if (!extent) {c.stopped_=true;return done();}
    }
    result_.commands_consumed=count;result_.unconsumed_command_suffix=size_t(count)<total;
    result_.assessment=NativeBatchAssessment::SourceFirstPayloadReturned;
    result_.source_return_available=true;result_.source_return=0;
    return done(); // No extra group,non-batch cache,flush,completion or physical vote claim.
}
}
