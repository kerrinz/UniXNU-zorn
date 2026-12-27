/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_OWNED_ARC_VOLTAGE_H
#define ZORN_GEN7_OWNED_ARC_VOLTAGE_H
#include "ZornGen7OwnedArcEnable.h"
namespace ZornGen7Rpmh {
enum class OwnedSupplyVoltageAssessment : uint32_t {
    InputUnavailable,NeedsActualDependencies,NativeVoltageUnavailable,
    ForwardErrorRetained,ForwardReturned
};
struct OwnedSupplyVoltageResult {
    OwnedSupplyVoltageAssessment assessment;bool source_return_available;int32_t source_return;
    uint32_t dependencies_locked;CoreVoltageResult last;
};
// The same persistent enable request owns the immutable actual core/consumer
// dependency snapshot. Voltage acquires/releases its actual locks, without
// invoking enable, charging an enable consumer, or consuming the enable attempt.
// The original leaf voltage source body runs under the complete dependency set.
// Real has_supply/min_dropout fields stay intact; no upstream request is
// invented for the exact ARC descriptor's zero dropout. Nonzero required
// upstream/coupled/multistep operations preserve the leaf's actual boundary.
// No target/getter/lock/clock/notifier/native/device operation is run by builds.
class NativeOwnedArcVoltage final {
private:
    friend class NativeOwnedSuppliedRegulatorProxy;
    friend class ::ZornGen7DarwinBoardOwner;
    NativeOwnedArcVoltage(NativeOwnedArcEnable &,NativeCommandCache &,NativeReservation &);
    OwnedSupplyVoltageResult setActualRange(int32_t,int32_t);
    NativeOwnedArcEnable &dependencies_;
    UncoupledArcCoreVoltage operation_;
    bool attempted_=false;OwnedSupplyVoltageResult result_{};
    NativeOwnedArcVoltage(const NativeOwnedArcVoltage &)=delete;
    NativeOwnedArcVoltage &operator=(const NativeOwnedArcVoltage &)=delete;
};
}
#endif
