/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_GMU_PLL1_ENABLE_H
#define ZORN_GEN7_GMU_PLL1_ENABLE_H
#include "ZornGen7RegisterConfig.h"
namespace ZornGen7Clock {
enum class PllEnableSource : uint32_t { Unknown, MiCodeD9e81e6PineapplePll1, MiCodeD9e81e6GccFixedGpll0, MiCodeD9e81e6PineapplePll0, MiCodeD9e81e6GccFixedGpll0Ao, MiCodeD9e81e6GccFixedGpll1Ao, MiCodeD9e81e6GccFixedGpll3Ao, MiCodeD9e81e6GccFixedGpll4Ao, MiCodeD9e81e6GccFixedGpll6Ao };

// Fixed AO identities share source operations, not vote/rail state with non-AO PLLs.
constexpr bool gccAoFixedPll(PllEnableSource s) {return s==PllEnableSource::MiCodeD9e81e6GccFixedGpll0Ao || s==PllEnableSource::MiCodeD9e81e6GccFixedGpll1Ao || s==PllEnableSource::MiCodeD9e81e6GccFixedGpll3Ao || s==PllEnableSource::MiCodeD9e81e6GccFixedGpll4Ao || s==PllEnableSource::MiCodeD9e81e6GccFixedGpll6Ao;}
constexpr bool pllSourceKnown(PllEnableSource s) {return gccAoFixedPll(s) || s==PllEnableSource::MiCodeD9e81e6GccFixedGpll0 || s==PllEnableSource::MiCodeD9e81e6PineapplePll0 || s==PllEnableSource::MiCodeD9e81e6PineapplePll1;}
constexpr uint32_t pllSourceBase(PllEnableSource s) {
    switch(s) {
    case PllEnableSource::MiCodeD9e81e6GccFixedGpll0Ao:return 0x0u;
    case PllEnableSource::MiCodeD9e81e6GccFixedGpll1Ao:return 0x1000u;
    case PllEnableSource::MiCodeD9e81e6GccFixedGpll3Ao:return 0x3000u;
    case PllEnableSource::MiCodeD9e81e6GccFixedGpll4Ao:return 0x4000u;
    case PllEnableSource::MiCodeD9e81e6GccFixedGpll6Ao:return 0x6000u;

    case PllEnableSource::MiCodeD9e81e6GccFixedGpll0:
    case PllEnableSource::MiCodeD9e81e6PineapplePll0:return 0u;
    case PllEnableSource::MiCodeD9e81e6PineapplePll1:return 0x1000u;
    case PllEnableSource::Unknown:return UINT32_MAX;
    }
    return UINT32_MAX;
}
/* Only consumed by actual PLL_USER_CTL VOTE_RUN bit25 branch. These are real
 * SAME native clk-regmap owner's live register/mask/inversion cells,not guessed
 * offsets/masks or zero defaults from a missing provider. Native owner must
 * prove actual register membership/route/epoch and exclusion independently.
 */
struct ActualPll1VoteFields {
    const volatile uint32_t *actual_enable_register,*actual_enable_mask;
    const volatile bool *actual_enable_is_inverted;
};
enum class PllEnableAssessment : uint32_t {
    InputUnavailable,IrqContextUnavailable,NeedsActualVoteFields,
    SourceAlreadyEnabled,ActualLockNotObserved,SourceEnableHelperReturned
};
struct PllEnableResult {
    PllEnableAssessment assessment;
    bool source_return_available;int32_t source_return;
    bool vote_update_returned,reset_release_update_returned,run_store_returned,output_update_returned;
    uint32_t reads_returned,stores_returned,delays_returned,lock_poll_reads_returned;
    bool actual_mode_available;uint32_t actual_mode;
};
/* Exact inner EVO enable,shared by distinct source GPUCC PLL0/base0,
 * PLL1/base0x1000 and GCC
 * fixed GPLL0/base0. Only PLL-local register offsets change;the actual native
 * vote register remains in its own controller coordinates,not rebased. GCC
 * fixed ops prepare/unprepare are VDD-only and have NO set_rate callback.
 * Actual registration/init/flags/parent/VDD/map remain root obligations.
 * Exact inner _alpha_pll_lucid_evo_enable for GPUCC PLL1 LUCID_OLE alias.
 * Actual caller must already own/power/map this PLL and satisfy native voltage,
 * prior config/calibration/reference/parent and normal sleepable exclusive gate
 * obligations. Source early-already-on is an observation,not any owner/clock
 * authority. Standalone API is not installed as a raw CCF callback;the private
 * friend entry now supports concrete native CCF enable,not a registered driver.
 *
 * USER_CTL bit25 gates actual native regmap vote RMW then source lock poll.
 * No missing vote view becomes mask0/absent/success. Nonvote path reads actual
 * MODE/OPMODE,returns original already-enabled result only on RUN&&OUTCTRL.
 * Otherwise source RESET_N deassert,RUN write,actual lock then OUTCTRL update
 * and original final full barrier. No PLL reset assertion/disable/unprepare,
 * boot constants/reference rate,voltage/power vote or calibration chosen here.
 *
 * Original wait:one initial read then at most200 reads;delay1us on every miss
 * including last,no final extra read/resend. Actual exhaustion preserves partial
 * reset-release/RUN/vote state and last MODE plus source-ETIMEDOUT. No source
 * failure cleanup/new disable/reset/free/retry. Native IO/delay must actually
 * return;no IOReturn/regmap success or hardware clock guarantee fabricated.
 *
 * Full prepare still begins with real clk_prepare_regmap voltage contract;
 * calibration-required path may reconfigure and nominally enable/standby. That
 * lifetime/caller is NOT substituted by this inner leaf or a prepared boolean.
 * Real outer ENABLE_IN_PREPARE admission remains caller obligation. Source
 * helper0/lock/output bits do not prove whole clocks/HFI/owner/lease/stop/ready.
 * No native/API/MMIO/clock/PLL/provider/model/device execution or instance in
 * build;one attempt,retain all actual owner/storage/map/clock borrows afterward.
 */
/* Native CCF atomic integration:standalone run() preserves its original normal
 * context admission. Only the NativeCcfEnable friend calls private IRQ-masked
 * entry under the real native IOSimpleLock. Selected Darwin delay source spins
 * with preemption/interrupts disabled;no blocking mutex/provider/completion call
 * occurs in these leaves. Native root still owns registration,map/power/rate,
 * lock lifetime/hierarchy and source poll hold-time admission. Not HW authority.
 */
class GmuPll1Enable final {
public:
    GmuPll1Enable(const ZornGen7RegisterConfig::Region &,const ActualPll1VoteFields &,PllEnableSource);
    PllEnableResult run();
    GmuPll1Enable(const GmuPll1Enable &)=delete;GmuPll1Enable &operator=(const GmuPll1Enable &)=delete;
private:
    friend class NativeCcfEnable;friend class NativeCcfDisable;friend class NativeCcfParentMigration;
    PllEnableResult runUnderActualHeldEnableGate();PllEnableResult runImpl(bool native_atomic);
    const ZornGen7RegisterConfig::Region gpucc_;
    const ActualPll1VoteFields &vote_;
    const PllEnableSource source_;
    bool attempted_=false;
    PllEnableResult result_{};
    static bool cell(const volatile void *,size_t);
    bool fits(uint32_t) const;
    uint32_t read(uint32_t);
    void write(uint32_t,uint32_t);
    void update(uint32_t,uint32_t,uint32_t);
    bool waitActualLock();
};
}
#endif
