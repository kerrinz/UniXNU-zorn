/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_GMU_RCG2_ENABLE_H
#define ZORN_GEN7_GMU_RCG2_ENABLE_H
#include "ZornGen7GmuRcg2.h"
namespace ZornGen7Clock {
/* Hub extension:actual registered PineappleHub source uses its own0x93ec CMD,
 * two CEIL rows and four source-parent rows from Rcg2Source;GMU retains its
 * original0x9318/three/five description. Shared source algorithms/parking row
 * do not alias the register windows,select K80 rates or provide GCC parents.
 */
struct ActualRcgEnableFields {
    const volatile uint64_t *actual_current_frequency;
    volatile uint64_t *actual_configured_frequency;
};
enum class RcgEnableAssessment : uint32_t {
    InputUnavailable,IrqContextUnavailable,ActualForceRootNotObserved,
    ActualConfigurationNotUpdated,SourceForwardEnableReturned
};
struct RcgEnableResult {
    RcgEnableAssessment assessment;bool source_return_available;int32_t source_return;
    bool force_update_returned,actual_root_on_observed,configured_store_returned,force_clear_returned;
    bool actual_command_available;uint32_t actual_command;
};
/* Actual d9e81e6 gpu_cc_gmu_clk_src clk_rcg2_enable path with safe-config=true,
 * HW_CLK_CTRL_MODE,HID5/MND0 and no permanent FORCE_ENABLE_RCG flag. Source
 * table rows/parent map are supported source data,never chosen K80 rate/route.
 * Parent prepared/enabled,current actual CCF rate/RCG state,same-epoch GPUCC
 * power/map/voltage/owner/exclusion are mandatory real root obligations. No
 * supplied parent-success/prepared flag,getter return/provider/owner instance.
 * Standalone run retains its normal-context admission. Private native CCF
 * atomic entry now uses the actual IRQ-save lock and source-verified spinning
 * delay implementation;native registration/lifetime/hold-time still required.
 *
 * Real current-frequency CEIL lookup/CXO row,temporary CMD ROOT_EN RMW then
 * actual ROOT_OFF poll(up to500,1us after each miss),actual CFG preserve-mask
 * write,configured-frequency publication,UPDATE poll and normal force clear.
 * Source current frequency is NOT overwritten by enabling. MND0 accesses no
 * M/N/D registers. Source UPDATE timeout keeps raw -EBUSY;no fake errno for
 * void native IO/nonreturn or for ignored source force-helper observations.
 *
 * APPROVED single-attempt stop-forward/retain variant:source force helper may
 * log exhaustion and return0 which its caller ignores;actual ROOT_OFF still
 * set is unavailable here,not successful outer enable. Original Linux clears
 * temporary force even after configuration error. This unselected retention
 * variant stops on actual configuration error/unavailable and leaves force/
 * partial configuration/resources retained;normal clear follows only actual
 * UPDATE-clear. No reset/parent-disable/unprepare/free/retry is introduced.
 * Does not claim complete original error cleanup or full CCF/physical clocks,
 * source helper0 never establishes owner/voltage/clock rate/stop/GPU readiness.
 * No API/native/MMIO/clock/provider/model/device execution in build.
 */
/* Native CCF atomic integration:standalone run() preserves its original normal
 * context admission. Only the NativeCcfEnable friend calls private IRQ-masked
 * entry under the real native IOSimpleLock. Selected Darwin delay source spins
 * with preemption/interrupts disabled;no blocking mutex/provider/completion call
 * occurs in these leaves. Native root still owns registration,map/power/rate,
 * lock lifetime/hierarchy and source poll hold-time admission. Not HW authority.
 */
class GmuRcg2Enable final {
public:
    GmuRcg2Enable(const ZornGen7RegisterConfig::Region &,const ActualRcgEnableFields &,RcgSource);
    RcgEnableResult run();
    GmuRcg2Enable(const GmuRcg2Enable &)=delete;GmuRcg2Enable &operator=(const GmuRcg2Enable &)=delete;
private:
    friend class NativeCcfEnable;friend class NativeCcfDisable;
    RcgEnableResult runUnderActualHeldEnableGate();RcgEnableResult runImpl(bool native_atomic);
    const ZornGen7RegisterConfig::Region gpucc_;const ActualRcgEnableFields fields_;const RcgSource source_;
    bool attempted_=false;RcgEnableResult result_{};
    static bool cell(const volatile void *,size_t);bool fits(uint32_t) const;
    uint32_t read(uint32_t);void write(uint32_t,uint32_t);void update(uint32_t,uint32_t,uint32_t);
};
}
#endif
