/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_GMU_RCG2_DISABLE_H
#define ZORN_GEN7_GMU_RCG2_DISABLE_H
#include "ZornGen7GmuRcg2Enable.h"
namespace ZornGen7Clock {
/* Hub extension:actual registered PineappleHub source uses its own0x93ec CMD,
 * two CEIL rows and four source-parent rows from Rcg2Source;GMU retains its
 * original0x9318/three/five description. Shared source algorithms/parking row
 * do not alias the register windows,select K80 rates or provide GCC parents.
 */
enum class RcgDisableAssessment : uint32_t {InputUnavailable,IrqContextUnavailable,ActualForceRootNotObserved,ActualConfigurationNotUpdated,SourceVoidReturned};
struct RcgDisableResult {
    RcgDisableAssessment assessment;bool source_void_returned,lower_return_available;int32_t lower_return;
    bool actual_root_on_observed,configured_store_returned,force_clear_returned;
};
/* Actual GMU safe-config disable parks at pinned source cxo_f,without changing
 * actual current_freq. Source row/HID5/MND0/HW-control is source variant data,
 * never a newly chosen K80 target/source/clock policy. Own real force-root
 * polling/configured-store/UPDATE poll then normal clear;actual parent/map/
 * power/rail/owner/current epoch lifetimes remain mandatory root obligations.
 * Source disable is void and ignores config error;approved retain variant keeps
 * raw lower EBUSY/unknown and stops without normal force-clear/parent release.
 * No fabricated outer errno0,hardware-off/stop/lease proof or error cleanup.
 * Source poll/delay constants unchanged;private CCF atomic call is IRQ masked.
 * No native/API/MMIO/clock/getter/provider/model/device execution in build.
 */
class GmuRcg2Disable final {
public:
    GmuRcg2Disable(const ZornGen7RegisterConfig::Region &,const ActualRcgEnableFields &,RcgSource);
    RcgDisableResult disableActual();
private:
    friend class NativeCcfDisable;
    const ZornGen7RegisterConfig::Region gpucc_;const ActualRcgEnableFields fields_;const RcgSource source_;
    bool attempted_=false;RcgDisableResult result_{};
    RcgDisableResult disableUnderActualHeldEnableGate();RcgDisableResult run(bool native_atomic);
    static bool cell(const volatile void *,size_t);bool fits(uint32_t) const;uint32_t read(uint32_t);void write(uint32_t,uint32_t);void update(uint32_t,uint32_t,uint32_t);
};
}
#endif
