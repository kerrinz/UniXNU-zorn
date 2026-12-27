/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_ARC_CORE_DISABLE_H
#define ZORN_GEN7_ARC_CORE_DISABLE_H
#include "ZornGen7ArcCoreEnable.h"
namespace ZornGen7Rpmh {
class NativeVddRail;
struct ActualCoreDisableFields {
    const volatile bool *has_constraints,*constraint_always_on;
};
enum class CoreDisableAssessment : uint32_t {
    InputUnavailable,NeedsActualDisableGpio,NeedsActualCoupledBalance,
    NeedsActualSupplyDisable,NativeArcUnavailable,NativeNotifierUnavailable,
    NativeLastOffUnavailable,SourceReturned
};
struct CoreDisableResult {
    CoreDisableAssessment assessment;bool source_return_available;int32_t source_return;
    bool use_count_published,consumer_decremented,driver_called,source_ops_no_disable,last_off_recorded;
    ArcResult arc;NativeNotifierResult last_notification;
};
/* Exact ordinary regulator_disable normal path,not force-disable/error unwind
 * or permission to stop a GPU/master. Real registered native use/consumer
 * counts,constraints/OFF/ops/supply/coupling/GPIO/time cells and same dependency
 * lock/ARC/RSC/IRQ/fault/owner lifecycle are required,never fabricated peers.
 * Last-use PRE(0x400) STOP -> original EINVAL;actual ARC pseudo-enable0 request
 * uses this own persistent real sender;negative driver return produces original
 * ABORT(0x800) before raw return. Successful normal path emits DISABLE(0x80),
 * then source use-count/consumer-decrement/DRMS/coupling/supply order.
 *
 * Source no-OFF ARC ops has no disable;source always-on/constraints/status-mask
 * rules keep software effects distinct from physical voltage/clock readiness.
 * Count0 -> original EIO;consumer underflow after use-count update -> EINVAL
 * without fabricated rollback. Positive actual driver return retains original
 * post-notification/use-count and bypass of consumer/coupling/supply code.
 * GPIO true/coupled balance/supply recursion remain actual required branches,
 * not silently assumed absent or replaced with success callbacks/defaults.
 *
 * Actual off_on_delay stores genuine same-boot continuous native nanoseconds
 * after driver/no-op,using actual selected-kernel timebase;enable consumes SAME
 * native field/domain. Signed-ktime/unsigned-delay representations are checked,
 * no Linux/Darwin/raw pointer epoch transplant or invented boottime0. A failed
 * or unobservable time/notifier/lower step stops forward and retains actual
 * resources/counts/request,never automatic retry/power/reset/free/unwind.
 * One fresh persistent operation per normal source occurrence;no cached success
 * replay. Build executes no native/API/clock/getter/notifier/disable/MMIO/IRQ/
 * provider/consumer/rail/tree/model/device operation. Source stays unselected.
 */
class UncoupledArcCoreDisable final {
public:
    UncoupledArcCoreDisable(const ActualCoreVoltageFields &,const ActualCoreEnableFields &,const ActualCoreDisableFields &,
        NativeCoreConsumer *,const ActualArcFields &,ArcVoter *,NativeCommandCache &,NativeReservation &,NativeRegulatorNotifiers &);
    CoreDisableResult disableActual();
private:
    friend class NativeVddRail;
    friend class NativeOwnedArcEnable;
    CoreDisableResult disableActualLocked();
    const ActualCoreVoltageFields core_;const ActualCoreEnableFields enable_;const ActualCoreDisableFields disable_;
    NativeCoreConsumer *const consumer_;const ActualArcFields fields_;ArcVoter *const voter_;
    NativeCommandCache &cache_;NativeReservation &reservation_;NativeRegulatorNotifiers &notifiers_;ArcOperation driver_;
    bool attempted_=false;CoreDisableResult result_{};
    bool sameActualBindings(const ActualCoreVoltageFields &,const ActualCoreEnableFields &,NativeCoreConsumer *,const ActualArcFields &,ArcVoter *,NativeCommandCache &,NativeReservation &,NativeRegulatorNotifiers &) const;
    bool inputs() const;void returned(int32_t);bool notify(uint64_t);bool doDisable(int32_t &);
};
}
#endif
