/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_GMU_AUX_CLOCK_BRANCH_H
#define ZORN_GEN7_GMU_AUX_CLOCK_BRANCH_H
#include "ZornGen7GccGpuBranch.h"
namespace ZornGen7Clock {
// Distinct exact stock GMU consumers: GPUCC CXO uses branch2 with rate-derived
// halt polling; GCC DDRSS AXI uses enable-only branch2_aon with HALT_SKIP.
// Source register constants are metadata only. Actual maps/ownership and native
// CCF context are mandatory. No frequency, rail, parent or timeout is invented.
struct GmuAuxClockBranchData {uint32_t byte;uint64_t flags;bool prepare_vdd,enable_only,skip_halt;const char *name;};
const GmuAuxClockBranchData *gmuAuxClockBranchData(GccGpuBranchSource);
class GmuAuxClockBranch final {
    friend class NativeCcfEnable;friend class NativeCcfDisable;
    const ZornGen7RegisterConfig::Region controller_;const GccGpuBranchSource source_;
    const volatile uint64_t *const rate_;bool attempted_=false;GccBranchResult result_{};
    GccBranchResult run(bool enable);
public:
    GmuAuxClockBranch(const ZornGen7RegisterConfig::Region &,GccGpuBranchSource,const volatile uint64_t *);
};
}
#endif
