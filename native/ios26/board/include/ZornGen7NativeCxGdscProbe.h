/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include "ZornGen7RegisterConfig.h"
#include <IOKit/IOLocks.h>
class ZornGen7DarwinBoardOwner;
namespace ZornGen7CxGdsc {
struct NativeProbeResult {
    bool attempted=false,configuration_store_returned=false;
    bool initial_logical_state_observed=false,retain_update_returned=false;
    bool initial_hw_control_observed=false,native_prefix_returned=false;
};
// The direct, source-qualified CX register-initialization prefix only.
// Reuses the board's actual retained GPUCC mapping and exclusive read/write,
// power/security/clock lifetime. A mapping, digest or held lock cannot grant
// those rights. No whole regulator registration, parent enable, power-on
// observation, SMMU ownership or successful CX startup is reported.
class NativeCxGdscProbe final {
    friend class ::ZornGen7DarwinBoardOwner;
    NativeCxGdscProbe(IORecursiveLock *,const ZornGen7RegisterConfig::Region &);
    NativeProbeResult initializeWithActualHeldGate(IORecursiveLock *);
    IORecursiveLock *const gate_;
    const ZornGen7RegisterConfig::Region controller_;
    bool attempted_=false,logical_enabled_=false,hw_control_mode_=false;
    NativeProbeResult result_{};
    bool controlOffset(size_t &) const;
    uint32_t readControl(size_t) const;
    void writeControl(size_t,uint32_t) const;
};
}
