/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7GccGpuPrefix.h"
#include <libkern/OSAtomic.h>
#include <libkern/OSByteOrder.h>
namespace ZornGen7Clock {
NativeGccGpuPrefix::NativeGccGpuPrefix(IORecursiveLock *gate,NativeGmuPhysicalClockBindings &fields,
    NativeGmuPhysicalClockBindings::Class &ao,NativeGmuPhysicalClockBindings::Class &mxa):
    gate_(gate),controller_(fields.clocks_[0].fields.controller),classes_{&fields.classes_[0],&ao,&mxa}{}
GccGpuPrefixResult NativeGccGpuPrefix::initializeWithActualHeldGate(IORecursiveLock *gate)
{
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    if(!gate || gate!=gate_ || !IORecursiveLockHaveLock(gate) || (__builtin_arm_rsr64("DAIF")&aif))return {};
    if(attempted_)return result_;attempted_=true;
    result_.assessment=GccGpuPrefixAssessment::GateUpdateRetained;
    // gcc_gpu_cfg_ahb_clk: source always-on update, not a selected frequency,
    // reset or global controller cold probe. Only this GPU CFG bit is changed.
    constexpr uint32_t word=0x71004u/4u;const auto &r=controller_;
    const uintptr_t base=reinterpret_cast<uintptr_t>(r.mapped);
    if(!base || (base&3u) || word<r.source_word_origin)return result_;
    const size_t at=size_t(word-r.source_word_origin)*4u;
    if(at>r.bytes || 4u>r.bytes-at || base>UINTPTR_MAX-at || base+at>UINTPTR_MAX-3u)return result_;
    const uint32_t old=OSReadLittleInt32(r.mapped,at);OSSynchronizeIO();
    if(!(old&1u)){OSSynchronizeIO();OSWriteLittleInt32(r.mapped,at,old|1u);}
    result_.cfg_update_returned=true;
    for(size_t i=0;i<3;++i) {
        auto &c=*classes_[i];if(c.levels<=0){result_.assessment=GccGpuPrefixAssessment::ClassUnavailable;return result_;}
        result_.classes[i]=c.vote.addActualVote(c.levels-1);
        const auto &step=result_.classes[i];
        if(!step.forward_return_available){result_.assessment=GccGpuPrefixAssessment::ClassUnavailable;return result_;}
        ++result_.classes_returned;
        if(step.forward_return) {
            result_.assessment=GccGpuPrefixAssessment::ForwardErrorRetained;
            result_.forward_return_available=true;result_.forward_return=step.forward_return;return result_;
        }
    }
    result_.forward_return_available=true;result_.forward_return=0;
    result_.native_closure_prefix_returned=true;result_.assessment=GccGpuPrefixAssessment::NativeClosurePrefixReturned;
    return result_; // Genuine forward results only; no Linux wrapper0 or UFS/QUP/GPU readiness.
}
}
