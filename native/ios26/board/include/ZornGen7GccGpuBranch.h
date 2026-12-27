/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_GCC_GPU_BRANCH_H
#define ZORN_GEN7_GCC_GPU_BRANCH_H
#include "ZornGen7RegisterConfig.h"
namespace ZornGen7Clock {
enum class GccGpuBranchSource : uint32_t {
    Unknown,MiCodeD9e81e6Gpll0Main,MiCodeD9e81e6Gpll0Div,
    MiCodeD9e81e6GpuMemnoc,MiCodeD9e81e6GpuSnocDvm,MiCodeD9e81e6GpuAhb,MiCodeD9e81e6Hlos1SmmuVote,MiCodeD9e81e6GpuCxo,MiCodeD9e81e6DdrssGpuAxi
};
enum class GccBranchAssessment : uint32_t {InputUnavailable,IrqContextUnavailable,SourceEnableReturned,SourceDisableVoidReturned,ActualHaltNotCleared};
struct GccBranchResult {GccBranchAssessment assessment;bool source_return_available;int32_t source_return;bool source_void_returned,gate_update_returned,delay_returned;};
struct SmmuClockBranchData {
    uint32_t byte,hwcg_mask;
    uint64_t flags;
    uint8_t parent_count;
    bool voted;
};
const SmmuClockBranchData *smmuClockBranchData(GccGpuBranchSource);

/* clk_branch2_ops for the original GCC GPLL gates and four SMMU clock
 * descriptors. Each uses its actual controller mapping. The source selects
 * HWCG bypass, the 10 us delay or the rate-derived enable poll after RMW.
 * A voted enable with no defined timeout retains the gate write and stops
 * before polling. The native graph still has to supply the actual clock slots.
 *
 * Only concrete CCF enable/normal-disable friends invoke private masked-IRQ
 * entries under same genuine IRQ-save gate;source delay stays spin path. Own
 * fresh synchronous leaf per actual callback,never cached successful
 * enable/disable replay. Actual map/GCC rails/parent/VDD/source flags/normal
 * owner/IRQ/ref/fault/epoch lifetime still mandatory. Normal disable is source
 * lifecycle after real count release,not new error cleanup or GPU stop right.
 * One actual error/unknown retains resources;no reset/unvote/retry/free.
 * No native/API/clock/allocator/getter/MMIO/IRQ/provider/model/device execution
 * or registration/runtime/component selection is performed by build.
 */
class GccGpuBranch final {
public:
    GccGpuBranch(const ZornGen7RegisterConfig::Region &actual_gcc,GccGpuBranchSource);
private:
    friend class NativeCcfEnable;friend class NativeCcfDisable;friend class NativeCcfParentMigration;
    const ZornGen7RegisterConfig::Region gcc_;const GccGpuBranchSource source_;bool attempted_=false;GccBranchResult result_{};
    GccBranchResult enableUnderActualHeldGate();
    GccBranchResult enableUnderActualHeldGate(const volatile uint64_t *actual_core_rate);
    GccBranchResult disableUnderActualHeldGate();
    GccBranchResult run(bool enable,const volatile uint64_t *actual_core_rate);
};
}
#endif
