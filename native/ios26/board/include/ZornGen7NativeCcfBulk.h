/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_NATIVE_CCF_BULK_H
#define ZORN_GEN7_NATIVE_CCF_BULK_H
#include "ZornGen7NativeCcfDisable.h"
#include "ZornGen7NativeCcfEnable.h"
#include "ZornGen7NativeCcfUnprepare.h"
namespace ZornGen7Smmu {class ControllerPower;}
namespace ZornGen7Clock {
class NativeCcfBulk;
/* Real native source clock-entry binding,owned/created by actual clock-array
 * registration in source order. Canonical actual gates and nullable native core
 * cell feed fresh synchronous operations on each source pass/occurrence;no
 * attempted actor,callback result or caller-provided success operation.
 * Constructor definitions do not instantiate a slot/provider/tree in build.
 */
class NativeCcfBulkSlot final {
public:
    NativeCcfBulkSlot(IORecursiveLock *actual_prepare_gate,IOSimpleLock *actual_enable_lock,
        NativeCcfPrepareNode *const *actual_nullable_core);
    NativeCcfBulkSlot(const NativeCcfBulkSlot &)=delete;NativeCcfBulkSlot &operator=(const NativeCcfBulkSlot &)=delete;
private:
    friend class GmuClockEnable;
    friend class NativeCcfBulk;
    IORecursiveLock *const prepare_gate_;IOSimpleLock *const enable_gate_;NativeCcfPrepareNode *const *const core_;
};
struct ActualCcfBulkFields {
    const volatile int32_t *num_clocks;
    const NativeCcfBulkSlot *slots;size_t slots_capacity;
};
enum class CcfBulkAssessment : uint32_t {InputUnavailable,NativePrepareUnavailable,NativeEnableUnavailable,SourceReturned};
struct CcfBulkResult {
    CcfBulkAssessment assessment;bool source_return_available;int32_t source_return;
    int32_t prepare_entries_returned,enable_entries_returned;
    CcfPrepareResult prepare;CcfEnableResult enable;
};
enum class CcfBulkReleaseAssessment : uint32_t {
    InputUnavailable, NativeDisableIncomplete, NativeUnprepareIncomplete, SourceVoidReturned
};
struct CcfBulkReleaseResult {
    CcfBulkReleaseAssessment assessment;
    int32_t disable_entries_returned, unprepare_entries_returned;
    CcfDisableResult disable;
    CcfUnprepareResult unprepare;
};
/* Actual clk_bulk_prepare_enable two-pass forward chain:ALL actual entries
 * prepare in original order,then ALL entries enable in original order. Never
 * interleave per-entry prepare+enable or deduplicate actual repeated cores.
 * Only source returned0 advances pass/entry;raw errors/unknown lower results
 * remain distinct. Actual count comes from the real successful native GMU
 * clock registration/probe (source nonnegative int domain),not guessed K80
 * geometry. Missing count/array is unavailable. Actual observed count0 keeps
 * source empty software0;it proves no clock,whole GMU startup or power/owner.
 *
 * Actual nullable entry (e.g.source-filtered clock) goes through genuine source
 * NULL core branches,not fabricated absent clock/provider. Distinct source
 * entries may reference same real core:actual shared count logic handles them.
 * Per-entry slots retain only actual bindings;fresh prepare/enable operations
 * perform real current count work on every source occurrence. No cached success
 * or attempt bits are reset/replayed. Native owner must
 * allocate/register/pin exact slots/order/count/core/ops and hold stable source
 * array/callback/clock/map/power/IRQ/fault lifetimes throughout both passes.
 * No allocator/registration/provider/clock-array values supplied by this code.
 *
 * Approved single-attempt retain variant stops on actual error/unavailable,
 * retaining all earlier/partial native parent/entry counts/votes/resources.
 * No Linux bulk error disable/unprepare or wrapper unprepare,reset/unvote/free/
 * retry. Progress counts record actual source entries returned0,not fabricated
 * prepared hardware/success peers/owner/stop permission or wire/log diagnostics.
 * Actual GMU/hub rate propagation/RDPM ordering/runtime-PM true/native root
 * contracts remain required;bulk helper0 is not device KGSL_STATE_AWARE or full
 * clocks/firmware/HFI/GPU qualification. No API/native/clock/getter/MMIO/IRQ/
 * callback/provider/tree/counter/model/fixture/device execution in build.
 */
class NativeCcfBulk final {
public:
    explicit NativeCcfBulk(const ActualCcfBulkFields &);
    NativeCcfBulk(const NativeCcfBulk &) = delete;
    NativeCcfBulk &operator=(const NativeCcfBulk &) = delete;
    CcfBulkResult prepareEnableActual();
    // Normal release of this object's successful acquisition. The owner pins
    // the same registered slots and their core bindings across both calls.
    CcfBulkReleaseResult disableUnprepareActual();
private:
    friend class GmuClockEnable;
    friend class ZornGen7Smmu::ControllerPower;
    // Only an entirely completed normal disable/unprepare can start another
    // normal source epoch. No failed or partially released actor is rearmed.
    bool beginNextAfterNormalRelease();
    bool normal_release_complete_=false;
    const ActualCcfBulkFields fields_;bool attempted_=false,release_attempted_=false;CcfBulkResult result_{};
    static bool cell(const volatile void *,size_t);static bool span(const void *,size_t,size_t,size_t);
    int32_t admittedCount() const;
    void returned(int32_t);
};
}
#endif
