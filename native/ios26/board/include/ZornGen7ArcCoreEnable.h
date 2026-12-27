/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_ARC_CORE_ENABLE_H
#define ZORN_GEN7_ARC_CORE_ENABLE_H
#include "ZornGen7ArcCoreVoltage.h"
namespace ZornGen7Rpmh {
struct ActualCoreEnableFields {
    volatile uint32_t *use_count;
    const volatile bool *has_enable_gpio,*enable_gpio_state;
    const volatile uint32_t *constraint_enable_time,*descriptor_enable_time,*off_on_delay,*poll_enabled_time;
    volatile uint64_t *last_off_nanoseconds; // Actual same-boot native continuous ns,not Linux epoch/address.
};
enum class CoreEnableAssessment : uint32_t {
    InputUnavailable,NeedsActualSupplyEnable,NeedsActualCoupledBalance,NeedsActualEnableGpio,
    NeedsActualOffOnClock,NativeArcUnavailable,NativeNotifierUnavailable,SourceReturned
};
struct CoreEnableResult {
    CoreEnableAssessment assessment;bool source_return_available;int32_t source_return;
    bool consumer_charged,use_count_published,driver_called,source_ops_always_on,delay_returned;
    bool source_enable_time_available;int32_t source_enable_time;
    ArcResult arc;NativeNotifierResult notification;
};
/* Real descriptor-specific ordinary ARC regulator_enable source forward path,
 * with actual native consumer/use counts,not an enable/owner/rail success stub.
 * Actual uint32 counts preserve source unsigned arithmetic;they confer no HW
 * rights/lease or proof of power. Actual core/ARC bindings/locks/current epoch
 * and all supply/coupling/GPIO/timing cells must be owned and source registered.
 * Exact ARC ops have no get_optimum_mode/set_load:DRMS load transition takes
 * original early0,not a fake provider/mode. Actual auxlevel[0]!=OFF removes
 * is_enabled/enable ops;source core software always-on assumption is recorded
 * separately and never presented as measured voltage/IRQ/physical readiness.
 *
 * Supply first-use and coupled balance remain explicit actual boundaries.
 * Original consumer charge precedes status/getter;CHANGE_STATUS is enforced.
 * Actual ARC enable request uses private persistent RSC request,then original
 * source enable-time/delay/poll source software is_enabled and ENABLE notifier,
 * then use-count publication. No get_status callback invented for ARC ops.
 * Actual off_on_delay uses real continuous native time plus shared same-boot
 * last_off;missing field/unrepresentable duration stays unavailable,never0. GPIO control likewise is not replaced by ARC.
 * Source actual errors undo only original consumerCPU enable count (ARC DRMS
 * no-op);unknown native outcome keeps charge/resources. No automatic supply/
 * power/clock disable/reset/unvote/free/rollback/retry. One normal sender once,
 * outside IRQ/workloop gate;all real resources remain pinned after any issue.
 * No API/native/getter/clock/notifier/MMIO/provider/model/device execution.
 */
class UncoupledArcCoreEnable final {
public:
    UncoupledArcCoreEnable(const ActualCoreVoltageFields &,const ActualCoreEnableFields &,NativeCoreConsumer *,
        const ActualArcFields &,ArcVoter *,NativeCommandCache &,NativeReservation &,NativeRegulatorNotifiers &);
    CoreEnableResult enableActual();
private:
    friend class NativeOwnedArcEnable;
    // Only the owned dependency-graph actor may call this with ALL actual
    // core locks held, after the genuine upstream enable returned0.
    CoreEnableResult enableActualLockedAfterSupply();
    const ActualCoreVoltageFields core_;const ActualCoreEnableFields enable_;NativeCoreConsumer *const consumer_;
    const ActualArcFields fields_;ArcVoter *const voter_;NativeRegulatorNotifiers &notifiers_;ArcOperation driver_;
    bool attempted_=false;CoreEnableResult result_{};
    bool inputs() const;int32_t sourceIsEnabled();void doEnable();void delay(uint32_t);void returned(int32_t);
};
}
#endif
