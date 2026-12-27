/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_GMU_BRANCH_ENABLE_H
#define ZORN_GEN7_GMU_BRANCH_ENABLE_H
#include "ZornGen7RegisterConfig.h"
namespace ZornGen7Clock {
/* Local HUB extension preserves actual source identities:read-only divider
 *0x942c and enable-only AON0x93e8/INT0x9148. No register write for divider and
 * no disable callback for AON/INT. Fixed/native parent rates are not supplied;
 * actual GCC provider/registration/owner lifetime remains required.
 */
enum class BranchSource : uint32_t { Unknown, MiCodeD9e81e6PineappleCxGmu,MiCodeD9e81e6PineappleHubAon,MiCodeD9e81e6PineappleHubCxInt };
enum class BranchAssessment : uint32_t {
    InputUnavailable,IrqContextUnavailable,ActualHaltNotCleared,SourceEnableHelperReturned
};
struct BranchEnableResult {
    BranchAssessment assessment;
    bool source_return_available;int32_t source_return;
    bool enable_update_returned,actual_cbcr_available;uint32_t actual_cbcr;
    uint32_t reads_returned,stores_returned,poll_reads_returned,delays_returned;
};
/* Actual gpu_cc_cx_gmu_clk -> clk_branch2_aon_ops enable-only source leaf.
 * Exact enable/halt byte0x913c,maskbit0,BRANCH_HALT_VOTED,no hwcg_reg field.
 * Source .aon_ops has NO disable;none is invented. No native always-on/caller
 * policy or parent/voltage prepared flag is selected from this supported code.
 *
 * Real same native clock manager supplies actual resolved branch-rate cell and
 * owns GPUCC mapping,current parent/PLL/RCG enable,voltage,clock route,epoch and
 * sleepable exclusive gate. Integer/address/table checks do not prove any of
 * those. Rate must be positive C-int-representable for original get_timeout;
 * this is scalar representation admission,not a K80 clock/rate/default choice.
 * Actual rate is consumed AFTER actual enable RMW,as source wait path does.
 * Missing later rate/input leaves actual enable state retained,no rollback.
 *
 * Source enable RMW then immediate status checks,timeout=max(3*(1000000/rate),
 * 200),1us native zero-leeway delay after each miss including last,no extra
 * final read/retry. Original mask OFF31/NOC30:28 and ONstate2 comparison are
 * preserved. Exhaustion reports actual last CBCR/original-EBUSY,never fake
 * provider return;MMIO/delay nonreturn has no invented status. Hardware status
 * does not establish whole clocks/live frequency/owner/stop/lease/HFI/GPU.
 * No callback/provider instance,regulator/parent setup,clock reference/disable,
 * native/API/MMIO/clock/device/model/fixture execution or runtime selection in
 * build. One attempt;all actual resources and partial native state retained.
 */
/* Native CCF atomic integration:standalone run() preserves its original normal
 * context admission. Only the NativeCcfEnable friend calls private IRQ-masked
 * entry under the real native IOSimpleLock. Selected Darwin delay source spins
 * with preemption/interrupts disabled;no blocking mutex/provider/completion call
 * occurs in these leaves. Native root still owns registration,map/power/rate,
 * lock lifetime/hierarchy and source poll hold-time admission. Not HW authority.
 */
class GmuBranchEnable final {
public:
    GmuBranchEnable(const ZornGen7RegisterConfig::Region &,
        const volatile uint64_t *actual_branch_rate,BranchSource);
    BranchEnableResult run();
    GmuBranchEnable(const GmuBranchEnable &)=delete;GmuBranchEnable &operator=(const GmuBranchEnable &)=delete;
private:
    friend class NativeCcfEnable;
    BranchEnableResult runUnderActualHeldEnableGate();BranchEnableResult runImpl(bool native_atomic);
    const ZornGen7RegisterConfig::Region gpucc_;
    const volatile uint64_t *const actual_rate_;
    const BranchSource source_;
    bool attempted_=false;
    BranchEnableResult result_{};
    bool fits(uint32_t) const;
    uint32_t read(uint32_t);
    void write(uint32_t,uint32_t);
};
}
#endif
