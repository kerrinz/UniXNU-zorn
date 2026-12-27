/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_ARC_CORE_VOLTAGE_H
#define ZORN_GEN7_ARC_CORE_VOLTAGE_H
#include "ZornGen7ArcAggregate.h"
#include "ZornGen7RegulatorNotifiers.h"
namespace ZornGen7Rpmh {
struct NativeCoreConsumer {NativeCoreConsumer *next;int32_t min_value,max_value;int32_t load_uA;uint32_t enable_count;};
struct ActualCoreVoltageFields {
    IOLock *dependent_lock;NativeCoreConsumer *const *consumers;
    const volatile uint32_t *valid_ops_mask;
    const volatile int32_t *constraint_min,*constraint_max,*offset,*max_step;
    const volatile uint32_t *n_coupled,*n_resolved;
    // Actual coupler && coupler->balance_voltage condition,NOT mere coupler presence.
    const volatile bool *has_custom_balancer,*has_supply;
    const volatile uint32_t *supply_valid_ops_mask,*min_dropout;
    const volatile uint32_t *constraint_ramp,*descriptor_ramp,*settling,*settling_up,*settling_down;
};
enum class CoreVoltageAssessment : uint32_t {
    InputUnavailable,NeedsActualCoupledVoltage,NeedsActualSupplyVoltage,NeedsActualStepSequence,
    NativeNotifierUnavailable,NativeArcUnavailable,SourceReturned
};
struct CoreVoltageResult {
    CoreVoltageAssessment assessment;bool source_return_available;int32_t source_return;
    bool consumer_range_changed,driver_called,settling_call_returned;
    ArcResult arc;NativeNotifierResult last_notification;
};
/* Actual regulator core PM_SUSPEND_ON ordinary uncoupled ARC path over actual
 * live native core consumer/constraint fields and private native notifier chain,
 * then THIS own persistent concrete ARC/RSC sync-or-async driver request.
 * Not a host voltage/descriptor/handle/provider model or successful core stub.
 * Root supplies real native dependency lock,all consumers/current constraints,
 * source-registered coupling/supply/timing fields and actual ARC resource data.
 * All list mutations/use share same dependency lock;root owns true lock graph,
 * callbacks/controller/rail/power/CommandDB/map/IRQ/current epochs and lifetimes.
 * No voltage/ramp/step/consumer/owner policy/default is chosen from missing input.
 *
 * Same-range source noop retained. Missing CHANGE_VOLTAGE bit first checks
 * actual source getter/list+offset range;otherwise original EPERM/constraint
 * clamp/error. Consumer requested range publishes before source balance;all
 * actual consumer ranges constrain selection. Unresolved coupling gives original
 * EPERM. Actual coupled/custom-coupler,upstream-dropout or necessary multi-step
 * sequence stays explicitly incomplete,no guessed absent flags/zero or callbacks.
 * This is NOT complete regulator core/supply/refcount/enable/VDD/clk_prepare.
 *
 * Exact ARC ops/getselector/list route and source descriptor vsel_step0/no time
 * callbacks come from actual rpmh_regulator_init_vreg zero allocation+ARC ops;
 * not arbitrary regulator descriptors. Range map iterates ALL actual levels,
 * chooses lowest value (first tie),not assumed ascending geometry. Offset and
 * signed C-int representability are checked without inventing source errno.
 * Actual signed getter result remains raw,including sign extension into original
 * unsigned-long notification fields;it is not a measured physical voltage.
 *
 * Native PRE(0x100) STOP maps original EINVAL before driver;actual driver error
 * triggers original ABORT(0x200) with raw old scalar bits. No supplied notifier
 * success/ACK;unknown return retains requests. Exact source settling precedence,
 * unit split and100us leeway use selected native delay APIs;void nonreturn has no
 * returned result. POST(0x40) follows delay;its returned notifier code is ignored
 * as source. Actual full source error restores only prior consumer CPU min/max,
 * not cache/request/hardware/map/rail/owner. Unavailable outcomes do not invent
 * rollback or source errno. Every object/native resource stays persistent.
 *
 * Native private typed notification avoids Linux scalar-as-pointer carrier;
 * no external ABI/wire/log change or cross-preEBS pointer. One normal sender
 * once,outside completion workloop/gate;no API/native/provider/notifier/driver/
 * allocator/wait/MMIO/model/device execution in build. Unselected source only.
 */
class UncoupledArcCoreVoltage final {
public:
    UncoupledArcCoreVoltage(const ActualCoreVoltageFields &,NativeCoreConsumer *actual_consumer,
        const ActualArcFields &,ArcVoter *,NativeCommandCache &,NativeReservation &,NativeRegulatorNotifiers &);
    CoreVoltageResult setActualRange(int32_t actual_min,int32_t actual_max);
    UncoupledArcCoreVoltage(const UncoupledArcCoreVoltage &)=delete;
    UncoupledArcCoreVoltage &operator=(const UncoupledArcCoreVoltage &)=delete;
private:
    friend class NativeOwnedArcVoltage;
    CoreVoltageResult setActualRangeLocked(int32_t,int32_t);
    const ActualCoreVoltageFields core_;NativeCoreConsumer *const consumer_;
    const ActualArcFields fields_;ArcVoter *const voter_;
    NativeRegulatorNotifiers &notifiers_;ArcOperation driver_;
    bool attempted_=false;CoreVoltageResult result_{};
    bool inputs(int32_t &levels) const;
    bool getSourceVoltage(int32_t levels,int32_t &value) const;
    bool sourceEnabled() const;
    void returnSource(int32_t);
    bool notify(uint64_t action,const NativePreVoltageData *,bool scalar,uint64_t bits);
    void setDriverRange(int32_t min_value,int32_t max_value,int32_t levels);
    void settle(uint32_t delay);
};
}
#endif
