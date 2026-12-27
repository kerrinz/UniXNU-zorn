/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_GMU_RCG2_H
#define ZORN_GEN7_GMU_RCG2_H
#include "ZornGen7RegisterConfig.h"
#include "ZornGen7Rcg2Source.h"
#include <IOKit/IOLocks.h>
namespace ZornGen7Clock {
/* Hub extension:actual registered PineappleHub source uses its own0x93ec CMD,
 * two CEIL rows and four source-parent rows from Rcg2Source;GMU retains its
 * original0x9318/three/five description. Shared source algorithms/parking row
 * do not alias the register windows,select K80 rates or provide GCC parents.
 */
/* Actual same native clock-owner fields,after its CCF-equivalent parent/rate
 * determination and voltage/parent preparation. No fabricated owner,request,
 * prepared flag,frequency state or zero-initialized Linux-static substitute.
 * The source request/current/configured frequencies are unsigned long/LP64.
 * Actual native owner establishes field identity,epoch,exclusive sleepable gate
 * and all parent/voltage/clock/map lifetimes. Pointers/flags/source-table match
 * cannot establish authority,prepared parent/PLL state or a hardware lease.
 */
struct ActualRcgFields {
    const volatile uint64_t *actual_determined_request_rate;
    const volatile bool *actual_prepared;
    volatile uint64_t *actual_current_frequency,*actual_configured_frequency;
};
enum class RcgAssessment : uint32_t {
    InputUnavailable,IrqContextUnavailable,SourceDeferredWhileUnprepared,
    ActualUpdateBitCleared,ActualUpdateBitNotCleared
};
struct RcgResult {
    RcgAssessment assessment;
    bool source_return_available;int32_t source_return;
    bool configured_store_returned,current_store_returned;
    uint32_t reads_returned,stores_returned,poll_reads_returned,delays_returned;
    bool actual_command_available;uint32_t actual_command;
};
/* Concrete MiCode d9e81e6 gpu_cc_gmu_clk_src -> clk_rcg2_set_rate CEIL leaf.
 * Exact source HID5/MND0,CFG offset4,HW_CLK_CTRL_MODE,enable_safe_config=true,
 * NO FORCE_ENABLE_RCG branch. Three source-supported rate rows and full five
 * parent-map rows are retained as source data,not a selected K80 target rate,
 * parent route,voltage/clock-enable policy or physical base. This leaf does not
 * expose rates,objects,addresses or a provider accessor.
 *
 * Original qcom_find_freq selects first >=actual determined request,or last
 * row above the table. Source deferred/unprepared branch updates ONLY actual
 * current-frequency software state and returns a distinct outcome,no MMIO or
 * rate-applied claim. Prepared path performs real CFG read/preserve-mask/write,
 * actual configured-frequency store BEFORE UPDATE. CMD update-bits writes only
 * if changed,then original timeout observations:read immediately,if set delay1us
 * after EACH miss including last,no extra final read,retry or reset. Native
 * delay API uses1us/zero-leeway,not a hardware clock-period guarantee.
 *
 * Original timeout=max(3*(1000000/current if nonzero)+3*(1000000/configured if
 * nonzero),500). Source configured value is selected row,current is old actual
 * software state. Only actual UPDATE-clear stores requested current frequency;
 * actual exhausted reads preserve old current and actual command plus original
 * -EBUSY(-16). Nonreturning MMIO/delay produces no fabricated status. MND0
 * touches no M/N/D registers. All uncertainty retains actual partial state/maps.
 *
 * This is NOT kgsl_clk_set_rate/clk_set_rate completion. Actual native branch
 * gmu_clk resolution,CCF parent/PLL rate propagation,CX/MX voltage preparation,
 * safe-config/prepare/enable lifetimes and owner exclusion remain mandatory.
 * No native manager success callback,clock provider instance,registration,
 * component/runtime selection,voltage/rate default or new stop/free/unwind is
 * supplied. Source return0 or UPDATE-clear is not physical frequency,ready,
 * power/security/DMA/owner/stop permission. No target/native/MMIO/timing/CCF or
 * model/fixture operation executes in build. One attempt;retain THIS/borrows.
 */
class GmuRcg2 final {
public:
    GmuRcg2(const ZornGen7RegisterConfig::Region &actual_gpucc,
        const ActualRcgFields &,RcgSource);
    RcgResult run();
    GmuRcg2(const GmuRcg2 &)=delete;GmuRcg2 &operator=(const GmuRcg2 &)=delete;
private:
    friend class NativeCcfSetRate;
    RcgResult runFromActualCcf(IORecursiveLock *,const volatile uint64_t *actual_new_rate,const volatile uint32_t *actual_prepare_count);
    RcgResult apply(uint64_t,bool);
    const ZornGen7RegisterConfig::Region gpucc_;
    const ActualRcgFields &fields_;
    const RcgSource source_;
    bool attempted_=false;
    RcgResult result_{};
    static bool cell(const volatile void *,size_t);
    bool fits(uint32_t source_byte_offset) const;
    uint32_t read(uint32_t source_byte_offset);
    void write(uint32_t source_byte_offset,uint32_t);
};
}
#endif
