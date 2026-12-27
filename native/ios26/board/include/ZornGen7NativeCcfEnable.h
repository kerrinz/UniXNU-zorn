/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_NATIVE_CCF_ENABLE_H
#define ZORN_GEN7_NATIVE_CCF_ENABLE_H
#include "ZornGen7NativeCcfPrepare.h"
#include <IOKit/IOLocks.h>
namespace ZornGen7Clock {
enum class CcfEnableAssessment : uint32_t {
    InputUnavailable,NeedsActualEnableOperation,NativeCallbackUnavailable,SourceReturned
};
struct CcfEnableResult {
    CcfEnableAssessment assessment;bool source_return_available;int32_t source_return;
    PllEnableResult pll;RcgEnableResult rcg;BranchEnableResult branch;GccBranchResult gcc;
};
/* Actual source clk_core_enable parent-first forward lifetime under a genuine
 * native IRQ-save IOSimpleLock,not a supplied IRQ state/lock-held success flag.
 * Same source-registered native core/parent/ops/count bindings as preparation.
 * Actual prepare_count0 keeps source -ESHUTDOWN108 before parent/callback;
 * enable_count0 recurses parent then concrete source-specific atomic callback;
 * only returned0 charges actual u32 enable_count. Existing nonzero counts take
 * source reference-only path,not proof fresh hardware enable/owner/lease exists.
 * Actual source PLL ENABLE_IN_PREPARE bypasses inner callback exactly;missing
 * flags never mean false/true. Fixed-rate has source NULL enable,no fake stub.
 * Unknown providers/cached prior count0 callback success are not accepted.
 *
 * Leaf private atomic entries require actual masked IRQ. Same selected Darwin
 * delay source reaches machine_delay_until when interrupts/preemption disabled,
 * so the real native locked callback has no sleeping delay/completion/provider
 * call. Poll counts/rate-derived bounds are original source,not a new deadline
 * or proof of short IRQ hold,wall time/watchdog/clock readiness. Native root must
 * prove actual rate/input/lock/owner lifetime and callback reentrancy/hold-time
 * feasibility. No alternate scheduler/rate/IRQ-route policy chosen here.
 *
 * Approved failure-retain variant propagates raw child errors/unknown outcome,
 * retaining actual already enabled parents/counts/partial clock/resources;no
 * Linux failure parent-disable/unprepare/unvote/reset/free/retry. Actual native
 * saved interrupt state is restored on every returning path. Prepare lock and
 * atomic enable lock are real different source duties,not hardware leases.
 * This supplies concrete callback/counter chain,not a registered native service,
 * runtime-PM/rate propagation/bulk/provider/complete clock or GPU instance.
 * Build creates/executes no node/tree/counter/IRQ/provider/model/fixture.
 * No target/native/API/clock/getter/MMIO/callback/device execution or selection.
 */
/* IRQ callbacks now construct fresh synchronous leaves from canonical real
 * provider bindings per actual count0 occurrence. All resource borrows remain
 * pinned in native root;returned state copies into this real CCF operation.
 * No heap/pool/fixed capacity,reset of attempted state or old success reuse.
 * Other VDD/ARC/RSC and rate callback lifetimes remain separate requirements.
 */
class NativeCcfEnable final {
public:
    NativeCcfEnable(IOSimpleLock *actual_enable_lock,NativeCcfPrepareNode *const *actual_root);
    CcfEnableResult enableActual();
private:
    friend class GmuClockEnable;
    friend class NativeCcfParentMigration;
    struct Step {bool available;int32_t raw;};
    IOSimpleLock *const lock_;NativeCcfPrepareNode *const *const root_;bool attempted_=false;CcfEnableResult result_{};
    static bool cell(const volatile void *,size_t);Step enableNode(NativeCcfPrepareNode *);Step callback(NativeCcfPrepareNode &);
};
}
#endif
