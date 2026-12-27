/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_GMU_PLL1_DISABLE_H
#define ZORN_GEN7_GMU_PLL1_DISABLE_H
#include "ZornGen7GmuPll1Enable.h"
#include <IOKit/IOLocks.h>
namespace ZornGen7Clock {
enum class PllDisableAssessment : uint32_t {InputUnavailable,IrqContextUnavailable,NeedsActualVoteFields,SourceVoidReturned};
struct PllDisableResult {
    PllDisableAssessment assessment;bool source_void_returned;
    bool vote_update_returned,output_clear_returned,standby_store_returned,normal_reset_update_returned;
};
/* Exact normal LUCID_OLE/EVO disable(reset=false). Outer disable runs inner
 * only when actual ENABLE_IN_PREPARE is clear;unprepare runs it only when set.
 * Inner USER_CTL VOTE_RUN selects genuine registered enable-reg/mask/inversion
 * unvote;otherwise OUTCTRL clear,STANDBY store and actual DISABLE_TO_OFF reset
 * follow original order. This is source NORMAL lifecycle,not failure cleanup
 * or newly selected reset/stop/power policy. No reset=true variant is chosen.
 * Source void return is only step completion,not errno0 or measured clock-off.
 * Actual GPUCC map/power/parent/rail/owner/lifetime and same CCF context remain
 * mandatory. Private atomic entry is called only by native CCF disable under
 * its IRQ-save gate;normal unprepare verifies genuine IORecursiveLock owner.
 * Fresh synchronous leaf per actual CCF callback;no cached success replay.
 * Actual root retains hardware borrows;CCF copies returned state before leaf
 * destruction. No asynchronous reference or destructor cleanup is installed.
 * No native/API/MMIO/disable/clock/provider/model/device execution in build.
 */
class GmuPll1Disable final {
public:
    GmuPll1Disable(const ZornGen7RegisterConfig::Region &,const ActualPll1VoteFields &,const volatile uint8_t *actual_flags,PllEnableSource);
    PllDisableResult disableActual();
private:
    friend class NativeCcfDisable;friend class NativeCcfUnprepare;
    const ZornGen7RegisterConfig::Region gpucc_;const ActualPll1VoteFields vote_;const volatile uint8_t *const flags_;const PllEnableSource source_;
    bool attempted_=false;PllDisableResult result_{};
    PllDisableResult disableUnderActualHeldEnableGate();PllDisableResult unprepareWithActualHeldGate(IORecursiveLock *);
    PllDisableResult run(bool unprepare,bool native_atomic);bool inner(uint8_t);
    static bool cell(const volatile void *,size_t);bool fits(uint32_t) const;uint32_t read(uint32_t);void write(uint32_t,uint32_t);void update(uint32_t,uint32_t,uint32_t);
};
}
#endif
