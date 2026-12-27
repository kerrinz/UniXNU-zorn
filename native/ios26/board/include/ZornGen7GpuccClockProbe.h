/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_GPUCC_CLOCK_PROBE_H
#define ZORN_GEN7_GPUCC_CLOCK_PROBE_H
#include "ZornGen7PhysicalClockBindings.h"
namespace ZornGen7Clock {
enum class GpuccProbeAssessment : uint32_t {InputUnavailable,NativeAllocationRetained,ConfigurationRetained,GateUpdateRetained,LimiterStoreRetained,NativePrefixReturned};
struct GpuccPllConfigurationStep {
    bool called,native_sequence_returned,source_return_available;int32_t source_return;
};
struct GpuccProbeResult {
    GpuccProbeAssessment assessment;GpuccPllConfigurationStep pll[2];
    bool cxo_aon_update_returned,demet_update_returned,limiter_store_returned,native_prefix_returned;
};
// Exact Pineapple GPUCC pre-registration sequence under the SAME owner and
// prepare gate. Actual Native register operations may return without a Linux
// regmap status. Such completion is kept separately; source already-on raw1
// is preserved. No Linux probe wrapper0 or hardware clock guarantee is formed.
// Full GCC/GPUCC provider probes, actual controller ownership/power/security/
// IRQ and later registration/sync-state lifetimes remain separate prerequisites.
class NativeGpuccClockProbe final {
    friend class ::ZornGen7DarwinBoardOwner;
    NativeGpuccClockProbe(IORecursiveLock *,NativeGmuPhysicalClockBindings &);
    IORecursiveLock *const gate_;NativeGmuPhysicalClockBindings &bindings_;
    const ZornGen7RegisterConfig::Region controller_;
    bool attempted_=false;GpuccProbeResult result_{};
    GpuccProbeResult initializeWithActualHeldGate(IORecursiveLock *);
    bool configure(unsigned);bool fits(uint32_t) const;
    uint32_t read(uint32_t) const;void write(uint32_t,uint32_t);bool update(uint32_t);
};
}
#endif
