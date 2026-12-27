/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_NATIVE_CCF_PREPARE_H
#define ZORN_GEN7_NATIVE_CCF_PREPARE_H
#include "ZornGen7GmuPll1Prepare.h"
#include "ZornGen7GmuRcg2Enable.h"
#include "ZornGen7GmuBranchEnable.h"
#include "ZornGen7GmuPll1Disable.h"
#include "ZornGen7GmuRcg2Disable.h"
#include "ZornGen7ClockVddUnprepare.h"
#include "ZornGen7GccGpuBranch.h"
#include "ZornGen7GmuAuxClockBranch.h"
#include "ZornGen7RpmhXoClock.h"
namespace ZornGen7Clock {
class NativeCcfPrepareNode;
enum class NativePrepareOps : uint32_t {
    Unknown,MiCodePineapplePll1LucidOle,MiCodePineappleGmuRcg2Vdd,
    MiCodePineappleCxGmuAonNoPrepare,MiCodeRegisteredFixedRateNoPrepare,MiCodePineappleHubRcg2Vdd,MiCodePineappleHubDivNoPrepare,MiCodePineappleHubAonNoPrepare,MiCodePineappleHubIntNoPrepare,MiCodeGccGpuGpll0MainVdd,MiCodeGccGpuGpll0DivVdd,MiCodeGccFixedGpll0Vdd,MiCodeGccGpll0PostDivNoPrepare,MiCodeGpuSmmuBranch2,MiCodePineappleCxoBranch2,MiCodeGccDdrssGpuAxiAonNoPrepare,MiCodePineapplePll0LucidOle,MiCodePineappleXoPadRpmh,MiCodePineappleXoPadAoRpmh,MiCodePineappleBiTcxoFactorNoPrepare,MiCodeGccCpussUbwcpRcg2Vdd,MiCodeGccFixedLucidOleAoVdd
};
constexpr RcgSource nativeRcgPrepareSource(NativePrepareOps s) {
    return s==NativePrepareOps::MiCodePineappleGmuRcg2Vdd?RcgSource::MiCodeD9e81e6PineappleGmu:
        s==NativePrepareOps::MiCodePineappleHubRcg2Vdd?RcgSource::MiCodeD9e81e6PineappleHub:
        s==NativePrepareOps::MiCodeGccCpussUbwcpRcg2Vdd?RcgSource::MiCodeD9e81e6GccCpussUbwcp:RcgSource::Unknown;
}
/* Real source-registered native core state borrows,not detached counter/model
 * fixtures or pointer/query return values. Parent points to the actual native
 * binding for the core's real parent relation;NULL must be observed from that
 * cell. Source registry owns node,all state cells and concrete operation objects
 * in the same epoch and lifetime. Source ops kind must match actual registered
 * provider callback;an enum is not proof of parent preparation/owner/lease.
 */
struct ActualCcfPrepareFields {
    NativeCcfPrepareNode **parent;
    volatile uint32_t *prepare_count,*protect_count;
    const volatile uint64_t *flags,*actual_current_rate;
    const volatile bool *rpm_enabled;
    volatile uint32_t *enable_count;const volatile uint8_t *num_parents;
};
/* Canonical real native provider bindings. They contain ONLY the same actual
 * immutable map/source and live cells used by registered clock state,never
 * an operation result,success callback,detached clock model or ownership token.
 * Root pins these cells/maps/rails/epoch through all actual callbacks/faults.
 * Private synchronous IRQ leaves are newly constructed on each source callback
 * and copy returned results into its real CCF operation before destruction.
 * No stack leaf publishes this/outstanding references;hardware borrows remain
 * in root. No allocator,capacity/pool,reset-attempted or cached success replay.
 * Persistent VDD class/rail/ARC/RSC requests are explicitly NOT stackified.
 * Only nonescaping synchronous PLL/VDD prepare/unprepare wrapper results use
 * fresh call frames;their actual driver requests remain owned in real rails.
 * A fresh call is not reset/retry of a failed sequence or source-success replay.
 */
struct ActualRpmhXoBinding {ZornGen7Rpmh::NativeRpmhXoPair *pair;bool active_only;};
struct ActualPllAtomicBinding {ZornGen7RegisterConfig::Region controller;ActualPll1VoteFields vote;const volatile uint8_t *flags;PllEnableSource source;};
struct ActualRcgAtomicBinding {ZornGen7RegisterConfig::Region controller;ActualRcgEnableFields state;RcgSource source;};
struct ActualBranchAtomicBinding {ZornGen7RegisterConfig::Region controller;const volatile uint64_t *rate;BranchSource source;};
struct ActualGccAtomicBinding {ZornGen7RegisterConfig::Region controller;GccGpuBranchSource source;};
struct ActualNativeAtomicBindings {const ActualPllAtomicBinding *pll;const ActualRcgAtomicBinding *rcg;const ActualBranchAtomicBinding *branch;const ActualGccAtomicBinding *gcc;};
/* One actual PLL provider binding supplies both prepare and atomic phases.
 * Only the source config/parent view is added here;no duplicate map/vote/flags
 * actor and no cached request/result. The actual root pins both bindings and
 * the canonical VDD class/rail owners through every call and late IRQ.
 */
struct ActualPllPrepareBinding {const ActualPllAtomicBinding *atomic;ActualPll1PrepareFields fields;};
class NativeCcfPrepareNode final {
public:
    NativeCcfPrepareNode(const ActualCcfPrepareFields &,NativePrepareOps,
        const ActualPllPrepareBinding *actual_pll_prepare,const ZornGen7Rpmh::ActualClockVddFields *actual_vdd_binding,
        const ActualNativeAtomicBindings &actual_atomic_bindings,const ActualRpmhXoBinding *actual_rpmh = nullptr);
    NativeCcfPrepareNode(const NativeCcfPrepareNode &)=delete;NativeCcfPrepareNode &operator=(const NativeCcfPrepareNode &)=delete;
private:
    friend class NativeClockRegistry;friend class NativeClockRoot;
    friend class GmuClockEnable;
    friend class NativeClockCoreStateInit;
    friend class NativeCcfParentMigration;
    friend class NativeCcfPrepare;friend class NativeCcfEnable;friend class NativeCcfDisable;friend class NativeCcfUnprepare;
    const ActualCcfPrepareFields fields_;const NativePrepareOps ops_;
    const ActualPllPrepareBinding *const pll_;const ZornGen7Rpmh::ActualClockVddFields *const vdd_;
    const ActualNativeAtomicBindings atomic_;
    bool smmuBranch(bool require_parent) const;
    bool auxBranch() const;
    bool visiting_=false,protecting_=false,enabling_=false,disabling_=false,unpreparing_=false;
    const ActualRpmhXoBinding *const rpmh_; // Private appended field; all prior node field offsets stay fixed.
};
enum class CcfPrepareAssessment : uint32_t {
    InputUnavailable,IrqContextUnavailable,NeedsActualRuntimePm,
    NeedsActualPrepareOperation,NativeCallbackUnavailable,SourceReturned
};
struct CcfPrepareResult {
    CcfPrepareAssessment assessment;bool source_return_available;int32_t source_return;
    PllPrepareResult pll;ZornGen7Rpmh::ClockVddResult vdd;
};
/* Actual clk_core_prepare forward chain for concrete native PLL1/GMU-RCG VDD
 * callbacks plus exact source NULL prepare entries of cx_gmu_aon/fixed-rate.
 * Actual IORecursiveLock prepare gate provides original same-thread source
 * owner recursion;parent recursion and private
 * same-gate callbacks run under it without reacquiring/unlocking it. Standalone
 * original PLL/VDD entry remains available;no public "already held" flag or
 * lock-status success peer. Held entries verify native calling-thread ownership.
 * Source clock notifier callbacks MUST NOT reenter top-level clk APIs;provider
 * lock recursion remains native. Root owns actual lock/fault/ref lifetime.
 *
 * Source unsigned prepare_count0 alone triggers actual runtime-PM admission,
 * parent-first recursive preparation and actual concrete callback dispatch.
 * Actual rpm_enabled=true stays explicitly unavailable until genuine native
 * runtime-PM exists;false is read from real core,never assumed. Unknown provider
 * callback does not become source0. Same-operation cached callback result cannot
 * satisfy a fresh count0 prepare. Real existing count>0 follows source reference
 * charge without recalling provider,not new physical preparation authority.
 * Source CLK_SET_RATE_GATE bit0 then recursively charges protect_count only
 * through parents whose actual protect_count is0,after prepare count charge.
 * CPU counts preserve source u32 modulo behavior,never allocate or grant leases.
 *
 * Approved single-attempt retain variant propagates original actual errors and
 * stops on unavailable;already prepared parents/votes/counts/resources remain.
 * No Linux failure parent-unprepare/runtime-put/disable/unvote/reset/retry/free.
 * This prepares source lifetimes;separate concrete native atomic enable now
 * uses the same actual core bindings. No runtime-PM/registration,
 * array/bulk rate propagation/native allocator/provider/clock service instance
 * is manufactured. Build constructs/executes no tree/counter/provider fixture.
 * All callbacks are real concrete native implementations,not supplied success
 * functions/values. No target/native/API/MMIO/clock/getter/device execution.
 */
class NativeCcfPrepare final {
public:
    NativeCcfPrepare(IORecursiveLock *actual_prepare_gate,NativeCcfPrepareNode *const *actual_root);
    CcfPrepareResult prepareActual();
private:
    friend class GmuClockEnable;
    friend class NativeCcfParentMigration;
    struct Step {bool available;int32_t raw;};
    IORecursiveLock *const gate_;NativeCcfPrepareNode *const *const root_;bool attempted_=false;CcfPrepareResult result_{};
    static bool cell(const volatile void *,size_t);
    Step prepareNode(NativeCcfPrepareNode *);bool protectNode(NativeCcfPrepareNode *);Step callback(NativeCcfPrepareNode &);
};
}
#endif
