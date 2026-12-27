/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_OWNED_ARC_CORE_H
#define ZORN_GEN7_OWNED_ARC_CORE_H
#include "ZornGen7OwnedArcSource.h"
#include "ZornGen7OwnedClockRails.h"
namespace ZornGen7Rpmh {
enum class OwnedCoreAssessment : uint32_t {
    InputUnavailable,NativeAllocationRetained,NeedsActualMachineVoltage,
    SourceErrorRetained,CoreFieldsPrepared,NeedsActualSupply,NeedsActualMachineSupplyEnable,NeedsActualParentBinding
};
struct OwnedCoreResult {
    OwnedCoreAssessment assessment;bool source_error_available;int32_t source_error;
    bool source_voltage_read;int32_t source_voltage;
    bool source_no_enable_einval_ignored;
};
struct OwnedArcCoresResult {
    OwnedCoreResult last;ZornGen7Clock::ClockRegulatorResult registration;
    uint32_t cores_prepared,native_records_registered;
};
struct OwnedUpstreamPrefixesResult {
    OwnedArcSourceResult source;OwnedCoreResult gfx_core;
    uint32_t source_groups_prepared,gfx_records_registered;
    bool mmcx_core_requires_actual_supply;
};
struct OwnedSiblingResult {
    OwnedCoreAssessment assessment;OwnedArcSourceResult source;OwnedCoreResult core;
    uint32_t siblings_registered,group,voter;
};
// Owns actual fresh native core consumer/count/constraint/coupling/notifier
// fields for these three source first voters. Exact of/RPMh source metadata
// is admitted before construction. This is a built-in CPU field composition,
// not Linux regulator_register/device_add, PM link or hardware readiness.
class NativeOwnedArcCore final {
private:
    friend class ::ZornGen7DarwinBoardOwner;
    friend class NativeOwnedArcEnable;
    friend class NativeOwnedArcVoltage;
    NativeOwnedArcCore(NativeOwnedArcSource &,IOLock *,IORWLock *);
    NativeOwnedArcCore(NativeOwnedArcSource &,IOLock *,IORWLock *,size_t actual_source_voter);
    OwnedCoreResult prepareFirstActualCore(IORecursiveLock *actual_held_startup);
    OwnedCoreResult prepareActualCore(IORecursiveLock *actual_held_startup);
    OwnedCoreResult completeActualSupplyMachineConstraints(IORecursiveLock *,const class NativeOwnedArcEnable &);
    NativeOwnedArcSource &arc_;IOLock *const dependent_;IORWLock *const notifier_lock_;
    NativeCoreConsumer *consumers_=nullptr;NativeNotifierNode *notifications_=nullptr;
    uint32_t valid_ops_=0,n_coupled_=0,n_resolved_=0,use_count_=0,open_count_=0;
    int32_t min_=0,max_=0,offset_=0,max_step_=0;
    bool custom_balancer_=false,has_supply_=false,has_gpio_=false,gpio_state_=false;
    bool exclusive_=false,has_constraints_=false,always_on_=false,attempted_=false;
    uint32_t supply_ops_=0,min_dropout_=0,ramp_=0,descriptor_ramp_=0;
    uint32_t settling_=0,settling_up_=0,settling_down_=0,enable_time_=0,descriptor_enable_time_=0,off_on_delay_=0,poll_=0;
    uint64_t last_off_=0;NativeOwnedArcCore *coupled_[1]{};
    ActualCoreVoltageFields voltage_;ActualCoreEnableFields enable_;ActualCoreDisableFields disable_;
    NativeRegulatorNotifiers notifiers_;ZornGen7Clock::ActualClockSupplierFields supplier_;
    OwnedCoreResult result_{};
    const size_t voter_;
    // Real resolved supply and its own normal consumer on the upstream core.
    // A future genuine resolver alone may publish these before CoreFieldsPrepared.
    // Fresh NULL is not an absence observation for metadata with an upstream.
    NativeOwnedArcCore *supply_=nullptr;
    NativeCoreConsumer supply_consumer_{};
    const char *supply_name_=nullptr;
    NativeOwnedArcCore(const NativeOwnedArcCore &)=delete;
    NativeOwnedArcCore &operator=(const NativeOwnedArcCore &)=delete;
};
}
#endif
