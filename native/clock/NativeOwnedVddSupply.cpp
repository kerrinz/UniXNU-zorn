/* SPDX-License-Identifier: GPL-2.0-only */
#include "NativeOwnedVddSupply.h"
#include "ZornGen7ClockVddPrepare.h"
#include <IOKit/IOLib.h>
namespace ZornGen7Rpmh {
// Keep the concrete ARC supply layout in this translation unit. The legacy
// rail only needs its existing forward declaration to select the supplied path.
bool NativeVddRail::suppliedVoltage(int32_t low, int32_t high, CoreVoltageResult &out)
{
    return supplied_->voltageActual(low, high, out);
}
bool NativeVddRail::suppliedEnable(CoreEnableResult &out)
{
    return supplied_->enableActual(out);
}
bool NativeVddRail::suppliedDisable(CoreDisableResult &out)
{
    return supplied_->disableActual(out);
}

NativeOwnedVddSupply::NativeOwnedVddSupply(NativeOwnedArcCore &core,NativeCoreConsumer &consumer,
    NativeCommandCache &cache,NativeReservation &reservation,IORecursiveLock *startup):
    prototype_(core,consumer,cache,reservation,startup){}
bool NativeOwnedVddSupply::prepareActualHeldStartup()
{
    if(prepared_ || retained_)return false;
    prepared_=prototype_.prepareActualHeldStartup();retained_=!prepared_;return prepared_;
}
bool NativeOwnedVddSupply::context() const
{
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    return prepared_ && !retained_ && prototype_.startup_ &&
        !IORecursiveLockHaveLock(prototype_.startup_) && !(__builtin_arm_rsr64("DAIF")&aif);
}
void *NativeOwnedVddSupply::allocatePersistent(size_t size,size_t alignment,void *&base)
{
    if(unpublished_ || !size || !alignment || (alignment&(alignment-1)) || size>SIZE_MAX-(alignment-1))return nullptr;
    base=IOMallocZero(size+alignment-1);if(!base)return nullptr;
    auto at=reinterpret_cast<uintptr_t>(base);
    if(at>UINTPTR_MAX-(size+alignment-2)){unpublished_=base;return nullptr;}
    return reinterpret_cast<void *>((at+alignment-1)&~uintptr_t(alignment-1));
}
struct NativeOwnedVddSupply::VoltageFrame {
    void *allocation;VoltageFrame *next;NativeOwnedArcVoltage operation;OwnedSupplyVoltageResult result{};
    static void *operator new(size_t,void *p) noexcept{return p;}
    VoltageFrame(void *p,NativeOwnedVddSupply &s):allocation(p),next(s.voltages_),
        operation(s.prototype_,s.prototype_.cache_,s.prototype_.reservation_){}
};
struct NativeOwnedVddSupply::EnableFrame {
    void *allocation;EnableFrame *next,*active_previous;NativeOwnedArcEnable operation;OwnedSupplyEnableResult result{};
    static void *operator new(size_t,void *p) noexcept{return p;}
    EnableFrame(void *p,NativeOwnedVddSupply &s):allocation(p),next(s.enables_),active_previous(s.active_),
        operation(s.prototype_.root_,s.prototype_.consumer_,s.prototype_.cache_,s.prototype_.reservation_,s.prototype_.startup_){}
};
struct NativeOwnedVddSupply::DisableFrame {
    void *allocation;DisableFrame *next;OwnedSupplyDisableResult result{};
    struct Slot {alignas(UncoupledArcCoreDisable) unsigned char bytes[sizeof(UncoupledArcCoreDisable)];};
    Slot slots[NativeOwnedArcEnable::capacity]{};
    UncoupledArcCoreDisable *operations[NativeOwnedArcEnable::capacity]{};
    static void *operator new(size_t,void *p) noexcept{return p;}
    DisableFrame(void *p,NativeOwnedVddSupply &s):allocation(p),next(s.disables_){}
};
bool NativeOwnedVddSupply::voltageActual(int32_t low,int32_t high,CoreVoltageResult &out)
{
    if(!context())return false;
    void *base=nullptr;auto *memory=allocatePersistent(sizeof(VoltageFrame),alignof(VoltageFrame),base);
    if(!memory){retained_=true;return false;}
    auto *frame=new(memory) VoltageFrame(base,*this);voltages_=frame;
    frame->result=frame->operation.setActualRange(low,high);
    const auto &r=frame->result;out=r.last;
    out.source_return_available=r.source_return_available;out.source_return=r.source_return;
    retained_=!r.source_return_available || r.source_return;return true;
}
bool NativeOwnedVddSupply::enableActual(CoreEnableResult &out)
{
    if(!context())return false;
    void *base=nullptr;auto *memory=allocatePersistent(sizeof(EnableFrame),alignof(EnableFrame),base);
    if(!memory){retained_=true;return false;}
    auto *frame=new(memory) EnableFrame(base,*this);enables_=frame;
    auto &fresh=frame->operation;const auto &source=prototype_;
    // Registered topology is immutable after CoreFieldsPrepared. Copy only
    // those verified core/consumer identities and ordered dependency locks;
    // reconstruct every leaf actor, never copy completed IRQ request state.
    if(!source.prepared_ || source.dependency_locks_held_ || !source.count_ || source.count_>source.capacity) {
        retained_=true;return false;
    }
    for(size_t i=0;i<source.count_;++i) {
        auto *old=source.frames_[i];
        if(!old || !source.locks_[i]){retained_=true;return false;}
        fresh.frames_[i]=::new(fresh.slots_[i].bytes) NativeOwnedArcEnable::Frame(
            old->core,old->consumer,source.cache_,source.reservation_);
        fresh.locks_[i]=source.locks_[i];
    }
    fresh.count_=source.count_;fresh.prepared_=true;
    frame->result=fresh.enableActual();const auto &r=frame->result;out=r.last;
    out.source_return_available=r.source_return_available;out.source_return=r.source_return;
    retained_=!r.source_return_available || r.source_return;
    if(!retained_)active_=frame;return true;
}
bool NativeOwnedVddSupply::disableActual(CoreDisableResult &out)
{
    if(!context() || !active_)return false;
    void *base=nullptr;auto *memory=allocatePersistent(sizeof(DisableFrame),alignof(DisableFrame),base);
    if(!memory){retained_=true;return false;}
    auto *frame=new(memory) DisableFrame(base,*this);disables_=frame;
    auto &enabled=active_->operation;
    for(size_t i=0;i<enabled.count_;++i) {
        auto &f=*enabled.frames_[i];auto &core=f.core;
        frame->operations[i]=::new(frame->slots[i].bytes) UncoupledArcCoreDisable(
            core.voltage_,core.enable_,core.disable_,&f.consumer,core.supplier_.arc,
            &core.supplier_.voter,enabled.cache_,enabled.reservation_,core.notifiers_);
    }
    frame->result=enabled.disableActual(frame->operations,enabled.count_);
    const auto &r=frame->result;out=r.last;
    out.source_return_available=r.source_return_available;out.source_return=r.source_return;
    retained_=!r.source_return_available || r.source_return;
    if(!retained_)active_=active_->active_previous;return true;
}
}
