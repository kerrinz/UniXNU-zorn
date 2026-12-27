/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_CLOCK_VDD_RATE_CHANGE_H
#define ZORN_GEN7_CLOCK_VDD_RATE_CHANGE_H
#include "ZornGen7ClockVddPrepare.h"
#include "ZornGen7NativeClockRound.h"
namespace ZornGen7Clock {class NativeCcfSetRate;}
namespace ZornGen7Rpmh {
struct ActualClockVddRateFields {
    ActualClockVddFields vote;
    const volatile uint32_t *prepare_count;const volatile uint64_t *new_rate;
    NativeVddClassVote *const *old_vote_classes;size_t old_vote_classes_capacity;
    NativeVddClassVote *const *old_vote_primary;
};
enum class ClockVddRateAssessment : uint32_t {
    InputUnavailable,NativeClassUnavailable,OldVoteErrorRetained,SourceReturned
};
struct ClockVddRateResult {
    ClockVddRateAssessment assessment;bool source_return_available;int32_t source_return;
    bool new_vote_returned,old_vote_returned,vdd_level_published;VddClassResult last_class;
};
/* Actual source clk_pre_change_regmap/clk_post_change_regmap over genuine
 * same-gate new/current rate,prepare-count,FMAX,vdd-level and class records.
 * PLL lucid-OLE/EVO and GMU RCG source ops have these hooks and no is_prepared
 * callback;the original real prepare_count is consumed,never a supplied getter.
 * Unknown/mismatched native source ops remain unavailable. No K80 rate/corner
 * or prepared=false/no-table value is created here.
 *
 * Known NULL rate_max returns source0 before rate/level/class consumption.
 * Otherwise exact kHz round-closest/FMAX scan,PRE only raises and POST only
 * lowers recorded level. Actual unprepared core publishes only original CPU
 * level. Actual prepared core first votes new level,then removes old vote in
 * source class-list/primary order,then publishes level. Each phase has a fresh
 * synchronous wrapper on the SAME actual canonical class/rail data. Every real
 * driver occurrence has its own persistent ARC/RSC request frame,retained by
 * that rail/native owner after return;no class-state copy or successful peer.
 *
 * Genuine unvote warns/refuses zero before global VDD lock,then decrements and
 * reaggregates using existing real core voltage/enable->ARC/RSC path. Needed
 * aggregate-to0 ordinary disable now uses a same-rail persistent native operation;
 * missing binding/GPIO/coupling/supply contracts stay explicit,never skipped. Only current-class CPU vote restores
 * on real error. Earlier classes,new votes and partial resources are retained
 * under existing single-attempt/stop-forward approval,no Linux failure replay.
 * Original pre/post ignores unvote return;this approved variant stops forward
 * on its actual error,retains raw last_class but claims no final source errno
 * or wrapper0 and does not publish level. Unknown outcome likewise retains.
 *
 * Fresh operation object per actual pre/post occurrence. No retry/replay of
 * completed operation success;full CCF caller must hold SAME real prepare gate
 * and consumer protection across compute/pre/apply/post,not split-stale work.
 * Actual registry/allocator/ref/map/power/security/IRQ/fault lifetimes remain
 * mandatory;counter/level/source0 never grants physical voltage or clock/owner/
 * lease/stop proof. No hardware/normal-disable/PM/whole-setter/root completion
 * claim. Source stays unselected,no native/API/clock/getter/notifier/MMIO/rail/
 * provider/tree/model/device operation or old suite is executed in this build.
 */
class ClockVddRateChange final {
public:
    ClockVddRateChange(const ActualClockVddRateFields &,ZornGen7Clock::NativeRateOps);
    ClockVddRateResult preFromActualNewRate();ClockVddRateResult postFromActualCurrentRate();
private:
    friend class ZornGen7Clock::NativeCcfSetRate;
    const ActualClockVddRateFields fields_;const ZornGen7Clock::NativeRateOps ops_;
    bool attempted_=false;ClockVddRateResult result_{};
    ClockVddRateResult changeWithActualHeldGate(IORecursiveLock *,bool before);
    ClockVddRateResult change(bool before,bool caller_holds_gate);
    bool pairedClasses(int32_t) const;bool voteClasses(int32_t,int32_t,bool add);
};
}
#endif
