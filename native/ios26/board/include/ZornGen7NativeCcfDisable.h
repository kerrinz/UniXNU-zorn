/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_NATIVE_CCF_DISABLE_H
#define ZORN_GEN7_NATIVE_CCF_DISABLE_H
#include "ZornGen7NativeCcfPrepare.h"
namespace ZornGen7Clock {
enum class CcfDisableAssessment : uint32_t {InputUnavailable,NativeCallbackUnavailable,SourceVoidReturned};
struct CcfDisableResult {CcfDisableAssessment assessment;bool source_void_returned;PllDisableResult pll;RcgDisableResult rcg;GccBranchResult gcc;};
/* Exact normal clk_core_disable under real shared IRQ-save enable gate.
 * Source count0/last-critical WARN no-op preserved;u32 decrement precedes
 * callback,then actual parent recursion only on count reaching0. AON/fixed
 * source ops has NULL disable. PLL/RCG callbacks are concrete new native
 * operations,not successful peers. Partial count0/clock state is retained on
 * actual lower error/unknown;no invented void-wrapper errno0,parent release,
 * physical-off/lease/stop evidence or failure unwind. This normal dependency
 * supports source parent migration,not any authorization to stop GPU masters.
 * Fresh operations/source node/actual counts/gate/maps/rails/parent/IRQ/fault
 * lifetimes and hold-time admission are native root obligations. No build-time
 * model/clock/node/provider fixture,native/API/IRQ/MMIO/device execution.
 */
/* Canonical enable/disable share actual binding identity,not paired one-shot
 * objects that become exhausted. Fresh stack leaf only,with trivial destructor
 * and no escaping callback/pending reference;raw result is copied before return.
 * No allocation or hardware/resource cleanup is performed by object lifetime.
 */
class NativeCcfDisable final {
public:
    NativeCcfDisable(IOSimpleLock *actual_enable_lock,NativeCcfPrepareNode *const *actual_root);CcfDisableResult disableActual();
private:
    friend class NativeCcfParentMigration;
    IOSimpleLock *const lock_;NativeCcfPrepareNode *const *const root_;bool attempted_=false;CcfDisableResult result_{};
    static bool cell(const volatile void *,size_t);bool disableNode(NativeCcfPrepareNode *);bool callback(NativeCcfPrepareNode &);
};
}
#endif
