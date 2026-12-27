/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_CLOCK_VDD_PREPARE_H
#define ZORN_GEN7_CLOCK_VDD_PREPARE_H
#include "ZornGen7ArcCoreDisable.h"
class ZornGen7DarwinBoardOwner;
namespace ZornGen7Clock {class NativeGpuccProxyVote;class NativeGccGpuPrefix;class NativeCcfPrepare;class GmuPll1Prepare;class NativeCcfUnprepare;}
namespace ZornGen7Rpmh {
class NativeVddClassVote;class ClockVddRateChange;class ClockVddUnprepare;
/* Real canonical rail binding,not an already-attempted driver actor. Every
 * actual class/rail invocation gets a distinct persistent CPU frame BEFORE
 * any driver can link its embedded sync/async requests into native IRQ registry.
 * Native owner pins this rail,lists and ALL cache/reservation/notifier/core/
 * CommandDB/map/rail/epoch borrows after any result,including posted0. No frame
 * retirement/free API is provided:real late-IRQ/ref-safe owner teardown is
 * still mandatory and incomplete,not inferred from count/lock/completion bits.
 * Allocation is existing failable IOMallocZero in normal sleepable VDD context;
 * no IRQ allocation,pool/capacity choice or fake ENOMEM/source success. Actual
 * allocator alignment is not assumed;private overallocated storage is aligned
 * using alignof(the real frame),preserving original allocation for owner.
 */
class NativeVddRail final {
public:
    NativeVddRail(IOLock *actual_global_vdd_lock,const ActualCoreVoltageFields &,const ActualCoreEnableFields &,NativeCoreConsumer *,
        const ActualArcFields &,ArcVoter *,NativeCommandCache &,NativeReservation &,NativeRegulatorNotifiers &,
        const ActualCoreDisableFields *actual_optional_disable_fields);
    NativeVddRail(const NativeVddRail &)=delete;NativeVddRail &operator=(const NativeVddRail &)=delete;
private:
    friend class NativeVddClassVote;friend class ::ZornGen7DarwinBoardOwner;
    struct VoltageFrame;struct EnableFrame;struct DisableFrame;
    IOLock *const global_;const ActualCoreVoltageFields core_;const ActualCoreEnableFields enable_;
    NativeCoreConsumer *const consumer_;const ActualArcFields arc_;ArcVoter *const voter_;
    NativeCommandCache &cache_;NativeReservation &reservation_;NativeRegulatorNotifiers &notifiers_;
    const ActualCoreDisableFields *const disable_;
    VoltageFrame *voltage_frames_=nullptr;EnableFrame *enable_frames_=nullptr;DisableFrame *disable_frames_=nullptr;
    void *unpublished_allocation_=nullptr;
    void *allocatePersistent(size_t,size_t,void *&original);bool context(IOLock *) const;
    bool voltageActual(IOLock *,int32_t,int32_t,CoreVoltageResult &);
    bool enableActual(IOLock *,CoreEnableResult &);bool disableActual(IOLock *,CoreDisableResult &);
};
struct ActualVddClassFields {
    const volatile int32_t *num_levels,*num_regulators;
    volatile int32_t *current_level;int32_t *level_votes;size_t votes_capacity;
    const int32_t *values;size_t values_capacity;
    NativeVddRail *const *rails;size_t rails_capacity;
};
enum class VddClassAssessment : uint32_t {
    InputUnavailable,NativeVoltageUnavailable,NativeEnableUnavailable,NeedsActualDisable,
    ForwardErrorRetained,SourceForwardReturned,NativeDisableUnavailable
};
struct VddClassResult {
    VddClassAssessment assessment;bool forward_return_available;int32_t forward_return;
    bool vote_charged,current_level_published;CoreVoltageResult voltage;CoreEnableResult enable;
};
class NativeVddClassVote final {
public:
    NativeVddClassVote(IOLock *actual_global_vdd_lock,const ActualVddClassFields &);
private:
    friend class ClockVddPrepare;friend class ClockVddRateChange;friend class ClockVddUnprepare;friend class ZornGen7Clock::NativeGpuccProxyVote;friend class ZornGen7Clock::NativeGccGpuPrefix;
    IOLock *const lock_;const ActualVddClassFields fields_; // Canonical real class state;fresh local call result,not one-shot actor.
    VddClassResult addActualVote(int32_t);
    VddClassResult changeActualVote(int32_t,bool add);
};
struct ActualClockVddFields {
    IORecursiveLock *ccf_prepare_lock;const volatile uint64_t *actual_current_ccf_rate;
    const uint64_t *const *rate_max;size_t rate_max_capacity;const volatile int32_t *num_rate_max;
    volatile int32_t *vdd_level;
    NativeVddClassVote *const *classes;size_t classes_capacity;const volatile int32_t *num_classes;
    NativeVddClassVote *const *primary;
};
enum class ClockVddAssessment : uint32_t {InputUnavailable,NativeClassUnavailable,ForwardErrorRetained,SourcePrepareForwardReturned};
struct ClockVddResult {ClockVddAssessment assessment;bool forward_return_available;int32_t forward_return;VddClassResult last_class;};
/* Real clk_prepare_regmap->clk_vote_vdd_level forward chain,not a count-only
 * ledger or supplied regulator-success peer. Each rail owns actual separate
 * persistent core voltage+enable->ARC/RSC operations on SAME actual consumer.
 * Native root supplies genuine current native CCF rate/prepare lock and actual
 * registered source rate_max/vdd-level/class/vote/value/rail data;all VDD class
 * instances share actual source global VDD mutex. Rate view is actual CCF state,
 * NOT fabricated clk_hw_get_rate return;real refresh/parent graph still required.
 *
 * Exact kHz round-closest/source scan/no table -ENODATA,then vdd_level0 update
 * and existing recorded level vote (WARN-only mismatch never clamps level).
 * Class increments original int CPU vote,aggregates highest nonzero down to0,
 * checks actual current-level equality;otherwise real per-rail set_voltage with
 * original INT_MAX upper bound,then enable for current0/num_levels sentinel.
 * No old sentinel current-row pointer is formed/read just for error unwind.
 * Normal disable uses an actual same-rail persistent native operation when bound;
 * a missing real binding stays unavailable,never faked by vote/enable metadata.
 * Current-level publishes ONLY after all actual forward calls return0.
 *
 * APPROVED cold-start single attempt/retain variant:actual current-class error
 * restores only original CPU vote charge,keeps partial hardware/resources and
 * propagates raw lower error. Earlier successful classes stay charged/applied;
 * Linux previous-class unvote/rail rollback/disable cleanup is NOT executed.
 * Unknown outcome retains charge/current partial resources,no invented errno.
 * This is explicit compatible forward error,not proof Linux unwind completed.
 *
 * Canonical class/rail records retain genuine shared CPU state. Every actual
 * rail driver occurrence allocates/owns a distinct persistent request frame
 * in sleepable context;class call results are fresh locals,not old success.
 * Source duplicate memberships execute in order,without deduplication. Frames
 * survive posted/completed/error return;safe owner retirement remains open.
 * Required coupled/supply/multistep/GPIO/off-on/native core/CCF/platform/fault
 * contracts remain;no selected vote/corner/proxy/TURBO/rate/clock/geometry/owner.
 * Source0/no-vdd/no-change is software forward return only,not physical power,
 * full CCF prepared/clock-ready/IRQ/lease/GPU-stop authority. Unselected code;
 * no native/API/clock/allocator/getter/notifier/wait/MMIO/provider/model/device
 * execution,no runtime/caller/component/FD/kernel selection or wire/log change.
 */
class ClockVddPrepare final {
public:
    explicit ClockVddPrepare(const ActualClockVddFields &);
    ClockVddResult prepareFromActualCcfState();
private:
    friend class ZornGen7Clock::NativeCcfPrepare;friend class ZornGen7Clock::GmuPll1Prepare;friend class ZornGen7Clock::NativeCcfUnprepare;
    ClockVddResult prepareWithActualHeldGate(IORecursiveLock *);ClockVddResult prepareImpl(bool);
    const ActualClockVddFields fields_;bool attempted_=false;ClockVddResult result_{};
};
}
#endif
