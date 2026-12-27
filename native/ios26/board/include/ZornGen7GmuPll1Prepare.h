/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_GMU_PLL1_PREPARE_H
#define ZORN_GEN7_GMU_PLL1_PREPARE_H
#include "ZornGen7GmuPll1Enable.h"
#include "ZornGen7ClockVddPrepare.h"
namespace ZornGen7Clock {
/* Native owned projection of the actual registered alpha_pll_config members
 * consumed by this source helper. No board constants/default configuration is
 * constructed here;native source registration must populate this storage from
 * its genuine config and keep it pinned under the same lifetime/exclusion.
 * This private C++ shape is not a Linux layout/ABI or a wire/log carrier.
 */
struct NativePll1Configuration {
    uint32_t l,cal_l,cal_l_ringosc,alpha;
    uint32_t config_ctl_val,config_ctl_hi_val,config_ctl_hi1_val;
    uint32_t user_ctl_val,user_ctl_hi_val;
    uint32_t test_ctl_val,test_ctl_hi_val,test_ctl_hi1_val,test_ctl_hi2_val;
};
/* Borrowed genuine native CCF state cells of the actual parent HW/core.
 * parent_core_parent is the source core->parent cell,not an address to return.
 * A missing view is unavailable;an observed NULL cell is original source data.
 * No callback/getter return,claimed prepared bool or synthetic rate is accepted.
 */
struct ActualPll1ParentRateFields {
    const volatile uint64_t *core_rate;
    const volatile uint8_t *core_num_parents;
    const void *const *parent_core_parent;
};
struct ActualPll1PrepareFields {
    const volatile uint8_t *flags;
    const NativePll1Configuration *const *config;
    const ActualPll1ParentRateFields *const *parent_hw;
};
enum class PllPrepareAssessment : uint32_t {
    InputUnavailable,IrqContextUnavailable,NativeVddUnavailable,
    NeedsActualConfig,NeedsActualParentState,NativeInnerEnableUnavailable,
    NeedsActualStandbyVoteFields,SourceReturned
};
struct PllPrepareResult {
    PllPrepareAssessment assessment;bool source_return_available;int32_t source_return;
    bool configuration_called,calibration_inner_called,normal_standby_returned;
    ZornGen7Rpmh::ClockVddResult vdd;PllEnableResult enable;
};
/* Exact d9e81e6 GPUCC PLL0/PLL1 LUCID_OLE->EVO outer prepare(reset=false).
 * PLL-local source offsets are selected independently; actual config and
 * VDD MXC/MX classes remain caller-owned source bindings, not copied defaults.
 * Own fresh VDD operation uses genuine borrowed state and runs FIRST;it cannot
 * replay another operation's cached successful prepare. Real core/ARC/RSC chain
 * remains the direct lower implementation. Actual MODE bit8 and
 * registered u8 ENABLE_IN_PREPARE gate early0. Actual config cell NULL is the
 * original absent-config route;missing cell never becomes NULL. CAL_L zero
 * then calls real native configuration,including source USER_CTL outputs,
 * already-RUN&OUTCTRL return1 (propagated,not promoted to0),actual conditional
 * configuration stores and STANDBY/reset-release ordering. Zero CAL_L_VAL
 * designator in the pinned OLE table aliases MODE exactly;no invented offset.
 *
 * Parent HW presence and clk_hw_get_rate's actual num_parents/parent/rate cells
 * preserve source NULL/zero -EINVAL,without generating a successful getter or
 * selecting bi_tcxo/reference/target/voltage. Then own actual inner enable and
 * ONLY on its observed0 the source normal calibration standby/unvote;actual
 * DISABLE_TO_OFF may assert reset on that normal source branch. This is NOT
 * error unwind. Any actual lower error/unavailable result stops forward and
 * retains votes/resources;no automatic failure reset/unvote/unprepare/retry.
 * Native MMIO functions must actually return;no synthetic regmap error/success
 * or hardware-ready/voltage/owner/stop evidence is inferred from source0.
 *
 * The actual native root still must register/pin/ref/prepare parent hardware,
 * refresh CCF rates,serialize the WHOLE callback lifetime and supply same epoch
 * GPUCC power/map/rail/IRQ/fault ownership. Root serializes the whole standalone
 * callback;the nested VDD lock alone covers only VDD work. The real
 * NativeCcfPrepare friend holds that SAME gate and calls only private held-gate
 * entry verifies native ownership;VDD then neither reacquires nor unlocks it. No public held-lock boolean.
 * Actual parent/count/rate-protection forwarding now has separate concrete
 * NativeCcfPrepare integration. Native runtime-PM/registration/reentrancy and
 * atomic enable caller gating remain required,not replaced by this result.
 * No complete backend/instance,allocator,provider or successful peer created.
 * Unselected source only;no native/API/clock/getter/MMIO/model/device execution.
 */
class GmuPll1Prepare final {
public:
    GmuPll1Prepare(const ZornGen7RegisterConfig::Region &,const ActualPll1VoteFields &,
        const ActualPll1PrepareFields &,const ZornGen7Rpmh::ActualClockVddFields &,PllEnableSource);
    PllPrepareResult prepareActual();
    GmuPll1Prepare(const GmuPll1Prepare &)=delete;GmuPll1Prepare &operator=(const GmuPll1Prepare &)=delete;
private:
    friend class NativeCcfPrepare;friend class NativeCcfEnable;friend class NativeCcfDisable;friend class NativeCcfUnprepare;friend class NativeGpuccClockProbe;
    PllPrepareResult prepareWithActualHeldGate(IORecursiveLock *);PllPrepareResult prepareImpl(IORecursiveLock *);
    const ZornGen7RegisterConfig::Region gpucc_;const ActualPll1VoteFields vote_;
    const ActualPll1PrepareFields fields_;ZornGen7Rpmh::ClockVddPrepare vdd_;
    const PllEnableSource source_;GmuPll1Enable enable_;bool attempted_=false;PllPrepareResult result_{};
    static bool cell(const volatile void *,size_t);bool fits(uint32_t) const;
    uint32_t read(uint32_t);void write(uint32_t,uint32_t);void update(uint32_t,uint32_t,uint32_t);
    bool configureActual(const NativePll1Configuration &);bool standbyActual(uint8_t);void returned(int32_t);
};
}
#endif
