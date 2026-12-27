/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_NATIVE_CLOCK_RECALC_H
#define ZORN_GEN7_NATIVE_CLOCK_RECALC_H
#include "ZornGen7NativeClockRound.h"
#include "ZornGen7RegisterConfig.h"
namespace ZornGen7Clock {
/* gpucc is the historical field name;GCC source kinds must borrow their
 * actual GCC controller region here,never a GPUCC window alias. */
struct ActualClockRecalcFields {
    IORecursiveLock *prepare_gate;ZornGen7RegisterConfig::Region gpucc;
    const volatile bool *rpm_enabled;const volatile uint32_t *prepare_count;
    volatile uint64_t *rcg_current_frequency;
    const volatile uint64_t *fixed_rate;
};
enum class ClockRecalcAssessment : uint32_t {
    InputUnavailable,IrqContextUnavailable,NeedsActualRuntimePm,
    SourcePassthroughValue,SourceFixedValue,SourcePllRegisterValue,
    SourceRcgSafeCachedValue,SourceRcgRegisterValue,SourceHubDividerRegisterValue,SourceGccPostDividerRegisterValue,SourceXoDividedValue
};
struct ClockRecalcResult {
    ClockRecalcAssessment assessment;bool source_value_available;uint64_t source_value;
    bool current_frequency_store_returned,source_cxo_software_fallback;
};
/* Real clk_recalc provider dispatch for supported source clocks,not an expected
 * rate/parent/provider success argument. Parent rate is the actual source CCF
 * traversal operand. Genuine same native source registration/rate/count/GPUCC
 * map/power/security/lock/fault/clock lifetimes remain mandatory real root data.
 * Native projections are not Linux layouts,geometry or physical owner rights.
 *
 * AON no-recalc callback returns original parent operand without a runtime-PM
 * call. Fixed/PLL/RCG callbacks first require actual rpm_enabled=false;true stays
 * unavailable pending genuine native runtime-PM,not a fabricated parent-rate
 * fallback. PLL reads actual Llow16/ALPHA and applies source16bit/kHz arithmetic.
 * RCG reads actual CFG,actual prepare_count;only if prepared calls real CMD
 * ROOT_OFF is_enabled. Original short-circuit/safe-config cache and source
 * software cxo_f.freq fallback stay distinct from register-derived output.
 * Source19.2MHz cache fallback is supported source metadata,never measured or
 * chosen K80 XO/clock/rate/power policy. Actual current-frequency0 publication
 * order is retained. Source MND0 touches no M/N/D or mode arithmetic.
 *
 * Repeated actual recalc calls re-read genuine live state under actual prepare
 * gate,not cached old success or MMIO retry. Private held-gate entry is only
 * future concrete NativeCcfSetRate integration,no supplied lock-held bool.
 * Native MMIO/nonreturn has no invented regmap errno/status/ACK. Source getter
 * output/cache/store/number checks never imply physical frequency/clock ready,
 * owner/lease/mapping/power/stop authority or complete CCF/set-rate/GPU proof.
 * No supplied recalc callback/results,allocator/clock object getter/provider
 * instance/descriptor/model built. No target/native/API/MMIO/clock/getter/
 * callback/provider/tree/fixture/device execution or runtime selection.
 */
class NativeClockRecalc final {
public:
    NativeClockRecalc(const ActualClockRecalcFields &,NativeRateOps);
    ClockRecalcResult recalcActual(uint64_t actual_parent_rate);
private:
    friend class NativeClockRegistry;
    friend class NativeCcfSetRate;
    friend class NativeClockCoreStateInit;friend class NativeCcfParentMigration;
    const ActualClockRecalcFields fields_;const NativeRateOps ops_;
    static bool cell(const volatile void *,size_t);bool fits(uint32_t) const;uint32_t read(uint32_t) const;
    ClockRecalcResult recalcWithActualHeldGate(IORecursiveLock *,uint64_t);
};
}
#endif
