/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_OWNED_CLOCK_RAILS_H
#define ZORN_GEN7_OWNED_CLOCK_RAILS_H
#include "ZornGen7PhysicalClockBindings.h"
namespace ZornGen7Clock {
struct ActualClockSupplierFields {
    ZornGen7Rpmh::ActualCoreVoltageFields voltage;
    ZornGen7Rpmh::ActualCoreEnableFields enable;
    ZornGen7Rpmh::ActualArcFields arc;
    ZornGen7Rpmh::ArcVoter &voter;
    ZornGen7Rpmh::NativeRegulatorNotifiers &notifiers;
    const ZornGen7Rpmh::ActualCoreDisableFields *normal_disable;
};
struct ActualClockRailResources {
    NativeClockHardware &registered_xo_board;
    NativeClockRegistrationName device_names[3];ActualGmuClockControllerMetadata controllers[3];
    ZornGen7RegisterConfig::Region gcc,gpucc;const volatile bool *gpucc_regmap_device_pm;
    IOLock &global_vdd_gate;
    ZornGen7Rpmh::ActualXoCommandDbSnapshot command_db;
    ZornGen7Rpmh::NativeCommandCache &rpmh_cache;ZornGen7Rpmh::NativeReservation &rpmh_reservation;
    // Independently established immutable source identity; not installed-DT attestation.
    const uint8_t (&source_digest)[32];
    // Three canonical native suppliers: CX, MX, MXC. Both CX clock clients
    // consume the SAME supplier/core/ARC/voter/notifier fields by construction.
    const ActualClockSupplierFields (&suppliers)[3];
    ZornGen7Rpmh::NativeCommandDbResourceReader *command_db_reader=nullptr;
};
struct ActualOwnedClockRailInputs : ActualClockRailResources {
    // Actual existing consumers; this remains the externally registered route.
    ZornGen7Rpmh::NativeCoreConsumer *consumers[4];
};
// Real live native core fields, not supplied lookup/module-get outcomes.
struct ActualClockRegulatorRegistration {
    const NativeClockFirmwareNode &node;IOService &device;
    const ActualClockSupplierFields &fields;
    ZornGen7Rpmh::NativeCoreConsumer **consumer_head;
    volatile uint32_t *open_count;const volatile bool *exclusive;
    OSObject &fields_lifetime;
};
enum class ClockRegulatorAssessment : uint32_t {
    InputUnavailable,NativeAllocationRetained,Registered,NeedsActualSupply,
    SourceGetErrorRetained,NativeConsumerAcquired
};
struct ClockRegulatorResult {
    ClockRegulatorAssessment assessment;bool source_error_available;int32_t source_error;
    uint32_t consumers_acquired;
};
enum class OwnedClockRailAssessment : uint32_t {InputUnavailable,NativeAllocationRetained,FieldsConstructed};
struct OwnedClockRailResult {
    OwnedClockRailAssessment assessment;uint32_t rails_constructed;PhysicalClockBindingResult fields;
};
struct RegisteredClockRailResult {OwnedClockRailResult rails;ClockRegulatorResult acquisition;};
// This route constructs real persistent NativeVddRail objects before the clock
// binding storage, on the same actual cache/reservation/global lock and owner.
// It does not perform a regulator get, native setter/getter, allocation of a
// consumer/voter, voltage request or hardware qualification. Core registry
// membership, constraint/coupling/supply and physical owner admission remain
// mandatory for actual lower operations; source fields confer no such rights.
}
#endif
