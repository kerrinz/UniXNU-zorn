/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_NATIVE_CCF_UNPREPARE_H
#define ZORN_GEN7_NATIVE_CCF_UNPREPARE_H
#include "ZornGen7NativeCcfPrepare.h"
namespace ZornGen7Clock {
enum class CcfUnprepareAssessment : uint32_t {InputUnavailable,NativeCallbackUnavailable,NeedsActualRuntimePm,SourceVoidReturned};
struct CcfUnprepareResult {CcfUnprepareAssessment assessment;bool source_void_returned;PllDisableResult pll;ZornGen7Rpmh::VddUnprepareResult vdd;};
/* Exact normal core unprepare under real recursive prepare gate,count0/last-
 * critical WARN no-op,SET_RATE_GATE unprotect BEFORE count decrement and
 * source WARN-enabled-count observation without new rejection. Last reference
 * calls actual PLL conditional inner-disable THEN VDD unvote,or RCG VDD-only,
 * then parent recursion and actual runtime-PM put branch. PM=true remains
 * explicit missing native operation,not source0;partial earlier states retain.
 * Concrete child error/unknown stops parent/PM forward under approved variant;
 * no automatic cleanup/retry or source void errno fabricated. This is normal
 * source ref lifecycle,not GPU stop/power/owner policy or a lease from counts.
 * Root supplies actual same counts/parents/protection/ops/fresh callback objects,
 * source lock/no-top-level-clk-notifier-reentry/map/rail/ref/fault lifetimes.
 * Every actual occurrence requires fresh persistent operations;this is not a
 * fully registered repeatable native clock service/allocator/provider instance.
 * No native/API/unprepare/clock/getter/MMIO/model/device execution in build.
 */
class NativeCcfUnprepare final {
public:
    NativeCcfUnprepare(IORecursiveLock *actual_prepare_gate,NativeCcfPrepareNode *const *actual_root);CcfUnprepareResult unprepareActual();
private:
    friend class NativeCcfParentMigration;
    friend class NativeCcfSetRate;
    IORecursiveLock *const gate_;NativeCcfPrepareNode *const *const root_;bool attempted_=false;CcfUnprepareResult result_{};
    CcfUnprepareResult unprepareWithActualHeldGate(IORecursiveLock *);CcfUnprepareResult run(bool held);
    static bool cell(const volatile void *,size_t);bool unprotectNode(NativeCcfPrepareNode *);bool unprepareNode(NativeCcfPrepareNode *);bool callback(NativeCcfPrepareNode &);
};
}
#endif
