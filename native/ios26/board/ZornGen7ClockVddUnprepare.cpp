/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7ClockVddUnprepare.h"
namespace ZornGen7Rpmh {
namespace {
bool cell(const volatile void *p,size_t width)
{const uintptr_t at=reinterpret_cast<uintptr_t>(p);return at && !(at&(width-1u)) && at<=UINTPTR_MAX-(width-1u);}
bool span(const void *p,size_t n,size_t width,size_t alignment)
{const uintptr_t at=reinterpret_cast<uintptr_t>(p);return at && !(at&(alignment-1u)) && n && n<=SIZE_MAX/width && n*width-1u<=UINTPTR_MAX-at;}
}
ClockVddUnprepare::ClockVddUnprepare(const ActualClockVddFields &f):fields_(f){}
VddUnprepareResult ClockVddUnprepare::unprepareActual() {return run(false);}
VddUnprepareResult ClockVddUnprepare::unprepareWithActualHeldGate(IORecursiveLock *gate)
{if (!gate || gate!=fields_.ccf_prepare_lock || !IORecursiveLockHaveLock(gate)) return {};return run(true);}
VddUnprepareResult ClockVddUnprepare::run(bool held)
{
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);if ((__builtin_arm_rsr64("DAIF")&aif)!=0 || attempted_) return {};attempted_=true;
    const auto &f=fields_;if (!f.ccf_prepare_lock) return result_;if (!held) IORecursiveLockLock(f.ccf_prepare_lock);
    auto finish=[&] {const auto saved=result_;if (!held) IORecursiveLockUnlock(f.ccf_prepare_lock);return saved;};
    auto complete=[&] {result_.assessment=VddUnprepareAssessment::SourceVoidReturned;result_.source_void_returned=true;};
    if (!cell(f.rate_max,8)) return finish();if (!*f.rate_max) {complete();return finish();}
    if (!cell(f.vdd_level,4) || !cell(f.num_classes,4) || !cell(f.primary,8)) return finish();const int32_t classes=*f.num_classes,level=*f.vdd_level;
    if (classes<0 || size_t(classes)>f.classes_capacity || (classes && !span(f.classes,size_t(classes),sizeof(NativeVddClassVote *),alignof(NativeVddClassVote *)))) return finish();
    IOLock *global=nullptr;
    for (uint32_t i=0;i<uint32_t(classes);++i) {
        auto *op=f.classes[i];if (!op || !op->lock_ || static_cast<const void *>(op->lock_)==f.ccf_prepare_lock || (global && global!=op->lock_)) return finish();global=op->lock_;
        // Repeated canonical class is an actual second source unvote,not old actor success replay.
    }
    if (*f.primary) {
        auto *op=*f.primary;if (!op->lock_ || static_cast<const void *>(op->lock_)==f.ccf_prepare_lock || (global && global!=op->lock_)) return finish();
        // Primary/class alias follows original source membership/order.
    }
    auto apply=[&](NativeVddClassVote &op) {
        result_.last_class=op.changeActualVote(level,false);
        if (!result_.last_class.forward_return_available) {result_.assessment=VddUnprepareAssessment::NativeClassUnavailable;return false;}
        if (result_.last_class.forward_return) {result_.assessment=VddUnprepareAssessment::LowerErrorRetained;return false;}return true;
    };
    for (uint32_t i=0;i<uint32_t(classes);++i) if (!apply(*f.classes[i])) return finish();
    if (*f.primary && !apply(**f.primary)) return finish();complete();return finish();
}
}
