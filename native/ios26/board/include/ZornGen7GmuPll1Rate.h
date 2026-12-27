/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_GMU_PLL1_RATE_H
#define ZORN_GEN7_GMU_PLL1_RATE_H
#include "ZornGen7RegisterConfig.h"
#include <IOKit/IOLocks.h>
namespace ZornGen7Clock {
enum class Pll1Source : uint32_t { Unknown, MiCodeD9e81e6PineappleLucidOle, MiCodeD9e81e6PineapplePll0LucidOle };
/* Real SAME native clock manager's already rounded parent-PLL request and
 * actual reference-clock rate. Neither is a target rate/default,XO constant,
 * provider fixture or a source/metadata grant. Caller must establish actual
 * parent graph,VCO/rounded-rate admission,prior PLL init/calibration,real CX/MX
 * voltage vote,exclusive current native power/security owner and mappings.
 * All borrows/partial state survive uncertainty;no provider instance created.
 */
struct ActualPll1RateFields {
    const volatile uint64_t *actual_rounded_request_rate;
    const volatile uint64_t *actual_reference_rate;
};
enum class Pll1RateAssessment : uint32_t {
    InputUnavailable,IrqContextUnavailable,SourceRoundedRateRejected,
    ActualLatchNotAcknowledged,ActualLockNotObserved,SourceRateHelperReturned
};
struct Pll1RateResult {
    Pll1RateAssessment assessment;
    bool source_return_available;int32_t source_return;
    uint32_t reads_returned,stores_returned,delays_returned,lock_poll_reads_returned;
    bool actual_mode_available;uint32_t actual_mode;
    bool latch_assert_update_returned,latch_clear_update_returned,lock_wait_consumed;
};
/* MiCode GPUCC PLL0(offset0)/PLL1(offset0x1000), same LUCID_OLE rate ops.
 * Explicit source identities select only their own PLL-local register span.
 * OLE ops are exact header aliases to lucid_evo ops;this is NOT an A740 or
 * similarly named5LPE configuration. Source16-bit alpha math and500Hz margin
 * retain zero-remainder return and KHz-roundup path. Native actual reference
 * must fit the source do_div u32-base domain and be nonzero;integer width is
 * not a chosen K80 oscillator/rate/geometry. No native/source fixture runs.
 *
 * Writes only source L low16 (preserve calibration high bits),ALPHA,and MODE
 * latch bit14. Does not touch PLL initialization/calibration,OPMODE,OUTCTRL,
 * RESET_N,prepare/enable/disable,voltage or parent-reference selection. Native
 * IO reads/writes/barriers must actually return;no regmap/provider status0 is
 * synthesized. Source helper's ignored initial regmap-return distinction is
 * not promoted into a complete native clock guarantee.
 *
 * Actual RESET_N read controls latch use. Assert input,delay1us,one actual ACK
 * bit13 read;on miss retain latch asserted and source-EINVAL,no cleanup/reset.
 * On ACK,clear latch input. Actual trion is_enabled reads MODE then OPMODE;
 * RUNbit0&&OUTCTRLbit0 gates lock wait. Wait preserves one initial MODE read
 * then at most200 loop reads,1us delay after each miss including last,no extra
 * final read/retry. Exhaustion returns original-ETIMEDOUT(-110) and actual last
 * MODE. Diagnostic-only Linux sched_clock/logger callbacks are not installed.
 *
 * Source helper return0 (including actually disabled/reset PLL) is distinct
 * from live output/rate/VCO/parent/voltage/clock readiness and whole native
 * clk_set_rate. Native clock manager must still implement actual CCF parent,
 * pre/post voltage and prepare/enable lifetimes. This leaf is not wired as full
 * GMU/default-vote/HFI/backend success or any owner/lease/stop/free proof. One
 * attempt from actual normal sleepable exclusive gate. No native/API/MMIO,
 * clock/PLL/ACK/provider/model/device execution or runtime selection in build.
 */
class GmuPll1Rate final {
public:
    GmuPll1Rate(const ZornGen7RegisterConfig::Region &actual_gpucc,
        const ActualPll1RateFields &,Pll1Source);
    Pll1RateResult run();
    GmuPll1Rate(const GmuPll1Rate &)=delete;GmuPll1Rate &operator=(const GmuPll1Rate &)=delete;
private:
    friend class NativeCcfSetRate;
    Pll1RateResult runFromActualCcf(IORecursiveLock *,const volatile uint64_t *actual_new_rate,uint64_t actual_parent_rate);
    Pll1RateResult apply(uint64_t,uint64_t);
    const ZornGen7RegisterConfig::Region gpucc_;
    const ActualPll1RateFields &fields_;
    const Pll1Source source_;
    bool attempted_=false;
    Pll1RateResult result_{};
    static bool cell(const volatile void *);
    bool fits(uint32_t) const;
    uint32_t read(uint32_t);
    void write(uint32_t,uint32_t);
    void update(uint32_t,uint32_t,uint32_t);
};
}
#endif
