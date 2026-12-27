// SPDX-License-Identifier: GPL-2.0-only
#include "ZornGen7SmmuRuntimePm26.h"
#include "ZornGen7SmmuRuntimeSource26.inc"
#include "ZornGen7RscRuntime26.h"
#include <IOKit/IOLib.h>
#include <IOKit/IOPlatformExpert.h>
#include <kern/clock.h>
#include <kern/thread_call.h>
#include <kern/sched_prim.h>
#include <machine/machine_routines.h>

OSDefineMetaClassAndStructors(ZornGen7SmmuRuntimePm26,OSObject)
namespace {
using namespace ZornGen7ColdBoot;
constexpr OperationResult unavailable{Disposition::Unavailable,StatusDomain::Unavailable,0,0};
constexpr OperationResult sourceZero{Disposition::Complete,StatusDomain::Platform32,1,0};
constexpr OperationResult sourceVoid{Disposition::Complete,StatusDomain::Unavailable,0,0};
OperationResult guardFailure(int raw)
{return {Disposition::Failed,StatusDomain::Platform32,1,uint32_t(raw)};}
bool normal(){return preemption_enabled() && !ml_at_interrupt_context();}
struct Invocation {
    bool &busy;explicit Invocation(bool &v):busy(v){busy=true;}
    ~Invocation(){busy=false;}
};
}
struct ZornGen7SmmuRuntimePm26::Storage {
    enum class State {NeedsFirstResume,Resuming,Active,Suspending,NormallySuspended,Retained};
    struct Adapter final : ZornGen7Smmu::ControllerRuntimePm {
        ZornGen7SmmuRuntimePm26 &owner;
        Adapter(ZornGen7SmmuRuntimePm26 &o,ZornGen7Smmu::ControllerPower &p):ControllerRuntimePm(p),owner(o){}
        ZornGen7Smmu::RuntimeGetResult resumeAndGetActual() override{return owner.resumeAndGet();}
        OperationResult markLastBusyActual(const ZornGen7Smmu::ControllerPower::Reference &r) override
        {return owner.markLastBusy(r);}
        OperationResult putAutosuspendActual(const ZornGen7Smmu::ControllerPower::Reference &r) override
        {return owner.putAutosuspend(r);}
    };
    IOService &controller;ZornGen7Smmu::ControllerPower &power;IORecursiveLock &gate;IOWorkLoop &rsc_loop;
    ZornGen7RscRuntime26 &rsc;
    const ZornGen7SmmuRuntimeAuthority26 authority;
    // Real native OS resource claim,not a power/security/DMA permission.
    IOService *claimant=nullptr,*claimParent=nullptr;bool providerOpened=false;
    bool providerClaimUsable() const {
        return normal() && ml_get_interrupts_enabled() && claimant && claimParent && providerOpened &&
            !controller.isInactive() && !claimant->isInactive() && !claimParent->isInactive() &&
            controller.getProvider()==claimParent && claimant->getProvider()==claimParent &&
            controller.isOpen(claimant);
    }
    Adapter adapter;ZornGen7Smmu::ControllerPower::Reference reference;
    ZornGen7Smmu::ControllerPower::Reference *active_reference;bool nativeHeld=false;
    thread_call_t timer=nullptr;
    State state=State::NeedsFirstResume;int32_t usage_count=0;
    bool autosuspend=false,armed=false,last_busy_valid=false,busy=false;
    uint64_t last_busy=0,deadline=0;
    bool queue_returned=false,queue_was_pending=false,cancel_returned=false,cancel_was_pending=false;
    bool authority_returned=false;int authority_status=0;
    volatile bool callback_context_failed=false;
    OperationResult last_transition=unavailable;
    Storage(ZornGen7SmmuRuntimePm26 &o,IOService &d,ZornGen7Smmu::ControllerPower &p,
        IORecursiveLock &g,IOWorkLoop &loop,ZornGen7RscRuntime26 &r,const ZornGen7SmmuRuntimeAuthority26 &a):
        controller(d),power(p),gate(g),rsc_loop(loop),rsc(r),authority(a),adapter(o,p),reference(p),active_reference(&reference){}
    static void *operator new(size_t,void *p) noexcept{return p;}
};
IOReturn ZornGen7SmmuRuntimePm26::create(IOService &controller,ZornGen7Smmu::ControllerPower &power,
    IORecursiveLock &gate,IOWorkLoop &loop,ZornGen7RscRuntime26 &rsc,OSObject &controllerOwner,OSObject &authorityOwner,
    const ZornGen7SmmuRuntimeAuthority26 &authority,ZornGen7SmmuRuntimePm26 *&out)
{
    if(out || !normal() || !ml_get_interrupts_enabled() || !rsc.forwardAllowed() ||
       !authority.admitRuntimeUse || !authority.admitNormalSuspend)return kIOReturnBadArgument;
    // These exact native base classes use the inspected single-owner open
    // contract. A custom/shared-open provider is not an exclusive PM owner.
    const auto *meta=controller.getMetaClass();
    if(meta!=IOPlatformDevice::metaClass && meta!=IOService::metaClass)return kIOReturnUnsupported;
    auto *owner=new ZornGen7SmmuRuntimePm26;if(!owner)return kIOReturnNoMemory;
    if(!owner->init()){owner->release();return kIOReturnNoMemory;}
    owner->retain();owner->pinned_=true;out=owner;
    controller.retain();loop.retain();rsc.retain();controllerOwner.retain();authorityOwner.retain();
    void *memory=IOMallocZero(sizeof(Storage));if(!memory)return kIOReturnNoMemory;
    owner->storage_=new(memory) Storage(*owner,controller,power,gate,loop,rsc,authority);
    auto &s=*owner->storage_;
    if(controller.isInactive())return kIOReturnNotAttached;
    s.claimParent=controller.getProvider();if(!s.claimParent)return kIOReturnNotAttached;
    s.claimParent->retain();
    s.claimant=new IOService;if(!s.claimant)return kIOReturnNoMemory;
    if(!s.claimant->init())return kIOReturnError;
    if(!s.claimant->attach(s.claimParent))return kIOReturnNotAttached;
    s.providerOpened=controller.open(s.claimant,0,nullptr);
    if(!s.providerOpened)return kIOReturnExclusiveAccess;
    if(!s.providerClaimUsable())return kIOReturnNotOpen;
    // Pinned root retains all real claims/partials;no seize,PMinit,close,
    // power operation or failure cleanup is implied by this OS open.
    // Unlike an IOTimer action, this worker does not hold the RSC workloop
    // gate while clock/regulator operations may wait for its IRQ completion.
    owner->storage_->timer=thread_call_allocate_with_options(timerFired,owner,
        THREAD_CALL_PRIORITY_KERNEL,THREAD_CALL_OPTIONS_ONCE);
    return owner->storage_->timer?kIOReturnSuccess:kIOReturnNoMemory;
}
IOReturn ZornGen7SmmuRuntimePm26::createNativeHeld(IOService &controller,ZornGen7Smmu::ControllerPower &power,
    ZornGen7Smmu::ControllerPower::Reference &reference,IOService &claimant,IORecursiveLock &gate,
    IOWorkLoop &loop,ZornGen7RscRuntime26 &rsc,OSObject &controllerOwner,OSObject &codeOwner,
    ZornGen7SmmuRuntimePm26 *&out)
{
    if(out || !normal() || !ml_get_interrupts_enabled() || !rsc.forwardAllowed() || loop.inGate() ||
       !IORecursiveLockHaveLock(&gate) || !power.underStartupGate() ||
       &reference.controller_!=&power || !reference.attempted_ || !reference.held_ ||
       !power.transition_live_ || power.suspended_or_retained_)return kIOReturnNotReady;
    const auto *meta=controller.getMetaClass();
    if(meta!=IOPlatformDevice::metaClass && meta!=IOService::metaClass)return kIOReturnUnsupported;
    if(controller.isInactive() || claimant.isInactive() || !controller.isOpen(&claimant) ||
       !controller.getProvider() || claimant.getProvider()!=controller.getProvider())return kIOReturnNotOpen;
    auto *owner=new ZornGen7SmmuRuntimePm26;if(!owner)return kIOReturnNoMemory;
    if(!owner->init()){owner->release();return kIOReturnNoMemory;}
    owner->retain();owner->pinned_=true;out=owner;
    controller.retain();loop.retain();rsc.retain();controllerOwner.retain();codeOwner.retain();
    void *memory=IOMallocZero(sizeof(Storage));if(!memory)return kIOReturnNoMemory;
    const ZornGen7SmmuRuntimeAuthority26 absent{};
    owner->storage_=new(memory)Storage(*owner,controller,power,gate,loop,rsc,absent);auto &s=*owner->storage_;
    claimant.retain();s.claimant=&claimant;s.claimParent=controller.getProvider();s.claimParent->retain();s.providerOpened=true;
    if(!s.providerClaimUsable())return kIOReturnNotOpen;
    s.timer=thread_call_allocate_with_options(timerFired,owner,THREAD_CALL_PRIORITY_KERNEL,THREAD_CALL_OPTIONS_ONCE);
    if(!s.timer)return kIOReturnNoMemory;
    // The retained frame owns this actual completed hardware reference. The
    // startup hold is a real live PM use,not a sample of an arbitrary count.
    s.active_reference=&reference;s.nativeHeld=true;s.state=Storage::State::Active;s.usage_count=1;
    return kIOReturnSuccess;
}
bool ZornGen7SmmuRuntimePm26::context() const
{
    if(!storage_ || !normal())return false;
    const auto &s=*storage_;
    if(s.nativeHeld && (!s.active_reference || &s.active_reference->controller_!=&s.power ||
       !s.active_reference->attempted_ || !s.active_reference->held_ ||
       !s.power.transition_live_ || s.power.suspended_or_retained_))return false;
    return s.timer && s.providerClaimUsable() && s.rsc.forwardAllowed() &&
        IORecursiveLockHaveLock(&s.gate) && !s.rsc_loop.inGate() &&
        !__atomic_load_n(&s.callback_context_failed,__ATOMIC_ACQUIRE);
}
bool ZornGen7SmmuRuntimePm26::nativeHeldFor(IOService &controller,IORecursiveLock &gate) const
{
    return context() && storage_->nativeHeld && &storage_->controller==&controller &&
        &storage_->gate==&gate && storage_->state==Storage::State::Active && storage_->usage_count>=1;
}
ZornGen7Smmu::ControllerRuntimePm *ZornGen7SmmuRuntimePm26::interfaceForBoundDomain()
{return context() && storage_->state!=Storage::State::Retained?&storage_->adapter:nullptr;}
bool ZornGen7SmmuRuntimePm26::setSourceAutosuspendAfterAttach()
{
    if(!context())return false;
    auto &s=*storage_;
    if(s.busy || s.state!=Storage::State::Active || s.usage_count<=0 || s.armed)return false;
    s.autosuspend=true;return true;
}
ZornGen7Smmu::RuntimeGetResult ZornGen7SmmuRuntimePm26::resumeAndGet()
{
    if(!context())return {unavailable,nullptr};
    auto &s=*storage_;using State=Storage::State;
    if(s.busy || s.state==State::Retained || s.state==State::Resuming || s.state==State::Suspending ||
       s.usage_count<0 || s.usage_count==INT32_MAX)return {unavailable,nullptr};
    Invocation invocation(s.busy);
    s.authority_returned=false;
    if(!s.nativeHeld){
        const int raw=s.authority.admitRuntimeUse(s.authority.cookie,s.controller);
        s.authority_status=raw;s.authority_returned=true;
        if(raw){s.state=State::Retained;s.last_transition=guardFailure(raw);return {s.last_transition,nullptr};}
    }else if(s.state!=State::Active || s.usage_count<1){return {unavailable,nullptr};}
    if(!s.providerClaimUsable()){s.state=State::Retained;return {unavailable,nullptr};}
    if(s.state==State::Active) {
        if(s.armed) {
            s.armed=false;s.cancel_was_pending=thread_call_cancel(s.timer);s.cancel_returned=true;
        }
        ++s.usage_count;return {sourceZero,s.active_reference};
    }
    if(s.usage_count || s.armed)return {unavailable,nullptr};
    if(s.state==State::NormallySuspended) {
        // The prior reference was fully balanced by real suspend. Start a new
        // reference object; a failed/uncertain reference is never reconstructed.
        static_assert(__is_trivially_destructible(ZornGen7Smmu::ControllerPower::Reference));
        ::new(static_cast<void *>(&s.reference)) ZornGen7Smmu::ControllerPower::Reference(s.power);
    } else if(s.state!=State::NeedsFirstResume)return {unavailable,nullptr};
    s.state=State::Resuming;s.last_transition=s.power.resumeActual(s.reference);
    if(s.last_transition.disposition!=Disposition::Complete) {
        s.state=State::Retained;return {s.last_transition,nullptr};
    }
    if(!s.providerClaimUsable()){s.state=State::Retained;return {unavailable,nullptr};}
    s.state=State::Active;s.usage_count=1;
    return {sourceZero,s.active_reference}; // Only after the actual power callback.
}
OperationResult ZornGen7SmmuRuntimePm26::markLastBusy(const ZornGen7Smmu::ControllerPower::Reference &reference)
{
    if(!context())return unavailable;
    auto &s=*storage_;
    if(s.busy || s.state!=Storage::State::Active || s.usage_count<=0 || &reference!=s.active_reference)return unavailable;
    clock_get_uptime(&s.last_busy);s.last_busy_valid=true;return sourceVoid;
}
OperationResult ZornGen7SmmuRuntimePm26::putAutosuspend(const ZornGen7Smmu::ControllerPower::Reference &reference)
{
    if(!context())return unavailable;
    auto &s=*storage_;
    if(s.busy || s.state!=Storage::State::Active || s.usage_count<=0 || &reference!=s.active_reference ||
       !s.last_busy_valid)return unavailable;
    // Per-domain get/put balances above the retained startup use. Dropping
    // that hold needs a genuine owner stop/handoff,not a usage0 inference.
    if(s.nativeHeld && s.usage_count<=1)return unavailable;
    Invocation invocation(s.busy);
    --s.usage_count;if(s.usage_count)return sourceZero;
    uint64_t now=0;clock_get_uptime(&now);s.deadline=now;
    if(s.autosuspend) {
        uint64_t interval=0;clock_interval_to_absolutetime_interval(
            ZornGen7SmmuRuntimeSource26::attach_delay_ms,1000000,&interval);
        if(s.last_busy>UINT64_MAX-interval) {
            s.state=Storage::State::Retained;s.last_transition=unavailable;return unavailable;
        }
        const uint64_t expiry=s.last_busy+interval;if(expiry>now)s.deadline=expiry;
    }
    s.armed=true;
    s.queue_was_pending=thread_call_enter_delayed(s.timer,s.deadline);s.queue_returned=true;
    // Native API boolean means "previously pending", not success/error.
    return sourceZero;
}
void ZornGen7SmmuRuntimePm26::timerFired(void *cookie,void *)
{
    auto *owner=static_cast<ZornGen7SmmuRuntimePm26 *>(cookie);
    if(!owner || !owner->storage_)return;
    auto &s=*owner->storage_;
    if(!normal()) {__atomic_store_n(&s.callback_context_failed,true,__ATOMIC_RELEASE);return;}
    IORecursiveLockLock(&s.gate);
    if(s.busy){IORecursiveLockUnlock(&s.gate);return;}
    s.busy=true;
    auto done=[&]{s.busy=false;IORecursiveLockUnlock(&s.gate);};
    if(!owner->context()) {
        s.state=Storage::State::Retained;s.last_transition=unavailable;done();return;
    }
    if(!s.armed || s.state!=Storage::State::Active || s.usage_count){done();return;}
    uint64_t now=0;clock_get_uptime(&now);
    if(now<s.deadline) {
        // A cancelled old callback may already be running. Recheck the current
        // real deadline; ONCE defers a re-enqueue until this invocation returns.
        s.queue_was_pending=thread_call_enter_delayed(s.timer,s.deadline);s.queue_returned=true;done();return;
    }
    s.armed=false;s.authority_returned=false;
    if(s.nativeHeld || !s.authority.admitNormalSuspend){s.state=Storage::State::Retained;s.last_transition=unavailable;done();return;}
    const int raw=s.authority.admitNormalSuspend(s.authority.cookie,s.controller);
    s.authority_status=raw;s.authority_returned=true;
    if(raw) {s.state=Storage::State::Retained;s.last_transition=guardFailure(raw);done();return;}
    if(!s.providerClaimUsable()){s.state=Storage::State::Retained;done();return;}
    s.state=Storage::State::Suspending;s.last_transition=s.power.suspendActual(s.reference);
    if(s.last_transition.disposition==Disposition::Complete && s.providerClaimUsable()) {
        s.state=Storage::State::NormallySuspended;s.last_busy_valid=false;
    } else s.state=Storage::State::Retained;
    done(); // No reset, release, rollback, timer retry or error clearing.
}
void ZornGen7SmmuRuntimePm26::free()
{
    if(pinned_)return;OSObject::free();
}
