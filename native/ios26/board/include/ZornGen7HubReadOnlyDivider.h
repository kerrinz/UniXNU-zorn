/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_HUB_READ_ONLY_DIVIDER_H
#define ZORN_GEN7_HUB_READ_ONLY_DIVIDER_H
#include "ZornGen7RegisterConfig.h"
#include <IOKit/IOLocks.h>
namespace ZornGen7Clock {
enum class DividerReadAssessment : uint32_t {InputUnavailable,NeedsActualRegmapDevicePm,ActualReadReturned};
struct DividerReadResult {DividerReadAssessment assessment;bool source_value_available;uint32_t source_value;};
/* Actual gpu_cc_hub_div_clk_src div_round_ro_rate source read prefix under
 * genuine held CCF prepare gate. Logical GPUCC byte0x942c shift0/width4 are
 * pinned source metadata,not selected route or mapping rights. Regmap DEVICE
 * pm_runtime_enabled is separate actual native state from clock CORE PM;
 * source checks it before register read and again in put. True/unknown waits
 * for genuine native runtime-PM,never assumedfalse or synthetic source errno.
 * Source MMIO has no fabricated regmap status0;after returned read,real val&15
 * is available for source division. Repeated actual round calls reread state,
 * not cached read-success replay. No public register/value/address getter.
 * No model/clock/provider instance or native/API/PM/MMIO/getter/device execution.
 */
class HubReadOnlyDivider final {
public:
    HubReadOnlyDivider(IORecursiveLock *actual_prepare_gate,const ZornGen7RegisterConfig::Region &,
        const volatile bool *actual_regmap_device_runtime_pm_enabled);
private:
    friend class NativeClockRound;friend class NativeCcfSetRate;
    IORecursiveLock *const gate_;const ZornGen7RegisterConfig::Region gpucc_;
    const volatile bool *const device_pm_enabled_;DividerReadResult last_{};
    DividerReadResult readWithActualHeldGate(IORecursiveLock *);
};
}
#endif
