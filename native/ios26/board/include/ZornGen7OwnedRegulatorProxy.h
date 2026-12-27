/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_OWNED_REGULATOR_PROXY_H
#define ZORN_GEN7_OWNED_REGULATOR_PROXY_H
#include "ZornGen7OwnedClockRails.h"
#include "ZornGen7OwnedArcVoltage.h"
namespace ZornGen7Rpmh {
enum class OwnedProxyAssessment : uint32_t {
    InputUnavailable,NativeAllocationRetained,NativeVoltageUnavailable,
    NativeEnableUnavailable,ForwardErrorRetained,SourceProxyForwardReturned
};
struct OwnedProxyResult {
    OwnedProxyAssessment assessment;bool source_return_available;int32_t source_return;
    CoreVoltageResult voltage;CoreEnableResult enable;
};
struct OwnedProxyBatchResult {OwnedProxyResult last;uint32_t consumers_acquired,proxies_registered;};
// One real persistent native proxy-consumer call frame. The board publishes it
// before any actual request; concrete owned core/ARC/RSC operations remain in
// this storage through late IRQ/error. Actual IRQ provider/power/map/epoch is
// mandatory and never derived from source data or a returned count.
//
// Success mirrors voltage then enable then source proxy-list publication.
// On raw error or unknown native result the approved single-attempt variant
// retains resources and stops forward, without Linux unload/unvote/free cleanup.
// Original rpmh_init_vreg logs/ignores proxy errors; THIS prefix returns the
// actual proxy result and does not claim an equivalent full RPMh caller0.
// No devres/unregister/sync_state policy, new logging, ABI or hardware right.
class NativeOwnedRegulatorProxy final {
private:
    friend class ::ZornGen7DarwinBoardOwner;
    NativeOwnedRegulatorProxy(const ZornGen7Clock::ActualClockSupplierFields &,NativeCoreConsumer &,
        NativeCommandCache &,NativeReservation &,IORecursiveLock *,IOLock *,int32_t,int32_t,bool);
    OwnedProxyResult applyActualHeldProxyGate(IOLock *actual_held_proxy_gate);
    IORecursiveLock *const startup_;IOLock *const proxy_gate_;const int32_t min_,max_;const bool enable_requested_;
    UncoupledArcCoreVoltage voltage_;UncoupledArcCoreEnable enable_;
    bool attempted_=false;OwnedProxyResult result_{};
    NativeOwnedRegulatorProxy(const NativeOwnedRegulatorProxy &)=delete;
    NativeOwnedRegulatorProxy &operator=(const NativeOwnedRegulatorProxy &)=delete;
};
struct OwnedSuppliedProxyResult {
    OwnedProxyResult proxy;OwnedSupplyVoltageResult voltage;OwnedSupplyEnableResult enable;
    bool consumer_acquired,proxy_list_published;
};
// Supplied MMCX forward frame: one actual persistent dependency snapshot is
// shared by voltage and enable. Each call locks/unlocks the full chain; the
// source proxy-list lock spans both calls. Raw failure/unknown retains all.
// No original Linux unload/unvote/free cleanup or nonfatal full-probe0 claim.
class NativeOwnedSuppliedRegulatorProxy final {
private:
    friend class ::ZornGen7DarwinBoardOwner;
    NativeOwnedSuppliedRegulatorProxy(NativeOwnedArcCore &,NativeCoreConsumer &,
        NativeCommandCache &,NativeReservation &,IORecursiveLock *,IOLock *,int32_t,int32_t,bool);
    bool prepareActualHeldStartup();
    OwnedSuppliedProxyResult applyActualHeldProxyGate(IOLock *);
    IORecursiveLock *const startup_;IOLock *const proxy_gate_;const int32_t min_,max_;const bool enable_requested_;
    NativeOwnedArcEnable enable_;NativeOwnedArcVoltage voltage_;
    bool prepared_=false,attempted_=false;OwnedSuppliedProxyResult result_{};
    NativeOwnedSuppliedRegulatorProxy(const NativeOwnedSuppliedRegulatorProxy &)=delete;
    NativeOwnedSuppliedRegulatorProxy &operator=(const NativeOwnedSuppliedRegulatorProxy &)=delete;
};

}
#endif
