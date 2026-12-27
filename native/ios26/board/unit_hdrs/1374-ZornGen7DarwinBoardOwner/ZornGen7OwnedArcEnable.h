/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_OWNED_ARC_ENABLE_H
#define ZORN_GEN7_OWNED_ARC_ENABLE_H
#include "ZornGen7OwnedArcCore.h"
namespace ZornGen7Rpmh {
enum class OwnedSupplyEnableAssessment : uint32_t {
    InputUnavailable,NativeAllocationRetained,NeedsActualSupply,
    NeedsActualCoupling,NativeEnableUnavailable,ForwardErrorRetained,ForwardReturned
};
struct OwnedSupplyEnableResult {
    OwnedSupplyEnableAssessment assessment;
    bool source_return_available;int32_t source_return;
    uint32_t dependencies_locked,enable_calls_returned;
    CoreEnableResult last;
};
struct OwnedSupplyDisableResult {
    bool source_return_available;
    int32_t source_return;
    uint32_t calls_returned;
    CoreDisableResult last;
};
struct OwnedSuppliedCoreResult {
    OwnedCoreResult core;OwnedSupplyEnableResult upstream_enable;
    bool supply_consumer_acquired,core_registered,proxy_still_required;
};
// Concrete native ARC dependency enable forward operation. The owned core's
// private supply pointer and embedded upstream consumer are genuine live
// registration fields, never caller-provided status/ACK or topology fixtures.
// It locks the complete immutable chain before inspecting use-counts; a child
// first-use recursively enables its actual upstream consumer before charging
// itself. Existing unsupplied entry retains its original missing-supply guard.
//
// Native locks use one address order for the actual CPU lock objects, avoiding
// a Linux ww_mutex ABI. This order is not hardware geometry/address metadata.
// All topology publication occurs before CoreFieldsPrepared and cannot change
// afterwards. Other owned leaf actors take one core then its aggregate lock;
// they never acquire another dependency lock or mutate supply topology.
// Notifier callbacks must obey the existing leaf actor non-reentry contract.
//
// The approved cold-start variant stops/retains on any raw error or unknown
// result. Linux err_disable_supply would issue a disable: no such unwind,
// retry, reset or successful cleanup is asserted by this source candidate.
// Parent driver-bound/lifetime and actual supply acquisition are separate
// prerequisites; this operation cannot manufacture or publish either.
class NativeOwnedArcEnable final {
private:
    friend class ::ZornGen7DarwinBoardOwner;
    friend class NativeOwnedArcCore;
    friend class NativeOwnedArcVoltage;
    friend class NativeOwnedSuppliedRegulatorProxy;
    NativeOwnedArcEnable(NativeOwnedArcCore &,NativeCoreConsumer &,
        NativeCommandCache &,NativeReservation &,IORecursiveLock *);
    bool prepareActualHeldStartup();
    OwnedSupplyEnableResult enableActual();
    OwnedSupplyDisableResult disableActual(UncoupledArcCoreDisable *const *operations, size_t count);
    // Exact retained source family has13 distinct voter/core nodes. This is a
    // CPU composition extent, never a K80 resource or mapping limit.
    static constexpr size_t capacity=13;
    struct Frame {
        NativeOwnedArcCore &core;NativeCoreConsumer &consumer;
        UncoupledArcCoreEnable operation;
        Frame(NativeOwnedArcCore &,NativeCoreConsumer &,NativeCommandCache &,NativeReservation &);
        static void *operator new(size_t,void *p) noexcept {return p;}
    };
    struct Slot {alignas(Frame) unsigned char bytes[sizeof(Frame)];};
    NativeOwnedArcCore &root_;NativeCoreConsumer &consumer_;
    NativeCommandCache &cache_;NativeReservation &reservation_;
    IORecursiveLock *const startup_;
    Slot slots_[capacity]{};Frame *frames_[capacity]{};
    IOLock *locks_[capacity]{};size_t count_=0;
    bool prepared_=false,attempted_=false;OwnedSupplyEnableResult result_{};
    bool enableAt(size_t);
    bool lockActualDependencies();
    void unlockActualDependencies();
    OwnedSupplyEnableAssessment dependency_assessment_=OwnedSupplyEnableAssessment::InputUnavailable;
    bool dependency_locks_held_=false;
    NativeOwnedArcEnable(const NativeOwnedArcEnable &)=delete;
    NativeOwnedArcEnable &operator=(const NativeOwnedArcEnable &)=delete;
};
}
#endif
