/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_GCC_GPLL0_POST_DIV_RATE_H
#define ZORN_GEN7_GCC_GPLL0_POST_DIV_RATE_H
#include "ZornGen7RegisterConfig.h"
#include <IOKit/IOLocks.h>
namespace ZornGen7Clock {
enum class GccPostDivAssessment : uint32_t {InputUnavailable,SourceArithmeticUnavailable,SourceVoteNoopReturned,SourceSetReturned};
struct GccPostDivResult {GccPostDivAssessment assessment;bool source_return_available;int32_t source_return;bool user_ctl_read_returned,update_returned;uint32_t actual_user_ctl;};
/* Exact gcc_gpll0_out_even -> lucid_evo postdiv set callback. Source USER_CTL
 * byte0x18,VOTE_RUN bit25 precedes arithmetic/table consumption. Otherwise
 * source DIV_ROUND_UP_ULL uses unsigned64 addition and do_div's u32 divisor;
 * original int narrowing and table2 entries include {1,2} then {0,0}. No match
 * retains actual USER_CTL val as source does,not an invented default zero.
 * Before source-undefined zero division/signed shift retain actual state with
 * no source return/errno fabricated. This is arithmetic observability,not a
 * selected rate/geometry/security/owner policy or an upstream bug fix claim.
 * Actual CCF rounded new-rate and parent operand/gate/map/rail/registration
 * lifetimes are mandatory. Native RMW must return;no regmap status provided by
 * a success peer. Private single-use operation is only invoked by real CCF;
 * source0/vote no-op is not physical frequency/clock/owner/stop qualification.
 * No getter/public address accessor,provider/model/instance or native/API/
 * MMIO/allocator/clock/callback/device execution or runtime selection in build.
 */
class GccGpll0PostDivRate final {
public:
    GccGpll0PostDivRate(IORecursiveLock *actual_prepare_gate,const ZornGen7RegisterConfig::Region &actual_gcc);
private:
    friend class NativeCcfSetRate;
    IORecursiveLock *const gate_;const ZornGen7RegisterConfig::Region gcc_;bool attempted_=false;GccPostDivResult result_{};
    GccPostDivResult setWithActualHeldGate(IORecursiveLock *,const volatile uint64_t *actual_new_rate,uint64_t actual_parent_rate);
};
}
#endif
