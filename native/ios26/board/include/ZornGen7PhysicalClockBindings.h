/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_PHYSICAL_CLOCK_BINDINGS_H
#define ZORN_GEN7_PHYSICAL_CLOCK_BINDINGS_H
#include "ZornGen7StockClockGraph.h"
#include "ZornGen7HubReadOnlyDivider.h"
class ZornGen7DarwinBoardOwner;
namespace ZornGen7Clock {
struct ActualGmuPhysicalClockInputs {
    NativeClockHardware &registered_xo_board;
    NativeClockRegistrationName device_names[3];
    ActualGmuClockControllerMetadata controllers[3];
    ZornGen7RegisterConfig::Region gcc,gpucc;
    const volatile bool *gpucc_regmap_device_pm;
    IOLock &global_vdd_gate;
    ZornGen7Rpmh::NativeVddRail &gcc_cx,&gpu_cx,&gpu_mx,&gpu_mxc;
    ZornGen7Rpmh::ActualXoCommandDbSnapshot command_db;
    ZornGen7Rpmh::NativeCommandCache &rpmh_cache;
    ZornGen7Rpmh::NativeReservation &rpmh_reservation;
    // Actual reader/storage lifetime is retained by the caller input owner.
    ZornGen7Rpmh::NativeCommandDbResourceReader *command_db_reader=nullptr;
};
enum class PhysicalClockBindingAssessment : uint32_t {InputUnavailable,NativeAllocationRetained,FieldsConstructed};
struct PhysicalClockBindingResult {
    PhysicalClockBindingAssessment assessment;uint32_t source_clock_fields,source_classes;
    bool controller_initialization_performed;
};
// Actual private CPU objects, not returned provider/clock/voltage successes.
// The board pins source fields, maps and real rails before construction. This
// step does not configure a controller, register cores or publish a GMU list;
// those real source prerequisites must precede later graph consumption.
class NativeGmuPhysicalClockBindings final {
    friend class ::ZornGen7DarwinBoardOwner;friend class NativeGpuccClockProbe;friend class NativeGpuccProxyVote;friend class NativeGccGpuPrefix;
    struct Class {
        const int32_t levels,regulators;int32_t current;int32_t votes[10]{};
        ZornGen7Rpmh::NativeVddRail *rails[1];
        ZornGen7Rpmh::ActualVddClassFields fields;
        ZornGen7Rpmh::NativeVddClassVote vote;
        Class(IOLock *,ZornGen7Rpmh::NativeVddRail &);
    };
    struct Clock {
        uint8_t pll_flags=0;uint32_t vote_register=0,vote_mask=0;bool inverted=false;
        const NativePll1Configuration *prepare_config=nullptr;
        uint64_t minimum=0;const NativePllVcoRange *vco=nullptr;size_t num_vco=0;
        // Source static RCG cache initialization; no frequency read or policy.
        uint64_t current_frequency=0,configured_frequency=0;
        const uint64_t *rate_max=nullptr;int32_t num_rate_max=0,vdd_level=0,num_classes=0;
        ZornGen7Rpmh::NativeVddClassVote *classes[2]{},*primary=nullptr;
        ZornGen7Rpmh::ActualClockVddFields vdd{};
        ZornGen7Rpmh::ActualClockVddRateFields rate_hooks{};
        ActualPllAtomicBinding pll{};ActualPllPrepareBinding pll_prepare{};
        ActualRcgAtomicBinding rcg{};ActualBranchAtomicBinding branch{};ActualGccAtomicBinding gcc{};
        ActualPll1RateFields pll_rate{};ActualRcgFields rcg_rate{};
        ActualNativeClockProviderFields fields{};
    };
    NativeGmuPhysicalClockBindings(const ActualGmuPhysicalClockInputs &,IORecursiveLock *actual_prepare_gate);
    bool bindAoClass(ZornGen7Rpmh::NativeVddClassVote &);
    IORecursiveLock *const prepare_gate_;bool ao_class_bound_=false;
    Class classes_[4];Clock clocks_[25]{};HubReadOnlyDivider hub_divider_;
    const NativePll1Configuration probe_configs_[2];
    ActualStockGmuClockGraphFields graph_fields_;
};
}
#endif
