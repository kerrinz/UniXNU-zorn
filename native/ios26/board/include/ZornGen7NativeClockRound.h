/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_NATIVE_CLOCK_ROUND_H
#define ZORN_GEN7_NATIVE_CLOCK_ROUND_H
#include <stdint.h>
#include <stddef.h>
#include <IOKit/IOLocks.h>
#include "ZornGen7Rcg2Source.h"
namespace ZornGen7Clock {
/* Local HUB extension preserves actual source identities:read-only divider
 *0x942c and enable-only AON0x93e8/INT0x9148. No register write for divider and
 * no disable callback for AON/INT. Fixed/native parent rates are not supplied;
 * actual GCC provider/registration/owner lifetime remains required.
 */
class NativeClockRound;class HubReadOnlyDivider;class NativeClockRegistry;class NativeClockRateNode;
/* Actual native consumer/storage projection of source clk_user min/max list.
 * Registration/ownership of these genuine native objects remains with root;
 * no list/user/clock/provider fixture or instance is constructed by the build.
 */
struct NativeClockRateUser {NativeClockRateUser *next;uint64_t min_rate,max_rate;};
struct NativePllVcoRange {uint64_t min_rate,max_rate;};
enum class NativeRateOps : uint32_t {Unknown,MiCodePineappleGmuRcg2,MiCodePineapplePll1LucidOle,MiCodePineappleCxGmuAon,MiCodeRegisteredFixedRate,MiCodePineappleHubRcg2,MiCodePineappleHubReadOnlyDiv,MiCodePineappleHubAon,MiCodePineappleHubCxInt,MiCodeGccGpuGpll0Main,MiCodeGccGpuGpll0Div,MiCodeGccFixedGpll0,MiCodeGccGpll0PostDiv,MiCodeGpuSmmuBranch2,MiCodePineappleCxoBranch2,MiCodeGccDdrssGpuAxiAon,MiCodePineapplePll0LucidOle,MiCodePineappleXoPadRpmh,MiCodePineappleBiTcxoFactor,MiCodeGccCpussUbwcpRcg2,MiCodeGccFixedGpll0Ao,MiCodeGccFixedGpll1Ao,MiCodeGccFixedGpll3Ao,MiCodeGccFixedGpll4Ao,MiCodeGccFixedGpll6Ao};

constexpr bool nativeAoFixedPll(NativeRateOps s) {return s==NativeRateOps::MiCodeGccFixedGpll0Ao || s==NativeRateOps::MiCodeGccFixedGpll1Ao || s==NativeRateOps::MiCodeGccFixedGpll3Ao || s==NativeRateOps::MiCodeGccFixedGpll4Ao || s==NativeRateOps::MiCodeGccFixedGpll6Ao;}
constexpr uint32_t nativePllBase(NativeRateOps s) {
    switch(s) {
    case NativeRateOps::MiCodeGccFixedGpll0Ao:return 0x0u;
    case NativeRateOps::MiCodeGccFixedGpll1Ao:return 0x1000u;
    case NativeRateOps::MiCodeGccFixedGpll3Ao:return 0x3000u;
    case NativeRateOps::MiCodeGccFixedGpll4Ao:return 0x4000u;
    case NativeRateOps::MiCodeGccFixedGpll6Ao:return 0x6000u;

    case NativeRateOps::MiCodePineapplePll1LucidOle:return 0x1000u;
    case NativeRateOps::MiCodePineapplePll0LucidOle:
    case NativeRateOps::MiCodeGccFixedGpll0:return 0u;
    default:return UINT32_MAX;
    }
}
constexpr RcgSource nativeRcgSource(NativeRateOps s) {
    return s==NativeRateOps::MiCodePineappleGmuRcg2?RcgSource::MiCodeD9e81e6PineappleGmu:
        s==NativeRateOps::MiCodePineappleHubRcg2?RcgSource::MiCodeD9e81e6PineappleHub:
        s==NativeRateOps::MiCodeGccCpussUbwcpRcg2?RcgSource::MiCodeD9e81e6GccCpussUbwcp:RcgSource::Unknown;
}
constexpr bool nativeRcg(NativeRateOps s) {return nativeRcgSource(s)!=RcgSource::Unknown;}
struct ActualClockRoundFields {
    IORecursiveLock *prepare_gate;
    const volatile uint64_t *rate,*flags,*min_rate,*max_rate;
    NativeClockRateUser *const *users;
    NativeClockRound **parent;
    const volatile uint8_t *num_parents;const volatile uint32_t *protect_count;
    NativeClockRound *const *parents_by_index;size_t parents_capacity;
    const volatile uint64_t *pll_min_supported;
    const NativePllVcoRange *const *pll_vco;const volatile size_t *num_vco;size_t vco_capacity;
};
enum class ClockRoundAssessment : uint32_t {InputUnavailable,IrqContextUnavailable,SourceReturned};
struct ClockRoundResult {
    ClockRoundAssessment assessment;bool source_return_available;int32_t source_return;
    bool rounded_rate_available;uint64_t rounded_rate,best_parent_rate;
    bool wrapped_parent_return_available;int32_t wrapped_parent_return;
    bool provider_callback_bits_available;uint64_t provider_callback_bits;
};
/* Real CCF provider round-data producer:actual core+consumer boundaries,source
 * clamp/protection,GMU-RCG CEIL/parent selection+rate derivation,real PLL16bit
 * alpha/kHz/VCO rounding,and fixed/AON source pass-through behavior. Direct
 * native computations consume actual source-registered state/parent objects;
 * no supplied successful round/set-rate/provider/getter values or model.
 * Supported source rows/map/VCO layout are not selected K80 targets/geometry.
 * Missing cells/unknown providers stay unavailable;actual NULL parent follows
 * source rules. Actual native parent relationships/consumer/VCO/rate/flags and
 * same-gate registration/ref/lifetime must already exist under real root.
 *
 * RCG calls actual parent core-round computation;clk_hw_round_rate's source
 * nonzero-int-return->0 wrapper is preserved WITH original parent return kept
 * separately,never dropping it or inventing success from unknown computation.
 * PLL callback u64/long bits are kept if signed callback rejection occurs.
 * This produces source rounding data only,NOT clk_set_rate execution/success,
 * physical frequency/clock-prepared/voltage/owner/lease/stop/GPU qualification.
 *
 * Source callbacks can round repeatedly during one real CCF set-rate traversal;
 * pure computations are recomputed from live state under same actual gate,no
 * previous success replay/cache. Private held-gate entry is only for future
 * concrete NativeCcfSetRate friend,not a supplied already-held bool. No public
 * parent/address/object accessor;computed best parent remains private.
 * Consumer exclusive protection/nuke,calc-new/subtree/hardware set/recalc/pre-
 * post/notifier/native PM and GMU/HUB caller still require implementation.
 * Build runs no numerical clock/request/provider/tree/consumer/VCO fixture,
 * no native/API/clock/getter/MMIO/callback/device execution or runtime selection.
 */
class NativeClockRound final {
public:
    NativeClockRound(const ActualClockRoundFields &,NativeRateOps,HubReadOnlyDivider *actual_divider);
    ClockRoundResult roundActual(uint64_t actual_requested_rate);
private:
    friend class NativeClockRegistry;friend class NativeClockRoot;
    friend class NativeCcfSetRate;friend class NativeCcfParentMigration;
    const ActualClockRoundFields fields_;const NativeRateOps ops_;bool visiting_=false;
    NativeClockRound *last_best_parent_=nullptr;
    HubReadOnlyDivider *const divider_;
    NativeClockRegistry *registry_=nullptr;NativeClockRateNode *core_=nullptr; // Actual factory-bound native identity,not a supplied getter result.
    static bool cell(const volatile void *,size_t);static bool span(const void *,size_t,size_t,size_t);
    bool boundaries(uint64_t &,uint64_t &) const;bool effectiveRate(uint64_t &) const;
    ClockRoundResult roundWithActualHeldGate(IORecursiveLock *,uint64_t);
    ClockRoundResult roundCore(IORecursiveLock *,uint64_t,bool,uint64_t,uint64_t);
};
}
#endif
