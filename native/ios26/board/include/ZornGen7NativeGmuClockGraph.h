/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_NATIVE_GMU_CLOCK_GRAPH_H
#define ZORN_GEN7_NATIVE_GMU_CLOCK_GRAPH_H
#include "ZornGen7NativeClockRoot.h"
namespace ZornGen7Clock {
// Private source-clock order: numeric provider index within RPMh, GCC, GPUCC.
// Count is this concrete owned source graph, never provider size or hardware capacity.
enum class GmuSourceClock : uint32_t {
    BiTcxo,BiTcxoAo,XoPad,XoPadAo,GccDdrssAxi,GccPll0,GccPll0Even,
    GccGpllMain,GccGpllDiv,GccMemnoc,GccSnoc,GpuAhb,GpuCxGmu,GpuCxo,
    GpuGmuRcg,GpuHlos1,GpuHubAon,GpuHubRcg,GpuHubInt,GpuHubDiv,GpuPll0,GpuPll1,GccCpussUbwcp,GccPll0Ao,GccPll0EvenAo,GccPll1Ao,GccPll3Ao,GccPll4Ao,GccPll6Ao,Count
};
struct ActualGmuClockControllerMetadata {
    const volatile bool *runtime_pm_enabled,*provider_has_sync_state;
};
// Private OS metadata layout, not clock geometry, a Linux ABI, or a hardware
// permission. Existing source-only constructors retain their exact paths.
enum class ClockControllerNodeLayout : uint32_t { LinuxSource, ZornNative26 };
struct ActualNativeGmuClockGraphInputs {
    NativeClockHardware &registered_xo_board; // Already registered to THIS Root, not an injected fixed rate.
    NativeClockFirmwareConsumer rpmh,gcc,gpucc; // Actual immutable nodes, dev_names and property observations.
    ActualGmuClockControllerMetadata controllers[3]; // Same order: RPMh, GCC, GPUCC.
    // The 25 actual non-RPMh providers in GmuSourceClock order starting at GccDdrssAxi.
    // Their maps/config/VDD/IRQ/rate fields and every referenced object remain owner-held.
    const ActualNativeClockProviderFields *physical[25];
    ZornGen7Rpmh::ActualXoCommandDbSnapshot command_db;
    ZornGen7Rpmh::NativeCommandCache &rpmh_cache;
    ZornGen7Rpmh::NativeReservation &rpmh_reservation;
    ClockControllerNodeLayout node_layout=ClockControllerNodeLayout::LinuxSource;
    // Actual reader/storage lifetime is retained by the caller input owner.
    ZornGen7Rpmh::NativeCommandDbResourceReader *command_db_reader=nullptr;
};
enum class GmuClockGraphAssessment : uint32_t {
    InputUnavailable,NativeAllocationRetained,CommandDbRetained,NamespaceRetained,
    CoreRetained,ParentRetained,GraphRegistered
};
struct GmuClockGraphResult {
    GmuClockGraphAssessment assessment;
    uint32_t hardware_constructed,namespace_records,cores_registered;
    ZornGen7Rpmh::XoClockBindingResult command_db;
    ClockNamespaceAssessment namespace_record;
    ClockCoreFactoryResult core;
    bool cpu_graph_complete;
};
// This candidate constructs genuine native hardware/init/parent/ops objects,
// owns the shared XO mutex/pair, binds actual CommandDB bytes, and calls THIS
// Root's concrete registration in original per-controller index order. Omitted
// provider slots remain unobserved. This is not a complete Linux probe, service
// publication, live hardware owner, root fixed-frequency choice or GPU success.
// Physical input storage and its dependent owners stay pinned before callbacks;
// no automatic release/retry/reset after any partial native operation.
}
#endif
