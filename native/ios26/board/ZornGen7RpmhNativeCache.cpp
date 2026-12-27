/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7RpmhNativeCache.h"
namespace ZornGen7Rpmh {
namespace {
bool span(const volatile void *p,size_t count,size_t width,size_t alignment)
{
    const uintptr_t at=reinterpret_cast<uintptr_t>(p);
    return at && !(at&(alignment-1u)) && count && width && count<=SIZE_MAX/width &&
        count*width-1u<=UINTPTR_MAX-at;
}
}
NativeCommandCache::NativeCommandCache(const ActualNativeCacheFields &f):fields_(f){}
bool NativeCommandCache::inputs() const
{
    const auto &f=fields_;
    return f.guard && f.capacity>=250 && span(f.entries,250,sizeof(NativeCacheEntry),alignof(NativeCacheEntry)) &&
        span(f.used,1,4,4) && span(f.dirty,1,1,1) && span(f.in_solver_mode,1,1,1) &&
        span(f.controller_flags,1,4,4);
}
NativeCacheResult NativeCommandCache::cacheActual(NativeCacheState state,const TcsCommand *commands,uint32_t count)
{
    NativeCacheResult out{};constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    if ((__builtin_arm_rsr64("DAIF")&aif)!=0 || !inputs() ||
        (state!=NativeCacheState::Sleep && state!=NativeCacheState::WakeOnly && state!=NativeCacheState::ActiveOnly)) return out;
    const auto &f=fields_;
    if (state==NativeCacheState::ActiveOnly && (*f.controller_flags&1u)) {
        const IOInterruptState prior=IOSimpleLockLockDisableInterrupt(f.guard);
        const bool solver=*f.in_solver_mode;
        IOSimpleLockUnlockEnableInterrupt(f.guard,prior);
        if (solver) {
            out.assessment=NativeCacheAssessment::SourceSolverRejected;
            out.source_return_available=true;out.source_return=-16;return out;
        }
    }
    if (!commands || !count || count>16) {
        out.assessment=NativeCacheAssessment::SourceInputRejected;
        out.source_return_available=true;out.source_return=-22;return out;
    }
    if (!span(commands,count,sizeof(TcsCommand),alignof(TcsCommand))) return out;
    // Real producer owns immutable commands across calls;no caller queue/model.
    for (uint32_t i=0;i<count;++i) {
        const IOInterruptState prior=IOSimpleLockLockDisableInterrupt(f.guard);
        const uint32_t used=*f.used;
        if (used>=250) {
            IOSimpleLockUnlockEnableInterrupt(f.guard,prior);
            out.assessment=NativeCacheAssessment::SourceCapacityRejected;
            out.source_return_available=true;out.source_return=-12;return out;
        }
        uint32_t at=0;
        for (;at<used;++at) if (f.entries[at].address==commands[i].addr) break;
        NativeCacheEntry &entry=f.entries[at];
        if (at==used) {
            entry.sleep_value=UINT32_MAX;entry.wake_value=UINT32_MAX;*f.used=used+1u;
        }
        entry.address=commands[i].addr;
        const uint32_t before_sleep=entry.sleep_value,before_wake=entry.wake_value;
        if (state==NativeCacheState::Sleep) entry.sleep_value=commands[i].data;
        else entry.wake_value=commands[i].data;
        *f.dirty=*f.dirty || ((entry.sleep_value!=before_sleep || entry.wake_value!=before_wake) &&
            entry.sleep_value!=UINT32_MAX && entry.wake_value!=UINT32_MAX);
        ++out.commands_cached;
        IOSimpleLockUnlockEnableInterrupt(f.guard,prior);
    }
    out.assessment=NativeCacheAssessment::SourceCacheReturned;
    out.source_return_available=true;out.source_return=0;return out;
}
}
