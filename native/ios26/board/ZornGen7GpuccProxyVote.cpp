/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7GpuccProxyVote.h"
namespace ZornGen7Clock {
#include "ZornGen7GpuccProxySource.inc"
NativeGpuccProxyVote::NativeGpuccProxyVote(IORecursiveLock *gate,NativeGmuPhysicalClockBindings &fields,const uint8_t (&digest)[32]):
    gate_(gate),bindings_(fields)
{for(size_t i=0;i<32;++i)source_digest_[i]=digest[i];}
bool NativeGpuccProxyVote::admitsSourceIdentity(const uint8_t (&digest)[32])
{
    for(const auto &source:ZornGen7GpuccProxySource::source_digests) {
        bool same=true;for(size_t i=0;i<32;++i)if(source[i]!=digest[i]){same=false;break;}
        if(same)return true;
    }
    return false; // Unmatched source metadata stays unavailable, not a hardware/provider refusal code.
}
GpuccProxyResult NativeGpuccProxyVote::voteWithActualHeldGate(IORecursiveLock *gate)
{
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    if(!gate || gate!=gate_ || !IORecursiveLockHaveLock(gate) || (__builtin_arm_rsr64("DAIF")&aif) ||
       !admitsSourceIdentity(source_digest_))return {};
    if(attempted_)return result_;attempted_=true;
    for(size_t i=0;i<sizeof(ZornGen7GpuccProxySource::classes)/sizeof(uint32_t);++i) {
        auto &actual=bindings_.classes_[ZornGen7GpuccProxySource::classes[i]];
        if(actual.levels<=0)return result_;
        result_.classes[i]=actual.vote.addActualVote(actual.levels-1);
        const auto &step=result_.classes[i];
        if(!step.forward_return_available) {result_.assessment=GpuccProxyAssessment::NativeClassUnavailable;return result_;}
        ++result_.classes_returned;
        if(step.forward_return) {
            result_.assessment=GpuccProxyAssessment::ForwardErrorRetained;
            result_.forward_return_available=true;result_.forward_return=step.forward_return;return result_;
        }
    }
    result_.forward_return_available=true;result_.forward_return=0;
    result_.native_sequence_returned=true;result_.assessment=GpuccProxyAssessment::NativeProxyReturned;
    return result_; // Only three actual class/rail forward0 returns, not clock/controller/GPU readiness.
}
static_assert(sizeof(ZornGen7GpuccProxySource::classes)/sizeof(uint32_t)==3);
}
