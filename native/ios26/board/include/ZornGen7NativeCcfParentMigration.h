/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_NATIVE_CCF_PARENT_MIGRATION_H
#define ZORN_GEN7_NATIVE_CCF_PARENT_MIGRATION_H
#include "ZornGen7NativeCcfSetRate.h"
#include "ZornGen7NativeCcfPrepare.h"
#include "ZornGen7NativeCcfEnable.h"
#include "ZornGen7NativeCcfDisable.h"
#include "ZornGen7NativeCcfUnprepare.h"
namespace ZornGen7Clock {
struct ActualClockParentFramework {
    IORecursiveLock *prepare_gate;IOSimpleLock *enable_gate;
    NativeClockRateNode **orphan_head;
};
enum class ParentMigrationAssessment : uint32_t {
    InputUnavailable,LifecycleUnavailable,PrepareRetained,EnableRetained,
    DisableRetained,UnprepareRetained,TopologyUnavailable,BeforeReturned,AfterReturned
};
struct ParentMigrationResult {
    ParentMigrationAssessment assessment;bool before_returned,topology_changed,after_void_returned;
    bool lower_return_available;int32_t lower_return;
    CcfPrepareResult prepare;CcfEnableResult enable;CcfDisableResult disable;CcfUnprepareResult unprepare;
};
/* Concrete __clk_set_parent_before/after and clk_reparent source dependency.
 * The full setter alone may call these private halves while continuously
 * holding its actual recursive prepare gate. Before:actual flag bit12 parent
 * prepare-enable,prepared-core new-parent migration/core enable,then native
 * intrusive topology update under the SAME real IRQ-save enable gate. After:
 * actual prepared-core disable/old-parent disable-unprepare,then flag12 new
 * and old parent normal balancing. Source reads counts/flags at each original
 * decision,not fabricated reference charges or successful callback arguments.
 *
 * Topology changes actual native child incoming-link/backlink/sibling fields,
 * clears matching new_child,propagates actual orphan state,and publishes native
 * rate/round/lifecycle parent projections together under both real gates. All
 * projections must identify the same real counts/flags/rate/source operation
 * and parent before use. These are real registry borrows,not a detached clock
 * graph/provider/owner/lease or a Linux hlist layout cast. Root must materialize
 * registry cells/whole list membership/map/rail/IRQ/fault/ref lifetimes and
 * supply fresh concrete callback operations for each real zero/last-reference
 * occurrence. Controller stack traversal is actual source work,not a provider
 * fixture or reused cached successful result. No fake allocator/getter/root.
 *
 * Original helpers ignore some prepare/enable returns. Approved retain variant
 * stops on first real error/unavailable with lower result/partial references
 * retained;no forward topology/normal release after failure,no automatic
 * rollback/unprepare/reset/free/retry. Before completion is not hardware parent
 * switch/set-rate0;after source void completion is not stop/clock-off/lease
 * proof. Only the future real hardware-setter caller may run after following
 * an actually returned hardware operation. No supplied applied/success bool.
 * Notifier callbacks retain source no-top-level-clk-reentry contract. Native
 * PM(true),repeatable callback factory and whole K80 service/root remain open.
 * No runtime selection,native/API/IRQ/MMIO/clock/allocator/getter/callback/tree/
 * provider model/device execution in build. No new power/stop/owner policy.
 */
class NativeCcfParentMigration final {
public:
    explicit NativeCcfParentMigration(const ActualClockParentFramework &);
private:
    friend class NativeClockRegistry;
    friend class NativeCcfSetRate;
    friend class NativeClockCoreStateInit;
    const ActualClockParentFramework framework_;NativeClockRateNode *core_=nullptr,*parent_=nullptr,*old_parent_=nullptr;
    bool before_attempted_=false,after_attempted_=false;ParentMigrationResult result_{};
    static bool cell(const volatile void *,size_t);bool held(IORecursiveLock *) const;bool view(NativeClockRateNode *) const;
    bool prepareEnable(NativeClockRateNode *);bool enable(NativeClockRateNode *);
    bool disable(NativeClockRateNode *);bool disableUnprepare(NativeClockRateNode *);
    bool orphanStatus(NativeClockRateNode *,bool);bool reparent(NativeClockRateNode &,NativeClockRateNode *);
    ParentMigrationResult beforeWithActualHeldGate(IORecursiveLock *,NativeClockRateNode &,NativeClockRateNode *);
    ParentMigrationResult afterWithActualHeldGate(IORecursiveLock *);
};
}
#endif
