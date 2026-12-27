/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_NATIVE_CLOCK_CORE_STATE_INIT_H
#define ZORN_GEN7_NATIVE_CLOCK_CORE_STATE_INIT_H
#include "ZornGen7NativeCcfParentMigration.h"
namespace ZornGen7Clock {
struct ActualClockCoreInitState {
    NativeClockRateNode *const *core;
    volatile bool *boot_enabled,*need_sync;
    const volatile bool *provider_has_sync_state;
};
enum class CoreStateInitAssessment : uint32_t {InputUnavailable,IrqContextUnavailable,NeedsActualRuntimePm,RecalcRetained,BootStateRetained,CriticalRetained,HoldRetained,RateBootAndHoldTailReturned,MetadataRetained};
struct CoreStateInitResult {
    CoreStateInitAssessment assessment;bool tail_returned,rate_and_req_published,boot_enabled_published,need_sync_published;
    bool lower_return_available;int32_t lower_return;
    ClockRecalcResult recalc;ParentMigrationResult critical,hold;
};
/* Exact __clk_core_init accuracy/phase/duty -> rate/req_rate -> boot_enabled
 * -> critical -> hold tail. Real parent selection/topology/name uniqueness/
 * optional source init PREFIX must precede this operation under the same native
 * registry epoch. Tail does NOT publish registration success,ref1,hw core/name
 * lookup or a complete owner. Orphan reparent/ref/publication remain afterward.
 * Owned CPU core cells are not a clock/provider fixture or hardware lease.
 *
 * Source recalc callback receives actual parent's EFFECTIVE core rate;source
 * NULL recalc instead copies actual parent's CACHED rate. Observed NULL parent
 * follows source0 cache semantics only,not missing external-provider success.
 * boot-enabled consumes actual PLL MODE+OPMODE,RCG ROOT_OFF or source branch
 * enable bits;exact NULL callback types use actual enable_count before PM.
 * No status/frequency/provider values supplied by caller and no public getter.
 * Actual core runtime-PM=true is unavailable,not fabricated disabled/false.
 *
 * Exact flag11 critical first prepare then IRQ-locked enable. Hold consumes
 * real need_sync/boot_enabled/orphan/provider-sync-state/flag14 in source short-
 * circuit order. Provider-sync metadata means actual native sync callback
 * presence,NOT power/security/owner or stop rights;unknown is not defaultfalse.
 * Only genuinely completed prepare+enable publishes need_sync=true. Approved
 * retain variant stops original ignored failure without cleanup/false-success,
 * preserving actual lower result/counts/votes/cache/boot state. No Linux failure
 * unprepare/unlink/reset/free/retry or new critical/hold/power/stop policy.
 *
 * Fresh real provider operations must exist before atomic enable;no allocation
 * under IRQ gate and no reusable old callback success invented. Native registry/
 * factory/real PM/actual K80 mapping,rail,security,fault/ref lifetime remain.
 * No class/provider/clock/core/model instance,API/native/allocator/getter/MMIO/
 * callback/clock/device execution or runtime selection in build;no log/wire.
 */
class NativeClockCoreStateInit final {
public:
    NativeClockCoreStateInit(const ActualClockCoreInitState &,const ActualClockParentFramework &);
    CoreStateInitResult initializeActual();
private:
    friend class NativeClockRegistry;
    const ActualClockCoreInitState state_;const ActualClockParentFramework framework_;bool attempted_=false;CoreStateInitResult result_{};
    static bool cell(const volatile void *,size_t);
    bool enabled(NativeClockRateNode &,bool &);bool read(const ZornGen7RegisterConfig::Region &,uint32_t,uint32_t &) const;
    struct DutyPath {NativeClockRateNode *core;const DutyPath *previous;};
    bool accuracy(NativeClockRateNode &);bool metadata(NativeClockRateNode &);bool duty(NativeClockRateNode &,const DutyPath *);
    bool holdState(NativeClockRateNode &,NativeCcfParentMigration &);void lower(const ParentMigrationResult &);
};
}
#endif
