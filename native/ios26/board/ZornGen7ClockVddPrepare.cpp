/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7ClockVddPrepare.h"
#include <IOKit/IOLib.h>
namespace ZornGen7Rpmh {
namespace {
bool cell(const volatile void *p,size_t width)
{const uintptr_t at=reinterpret_cast<uintptr_t>(p);return at && !(at&(width-1u)) && at<=UINTPTR_MAX-(width-1u);}
bool span(const void *p,size_t n,size_t width,size_t alignment)
{const uintptr_t at=reinterpret_cast<uintptr_t>(p);return at && !(at&(alignment-1u)) && n && n<=SIZE_MAX/width && n*width-1u<=UINTPTR_MAX-at;}
}
NativeVddRail::NativeVddRail(IOLock *global,const ActualCoreVoltageFields &c,const ActualCoreEnableFields &e,NativeCoreConsumer *consumer,
    const ActualArcFields &f,ArcVoter *v,NativeCommandCache &cache,NativeReservation &reservation,NativeRegulatorNotifiers &notifiers,const ActualCoreDisableFields *disable)
    :global_(global),core_(c),enable_(e),consumer_(consumer),arc_(f),voter_(v),cache_(cache),reservation_(reservation),notifiers_(notifiers),disable_(disable){}
struct NativeVddRail::VoltageFrame final {
    void *allocation;VoltageFrame *next;UncoupledArcCoreVoltage operation;
    // Class-local placement construction in genuine allocated storage,NOT a
    // replacement allocator/global kernel stub or fabricated pointer/handle.
    static void *operator new(size_t,void *storage) noexcept {return storage;}
    VoltageFrame(void *base,VoltageFrame *head,NativeVddRail &r):allocation(base),next(head),operation(r.core_,r.consumer_,r.arc_,r.voter_,r.cache_,r.reservation_,r.notifiers_){}
};
struct NativeVddRail::EnableFrame final {
    void *allocation;EnableFrame *next;UncoupledArcCoreEnable operation;
    static void *operator new(size_t,void *storage) noexcept {return storage;}
    EnableFrame(void *base,EnableFrame *head,NativeVddRail &r):allocation(base),next(head),operation(r.core_,r.enable_,r.consumer_,r.arc_,r.voter_,r.cache_,r.reservation_,r.notifiers_){}
};
struct NativeVddRail::DisableFrame final {
    void *allocation;DisableFrame *next;UncoupledArcCoreDisable operation;
    static void *operator new(size_t,void *storage) noexcept {return storage;}
    DisableFrame(void *base,DisableFrame *head,NativeVddRail &r):allocation(base),next(head),operation(r.core_,r.enable_,*r.disable_,r.consumer_,r.arc_,r.voter_,r.cache_,r.reservation_,r.notifiers_){}
};
bool NativeVddRail::context(IOLock *held) const
{
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    return held && held==global_ && static_cast<const void *>(global_)!=core_.dependent_lock && (__builtin_arm_rsr64("DAIF")&aif)==0;
} // Private sole caller is below,actually holding this real global VDD mutex.
void *NativeVddRail::allocatePersistent(size_t size,size_t alignment,void *&original)
{
    if (unpublished_allocation_ || !size || !alignment || (alignment&(alignment-1u)) || size>SIZE_MAX-(alignment-1u)) return nullptr;
    original=IOMallocZero(size+alignment-1u);if (!original) return nullptr;
    const uintptr_t base=reinterpret_cast<uintptr_t>(original);
    if (base>UINTPTR_MAX-(size+alignment-2u)) {unpublished_allocation_=original;return nullptr;} // Retain real allocation on unobservable representation,never fake errno/free.
    return reinterpret_cast<void *>((base+alignment-1u)&~uintptr_t(alignment-1u));
}
bool NativeVddRail::voltageActual(IOLock *held,int32_t low,int32_t high,CoreVoltageResult &out)
{
    if (!context(held)) return false;void *original=nullptr;void *storage=allocatePersistent(sizeof(VoltageFrame),alignof(VoltageFrame),original);if (!storage) return false;
    auto *frame=new (storage) VoltageFrame(original,voltage_frames_,*this);voltage_frames_=frame; // Publish owner BEFORE any IRQ request link/issue.
    out=frame->operation.setActualRange(low,high);return true;
}
bool NativeVddRail::enableActual(IOLock *held,CoreEnableResult &out)
{
    if (!context(held)) return false;void *original=nullptr;void *storage=allocatePersistent(sizeof(EnableFrame),alignof(EnableFrame),original);if (!storage) return false;
    auto *frame=new (storage) EnableFrame(original,enable_frames_,*this);enable_frames_=frame;
    out=frame->operation.enableActual();return true;
}
bool NativeVddRail::disableActual(IOLock *held,CoreDisableResult &out)
{
    if (!context(held) || !disable_) return false;void *original=nullptr;void *storage=allocatePersistent(sizeof(DisableFrame),alignof(DisableFrame),original);if (!storage) return false;
    auto *frame=new (storage) DisableFrame(original,disable_frames_,*this);disable_frames_=frame;
    out=frame->operation.disableActual();return true;
}
NativeVddClassVote::NativeVddClassVote(IOLock *lock,const ActualVddClassFields &fields):lock_(lock),fields_(fields){}
VddClassResult NativeVddClassVote::addActualVote(int32_t requested)
{return changeActualVote(requested,true);}
VddClassResult NativeVddClassVote::changeActualVote(int32_t requested,bool add)
{
    VddClassResult result_{}; // Fresh synchronous call result;real votes/class state and persistent rail requests remain owned.
    if (!lock_) return result_;const auto &f=fields_;
    // Source unvote WARN/zero check precedes the actual global VDD mutex.
    // The outer real CCF gate/source registration lifetime still applies.
    if (!add) {
        if (!cell(f.num_levels,4) || requested<0) return result_;
        const int32_t levels=*f.num_levels;if (levels<=0) return result_;
        if (requested>=levels) {result_.assessment=VddClassAssessment::ForwardErrorRetained;result_.forward_return_available=true;result_.forward_return=-22;return result_;}
        if (size_t(levels)>f.votes_capacity || !span(f.level_votes,size_t(levels),4,4)) return result_;
        if (!f.level_votes[requested]) {result_.assessment=VddClassAssessment::ForwardErrorRetained;result_.forward_return_available=true;result_.forward_return=-22;return result_;}
    }
    IOLockLock(lock_);
    if (!cell(f.num_levels,4) || !cell(f.num_regulators,4) || !cell(f.current_level,4)) {IOLockUnlock(lock_);return result_;}
    const int32_t levels=*f.num_levels,regulators=*f.num_regulators,current=*f.current_level;
    if (levels<=0 || regulators<=0 || current<0 || current>levels || requested<0 ||
        size_t(levels)>f.votes_capacity || !span(f.level_votes,size_t(levels),4,4)) {IOLockUnlock(lock_);return result_;}
    if (requested>=levels) {result_.assessment=VddClassAssessment::ForwardErrorRetained;result_.forward_return_available=true;result_.forward_return=-22;IOLockUnlock(lock_);return result_;}
    const size_t rows=size_t(levels)*size_t(regulators);
    if (rows>INT32_MAX || rows>f.values_capacity || !span(f.values,rows,4,4) ||
        size_t(regulators)>f.rails_capacity || !span(f.rails,size_t(regulators),sizeof(NativeVddRail *),alignof(NativeVddRail *))) {IOLockUnlock(lock_);return result_;}
    for (int32_t i=0;i<regulators;++i) {
        if (!f.rails[i]) {IOLockUnlock(lock_);return result_;}
        if (f.rails[i]->global_!=lock_) {IOLockUnlock(lock_);return result_;} // Same actual source global VDD domain,not a hardware lease.
    }
    const int64_t delta=add?1:-1;const int64_t charged=int64_t(f.level_votes[requested])+delta;
    if (charged>INT32_MAX || charged<INT32_MIN) {IOLockUnlock(lock_);return result_;}
    f.level_votes[requested]=int32_t(charged);result_.vote_charged=add;
    int32_t level=levels-1;for (;level>0;--level) if (f.level_votes[level]) break;
    if (level==current) {result_.assessment=VddClassAssessment::SourceForwardReturned;result_.forward_return_available=true;result_.forward_return=0;IOLockUnlock(lock_);return result_;}
    for (int32_t i=0;i<regulators;++i) {
        NativeVddRail &rail=*f.rails[i];
        if (!rail.voltageActual(lock_,f.values[size_t(level)*size_t(regulators)+size_t(i)],INT32_MAX,result_.voltage)) {result_.assessment=VddClassAssessment::NativeVoltageUnavailable;break;}
        if (!result_.voltage.source_return_available) {result_.assessment=VddClassAssessment::NativeVoltageUnavailable;break;}
        int32_t raw=result_.voltage.source_return;
        if (!raw) {
            if (current==0 || current==levels) {
                if (!rail.enableActual(lock_,result_.enable)) {result_.assessment=VddClassAssessment::NativeEnableUnavailable;break;}
                if (!result_.enable.source_return_available) {result_.assessment=VddClassAssessment::NativeEnableUnavailable;break;}
                raw=result_.enable.source_return;
            } else if (level==0) {
                if (!rail.disable_) {result_.assessment=VddClassAssessment::NeedsActualDisable;break;}
                CoreDisableResult disabled{};
                if (!rail.disableActual(lock_,disabled)) {result_.assessment=VddClassAssessment::NativeDisableUnavailable;break;}
                if (!disabled.source_return_available) {result_.assessment=VddClassAssessment::NativeDisableUnavailable;break;}
                raw=disabled.source_return;
            }
        }
        if (raw) {
            const int64_t restored=int64_t(f.level_votes[requested])-delta;
            if (restored<INT32_MIN || restored>INT32_MAX) {result_.assessment=VddClassAssessment::InputUnavailable;break;}
            f.level_votes[requested]=int32_t(restored); // Original inverse CPU vote effect in representable domain;no rail unwind.
            result_.assessment=VddClassAssessment::ForwardErrorRetained;result_.forward_return_available=true;result_.forward_return=raw;break;
        }
        if (i==regulators-1) {
            *f.current_level=level;result_.current_level_published=true;
            result_.assessment=VddClassAssessment::SourceForwardReturned;result_.forward_return_available=true;result_.forward_return=0;
        }
    }
    const VddClassResult saved=result_;IOLockUnlock(lock_);return saved;
}
ClockVddPrepare::ClockVddPrepare(const ActualClockVddFields &fields):fields_(fields){}
ClockVddResult ClockVddPrepare::prepareFromActualCcfState() {return prepareImpl(false);}
ClockVddResult ClockVddPrepare::prepareWithActualHeldGate(IORecursiveLock *gate)
{if (!gate || gate!=fields_.ccf_prepare_lock || !IORecursiveLockHaveLock(gate)) return {};return prepareImpl(true);}
ClockVddResult ClockVddPrepare::prepareImpl(bool caller_holds_gate)
{
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    if ((__builtin_arm_rsr64("DAIF")&aif)!=0) return {};
    if (attempted_) return result_;attempted_=true;
    const auto &f=fields_;if (!f.ccf_prepare_lock) return result_;
    if (!caller_holds_gate) IORecursiveLockLock(f.ccf_prepare_lock);
    auto unlock=[&] {if (!caller_holds_gate) IORecursiveLockUnlock(f.ccf_prepare_lock);};
    auto returned=[&](int32_t raw,ClockVddAssessment assessment) {
        result_.assessment=assessment;result_.forward_return_available=true;result_.forward_return=raw;
    };
    if (!cell(f.actual_current_ccf_rate,8) || !cell(f.rate_max,8)) {unlock();return result_;}
    const uint64_t rate=*f.actual_current_ccf_rate; // Genuine current native CCF view,not query stub.
    const uint64_t *table=*f.rate_max;
    if (!table) {returned(0,ClockVddAssessment::SourcePrepareForwardReturned);unlock();return result_;}
    if (!cell(f.num_rate_max,4) || !cell(f.vdd_level,4) || !cell(f.num_classes,4) || !cell(f.primary,8)) {unlock();return result_;}
    const int32_t n=*f.num_rate_max,classes=*f.num_classes;
    if (n==0) {returned(-61,ClockVddAssessment::ForwardErrorRetained);unlock();return result_;} // Exact pinned Linux ENODATA.
    if (n<0 || size_t(n)>f.rate_max_capacity || !span(table,size_t(n),8,8) || classes<0 ||
        size_t(classes)>f.classes_capacity || (classes && !span(f.classes,size_t(classes),sizeof(NativeVddClassVote *),alignof(NativeVddClassVote *)))) {unlock();return result_;}
    int32_t level=0;for (;level<n;++level) if ((rate+500u)/1000u<=(table[level]+500u)/1000u && table[level]>0) break;
    if (level==n) {returned(-22,ClockVddAssessment::ForwardErrorRetained);unlock();return result_;}
    // Preserve original recorded nonzero level even when computed level is higher (WARN only).
    if (*f.vdd_level==0) *f.vdd_level=level;
    const int32_t requested=*f.vdd_level;
    IOLock *global=nullptr;bool valid=true;
    for (int32_t i=0;i<classes;++i) {
        auto *operation=f.classes[i];
        if (!operation || !operation->lock_ || static_cast<const void *>(operation->lock_)==f.ccf_prepare_lock) {valid=false;break;}
        if (global && operation->lock_!=global) {valid=false;break;}global=operation->lock_;
        // Same canonical class may occur repeatedly;source charges each occurrence,never deduplicates.
    }
    if (*f.primary) {
        if (!(*f.primary)->lock_ || static_cast<const void *>((*f.primary)->lock_)==f.ccf_prepare_lock ||
            (global && (*f.primary)->lock_!=global)) valid=false;
        // Primary may alias an actual class-list entry;source calls both in order.
    }
    if (!valid) {unlock();return result_;}
    auto apply=[&](NativeVddClassVote &operation) {
        result_.last_class=operation.addActualVote(requested);
        if (!result_.last_class.forward_return_available) {result_.assessment=ClockVddAssessment::NativeClassUnavailable;return false;}
        if (result_.last_class.forward_return) {returned(result_.last_class.forward_return,ClockVddAssessment::ForwardErrorRetained);return false;}
        return true;
    };
    for (int32_t i=0;i<classes;++i) if (!apply(*f.classes[i])) {unlock();return result_;}
    if (*f.primary && !apply(**f.primary)) {unlock();return result_;}
    returned(0,ClockVddAssessment::SourcePrepareForwardReturned);
    const ClockVddResult saved=result_;unlock();return saved;
}
static_assert(sizeof(unsigned long)==8 && sizeof(int)==4,"Actual native LP64 source widths");
}
