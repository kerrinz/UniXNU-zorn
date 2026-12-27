/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_GPUCC_PROXY_VOTE_H
#define ZORN_GEN7_GPUCC_PROXY_VOTE_H
#include "ZornGen7PhysicalClockBindings.h"
namespace ZornGen7Clock {
enum class GpuccProxyAssessment : uint32_t {InputUnavailable,NativeAllocationRetained,NativeClassUnavailable,ForwardErrorRetained,NativeProxyReturned};
struct GpuccProxyResult {
    GpuccProxyAssessment assessment;ZornGen7Rpmh::VddClassResult classes[3];
    uint32_t classes_returned;bool forward_return_available;int32_t forward_return;
    bool native_sequence_returned;
};
// Private compatible forward proxy vote over THIS owner's real class and rail
// objects. Exact source order/num_levels-1 is not a supplied success or chosen
// live voltage. Existing approval stops at the first actual error/unavailable
// result and retains earlier votes/resources; no Linux WARN-loop last-return,
// rollback/unvote, regulator get, reset or retry is fabricated or substituted.
class NativeGpuccProxyVote final {
    friend class ::ZornGen7DarwinBoardOwner;
    NativeGpuccProxyVote(IORecursiveLock *,NativeGmuPhysicalClockBindings &,const uint8_t (&)[32]);
    static bool admitsSourceIdentity(const uint8_t (&)[32]);
    GpuccProxyResult voteWithActualHeldGate(IORecursiveLock *);
    IORecursiveLock *const gate_;NativeGmuPhysicalClockBindings &bindings_;
    uint8_t source_digest_[32];bool attempted_=false;GpuccProxyResult result_{};
};
}
#endif
