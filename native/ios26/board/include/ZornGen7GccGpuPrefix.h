/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include "ZornGen7PhysicalClockBindings.h"
namespace ZornGen7Clock {
enum class GccGpuPrefixAssessment : uint32_t { Unavailable,AllocationRetained,GateUpdateRetained,
    ClassUnavailable,ForwardErrorRetained,NativeClosurePrefixReturned };
struct GccGpuPrefixResult {
    GccGpuPrefixAssessment assessment=GccGpuPrefixAssessment::Unavailable;
    bool cfg_update_returned=false;
    ZornGen7Rpmh::VddClassResult classes[3]{};
    uint32_t classes_returned=0;
    bool forward_return_available=false;int32_t forward_return=0;
    bool native_closure_prefix_returned=false;
};
// Private Darwin GPU-clock closure. This reuses the exact source GPU CFG
// always-on bit and all three source class proxy votes. Other GCC peripherals
// and their DFS/provider/reset initialization are outside this private graph;
// no whole gcc_pineapple_probe completion or peripheral provider is reported.
// Actual retained GCC read/write/power/clock authority is independently held
// by the resource owner. Neither the selected register nor the class objects
// supply that authority. A failed/unknown result retains all previous state.
class NativeGccGpuPrefix final {
    friend class ::ZornGen7DarwinBoardOwner;
    NativeGccGpuPrefix(IORecursiveLock *,NativeGmuPhysicalClockBindings &,
        NativeGmuPhysicalClockBindings::Class &,NativeGmuPhysicalClockBindings::Class &);
    GccGpuPrefixResult initializeWithActualHeldGate(IORecursiveLock *);
    IORecursiveLock *const gate_;const ZornGen7RegisterConfig::Region controller_;
    NativeGmuPhysicalClockBindings::Class *const classes_[3];
    bool attempted_=false;GccGpuPrefixResult result_{};
};
}
