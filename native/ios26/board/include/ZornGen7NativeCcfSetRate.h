/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_NATIVE_CCF_SET_RATE_H
#define ZORN_GEN7_NATIVE_CCF_SET_RATE_H
#include "ZornGen7NativeClockRecalc.h"
#include "ZornGen7NativeClockNotifiers.h"
#include "ZornGen7ClockVddRateChange.h"
#include "ZornGen7GmuPll1Rate.h"
#include "ZornGen7GmuRcg2.h"
#include "ZornGen7GccGpll0PostDivRate.h"
namespace ZornGen7Icc {class NativeIccClock;}
namespace ZornGen7Clock {
class NativeClockRegistry;struct ActualClockRegistrationFields;struct ActualPll1ParentRateFields;
struct ActualClockDerivedParentViews {
    const ActualPll1ParentRateFields *own;
    const ActualPll1ParentRateFields **pll_parent_hw;const void **parent_core_parent;
};
class GccGpll0PostDivRate;class NativeClockRateNode;class NativeCcfPrepareNode;class NativeCcfParentMigration;struct ActualClockParentFramework;
enum class ParentMigrationAssessment : uint32_t;
/* PRE and POST borrow the same canonical actual VDD rate fields. Each source
 * occurrence constructs only a synchronous wrapper;real class/rail/native IRQ
 * request owners remain persistent. These are never attempted actor pointers.
 */
struct ActualClockRateHooks {const ZornGen7Rpmh::ActualClockVddRateFields *pre,*post;};
struct ActualClockRateTreeFields {
    IORecursiveLock *prepare_gate;
    volatile uint64_t *rate,*new_rate,*req_rate;
    const volatile uint64_t *flags;
    volatile uint32_t *protect_count;const volatile uint32_t *prepare_count;
    const volatile uint8_t *num_parents;volatile uint8_t *new_parent_index;
    NativeClockRateNode **parent,**children,**next_sibling;
    NativeClockRateNode **new_parent,**new_child;
    NativeClockRateNode *const *parents_by_index;size_t parents_capacity;
    volatile uint32_t *notifier_count;
};
/* Actual registered native core/children/work-field bindings. All cells and
 * parent/sibling lists are real native clock manager storage in source order,
 * not a detached graph/descriptor/request/provider fixture. Root must preserve
 * same actual rate/protect/flags/parent identities across round/recalc/views.
 * No instance,storage,source values,owner or provider is constructed by build.
 */
struct ActualClockParentTopology {
    NativeCcfPrepareNode *lifecycle;
    NativeClockRateNode ***previous_next;volatile bool *orphan;
};
/* Intrusive child links/orphan cell and lifecycle view belong to the same real
 * native registry as rate/round views. previous_next borrows the actual hlist
 * backlink cell (address of the pointer to the incoming link),not a recreated
 * list or Linux memory layout. Source root owns all cells and node lifetimes.
 */
/* Actual immutable source-field/framework borrows,not attempted driver actors.
 * Register regions come from the same real node recalc binding;one fresh
 * synchronous hardware leaf and paired migration frame per actual occurrence.
 */
struct ActualClockHardwareBindings {const ActualPll1RateFields *pll;const ActualRcgFields *rcg;const ActualClockParentFramework *migration;};
/* Actual registered core accuracy/duty storage and source fixed-clock
 * fields. fixed_flags is source unsigned long,NOT the generic core flags.
 * No provider/query return or selected rate/accuracy/duty/ownership value.
 * Root owns these cells through metadata initialization and all later uses.
 */
struct ActualClockInitMetadataFields {
    volatile uint64_t *accuracy;volatile uint32_t *duty_num,*duty_den;
    const volatile uint64_t *fixed_accuracy,*fixed_flags;
};
class NativeClockRateNode final {
public:
    NativeClockRateNode(const ActualClockRateTreeFields &,NativeClockRound &,NativeClockRecalc &,const ActualClockRateHooks &,const ActualClockParentTopology &,const ActualClockHardwareBindings &,const ActualClockInitMetadataFields *actual_metadata,const ActualClockRegistrationFields *actual_registration,const ActualClockDerivedParentViews *actual_parent_views);
private:
    friend class ZornGen7Icc::NativeIccClock;
    friend class NativeClockRegistry;
    friend class GmuClockEnable;
    friend class NativeClockCoreStateInit;
    friend class NativeCcfSetRate;friend class NativeClockNotifiers;friend class NativeCcfParentMigration;
    const ActualClockRateTreeFields fields_;NativeClockRound &round_;NativeClockRecalc &recalc_;const ActualClockRateHooks hooks_;
    bool calculating_=false,subtree_=false,protecting_=false,propagating_=false;
    const ActualClockParentTopology topology_;bool orphan_updating_=false;
    const ActualClockHardwareBindings hardware_;bool changing_=false;
    const ActualClockInitMetadataFields *const metadata_; // Private tail;all existing native state-field offsets unchanged.
    const ActualClockRegistrationFields *const registration_;bool registration_attempted_=false;
    const ActualClockDerivedParentViews *const derived_;
};
struct ActualClockRateConsumer {
    IORecursiveLock *prepare_gate;NativeClockRateNode *const *core;const volatile uint32_t *exclusive_count;
    NativeClockNotifiers *notifications; // Actual canonical manager for this CCF framework.
};
enum class RatePreparationAssessment : uint32_t {
    InputUnavailable,IrqContextUnavailable,ProtectionUnavailable,LowerRoundRetained,
    NativeRecalcUnavailable,SourceTerminalReturn,NewRatesCalculated,NativeRuntimePmUnavailable,
    NativeNotificationUnavailable,NativePreChangeUnavailable,PreChangeReturned
};
struct RatePreparationResult {
    RatePreparationAssessment assessment;bool source_return_available;int32_t source_return;
    bool new_rates_ready,protection_source_return_available;int32_t protection_source_return;
    bool consumer_reprotected;ClockRoundResult round;ClockRecalcResult recalc;
    bool pre_change_ready,actual_pm_noop;ClockNotificationResult notification;ZornGen7Rpmh::ClockVddRateResult pre;
};
enum class RateApplicationAssessment : uint32_t {
    InputUnavailable,LifecycleRetained,HardwareRetained,NativeRuntimePmUnavailable,
    RecalcRetained,PostNotificationRetained,PostHookRetained,RecalcNewRatesRetained,SourceReturned
};
struct RateApplicationResult {
    RateApplicationAssessment assessment;bool source_return_available;int32_t source_return;
    bool current_rate_published,req_rate_published,whole_subtree_returned;
    ParentMigrationAssessment parent_assessment;
    bool parent_before_returned,parent_after_void_returned,parent_lower_return_available;int32_t parent_lower_return;
    Pll1RateResult pll;RcgResult rcg;ClockNotificationResult notification;
    ZornGen7Rpmh::ClockVddRateResult post;RatePreparationResult preparation;
    GccPostDivResult postdiv; // Actual private lower outcome survives synchronous leaf destruction;no wire/log carrier.
};
/* Genuine same-gate clk_set_rate source chain,including whole hardware apply.
 * Original prefix-only entries remain distinct. Full set keeps actual consumer
 * protection+recursive gate across round/calc/PRE,actual source runtime-PM,
 * parent migration,concrete PLL set or RCG set[_and_parent],real recalc/current
 * publication,normal balancing,POST/notifier/optional recalc-new/provider POST,
 * safe child/new-child traversal,and requested-rate publication before outer
 * PM put. Source equality/NULL early0 and exact EBUSY/EINVAL remain distinct.
 * A completed partial subtree or hardware callback alone never whole setter0.
 *
 * Private PLL entry consumes actual new_rate plus actual parent rate operand;
 * RCG consumes actual new_rate and real prepare_count,not an invented prepared
 * bool/provider observation. RCG combined callback intentionally ignores index
 * and parent_rate exactly as pinned source;PLL/AON/fixed have no set_parent or
 * combined callback. AON/fixed NULL set/post are exact registered source ops.
 * Source GPUCC mapping/current-cache identities must match actual recalc view.
 * Fresh persistent leaf/migration/PRE/POST operations are required per real
 * occurrence;no cached successful callback/result or caller applied bool.
 *
 * Original void change-rate ignores some hardware/POST errors. Approved retain
 * variant stops first actual error/unavailable,keeps raw component outcomes
 * and partial references/topology/current state;no fake outer0 or synthetic
 * errno,automatic ABORT/power/reset/unwind/retry/free. Source no-top-level-clk
 * notifier reentry remains mandatory. Existing actual source PM(false) no-op
 * never means powered;PM(true) remains unavailable,not guessedfalse.
 *
 * These real operations still require native clock registry/factory,actual
 * source bindings/consumer counts/parent topology/maps/rails/security/IRQ/ref/
 * fault lifetimes and current K80 owner contracts. No instance/clock graph/
 * provider fixture,lease,chosen rate/geometry or successful owner is supplied.
 * Source setter0 is not physical rate/power/stop/GPU qualification. Private
 * result data does not expand wire/ABI/log fields or expose addresses/objects.
 * Build performs no target/native/API/clock/allocator/getter/MMIO/callback/
 * provider/model/device execution or runtime/component/policy selection.
 */
class NativeCcfSetRate final {
public:
    NativeCcfSetRate(const ActualClockRateConsumer &,const ActualClockParentFramework &);
    RateApplicationResult setRateActual(uint64_t actual_requested_rate);
    RatePreparationResult prepareNewRatesActual(uint64_t actual_requested_rate);
    RatePreparationResult prepareThroughPreChangeActual(uint64_t actual_requested_rate);
private:
    friend class GmuClockEnable;
    struct Calc {bool available;NativeClockRateNode *top;bool lower_error=false;};
    const ActualClockRateConsumer consumer_;bool attempted_=false;RatePreparationResult result_{};
    NativeClockRateNode *top_=nullptr;
    const ActualClockParentFramework &framework_;RateApplicationResult application_{};
    static bool cell(const volatile void *,size_t);static bool span(const void *,size_t,size_t,size_t);
    bool view(NativeClockRateNode *) const;bool protect(NativeClockRateNode *);bool unprotect(NativeClockRateNode *);
    bool nuke(NativeClockRateNode *,int32_t &);bool restore(NativeClockRateNode *,int32_t);
    bool requestedRound(NativeClockRateNode *,uint64_t,uint64_t &);
    Calc calcNew(NativeClockRateNode *,uint64_t);bool subtree(NativeClockRateNode *,uint64_t,NativeClockRateNode *,uint8_t);
    bool selectedParent(NativeClockRateNode &,NativeClockRound *,NativeClockRateNode *&);
    bool parentIndex(NativeClockRateNode &,NativeClockRateNode *,uint8_t &,bool &);
    bool lowerError(const ClockRoundResult &) const;void terminal(int32_t);
    bool propagatePre(NativeClockRateNode *);RatePreparationResult prepareImpl(uint64_t,bool through_pre,bool apply);
    bool changeRate(NativeClockRateNode *);
    __attribute__((noinline)) bool applyNodeRate(NativeClockRateNode *); // Complete paired migration frame ends BEFORE child recursion.
    bool applyHardware(NativeClockRateNode &,uint64_t);
    bool postHook(NativeClockRateNode *);bool actualPmNoop(NativeClockRateNode *);
    bool lifecycle(NativeClockRateNode *,NativeCcfParentMigration &);void retainLifecycle(const NativeCcfParentMigration &);
};
}
#endif
