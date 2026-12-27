/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_INITIAL_CLOCK_CALLER_H
#define ZORN_GEN7_INITIAL_CLOCK_CALLER_H
#include "ZornGen7NativeCcfParentMigration.h"
#include "ZornGen7NativeCcfBulk.h"
#include "ZornGen7InitialCxRdpm.h"
namespace ZornGen7Hfi {class AxiBandwidthRequest;}
namespace ZornGen7ColdBoot {class HwschedRunningBandwidthBackend;}
namespace ZornGen7Clock {
/* Actual native clock-array registration borrows,name includes its real NUL
 * in owned byte extent. A nullable consumer CELL reflects the source clk entry,
 * including actual source-filtered NULL,not a manufactured absent provider.
 * Lifecycle cell belongs to the SAME entry/consumer/registry epoch;each actual
 * named call constructs a fresh synchronous setter from that real consumer.
 * No array/name/clock/provider/model instance is built or queried by compile.
 */
class NativeGmuClockEntry final {
public:
    NativeGmuClockEntry(const char *actual_registered_id,size_t actual_id_bytes,
        ActualClockRateConsumer *const *actual_nullable_consumer,
        NativeCcfPrepareNode *const *actual_nullable_lifecycle);
private:
    friend class GmuClockEnable;
    const char *const id_;const size_t id_bytes_;
    ActualClockRateConsumer *const *const consumer_;NativeCcfPrepareNode *const *const lifecycle_;
};
struct ActualInitialClockFields {
    IORecursiveLock *startup_gate;
    const volatile int32_t *num_clocks;
    NativeGmuClockEntry *const *entries;size_t entries_capacity;
    const volatile uint64_t *hub_frequency;volatile uint32_t *device_state;
};
struct NamedClockResult {bool source_return_available;int32_t source_return;RateApplicationResult rate;};
enum class GmuClockEnableAssessment : uint32_t {
    InputUnavailable,IrqContextUnavailable,RdpmUnavailable,GmuRateRetained,HubRateRetained,
    ArrayBindingUnavailable,BulkRetained,SourceReturned
};
struct GmuClockEnableResult {
    GmuClockEnableAssessment assessment;bool source_return_available;int32_t source_return;
    bool state_published;InitialCxRdpmResult rdpm;NamedClockResult gmu,hub;CcfBulkResult bulk;
};
/* Real gen7_gmu_enable_clks forward caller,not a selected coldboot backend.
 * Existing InitialCxRdpm consumes actual freqs[level]/1000 then helper /1000
 * before named GMU rate. Source freq is reread for setter;actual u64 HUB rate
 * is consumed BEFORE optional lookup. First exact bytewise name match wins,
 * no dedup,empty/observed NULL array or matched actual NULL consumer returns
 * original -ENODEV. Missing cells/byte extent stay unavailable,never absent0.
 * Only real HUB -ENODEV is nonfatal;unknown/full setter failure stops forward.
 *
 * Genuine native entries/count/order/nullable core cells must be identical to
 * actual bulk slots,real prepare/enable gates and fresh same-consumer setter.
 * Source successful registration admits nonnegative count/nonnull core for a
 * nonnull clock consumer. No fake NULL core success or native clock getter.
 * All prepare entries THEN all enable entries must actually return source0;
 * only then actual uint32 device state receives source AWARE0x20 and caller0.
 * Software state/clock return is not physical power/owner/stop/GPU evidence.
 *
 * Source Gen7.9.1 HWSCHED firstboot calls level GMU_MAX_PWRLEVELS-1 (source2-1),
 * distinct from later HWSCHED gmu_clock_set_rate freqs[0]. This generic source
 * level argument is borrowed from actual caller,not selected K80 performance
 * policy. Actual frequency/clock table,hub rate,optional membership and QDSS
 * filtering come from genuine source registration,never another board/default.
 * Real present HUB requires its own concrete source controller/parents;this
 * code does not relabel GMU-RCG/PLL as HUB or assume HUB absent to finish.
 *
 * Whole actual startup gate owns/pins array/frequency/device state while CCF
 * internally holds actual prepare/enable gates. Bounds/locks/field identity
 * cannot confer map/rail/security/owner/ref/lease rights. Actual registry and
 * fresh repeatable operation factory/PM(true)/lifetime/root still required.
 * One attempt;all actual partial RDPM/rate/count/state/resources retain on
 * error/unavailable,no Linux cleanup/reset/retry/free or new stop/power policy.
 * No runtime/backend selection or native/API/clock/getter/allocator/MMIO/
 * callback/provider/array/model/device execution in build;no wire/log changes.
 */
class GmuClockEnable final {
public:
    GmuClockEnable(const ActualInitialClockFields &,const ActualInitialCxRdpmFields &,
        uint32_t actual_source_level,const ActualCcfBulkFields &,const ActualClockParentFramework &);
    GmuClockEnableResult run();
    const GmuClockEnableResult &runActual();
private:
    friend class ZornGen7Hfi::AxiBandwidthRequest;
    friend class ZornGen7ColdBoot::HwschedRunningBandwidthBackend;
    const ActualInitialClockFields fields_;InitialCxRdpm rdpm_;
    const ActualCcfBulkFields &bulk_;const ActualClockParentFramework &framework_;
    bool attempted_=false;GmuClockEnableResult result_{};
    alignas(NativeCcfSetRate) uint8_t gmuSetterStorage_[sizeof(NativeCcfSetRate)];
    alignas(NativeCcfSetRate) uint8_t hubSetterStorage_[sizeof(NativeCcfSetRate)];
    alignas(NativeCcfBulk) uint8_t bulkStorage_[sizeof(NativeCcfBulk)];
    static bool cell(const volatile void *,size_t);static bool span(const void *,size_t,size_t,size_t);
    bool name(const NativeGmuClockEntry &,const char (&)[8],bool &) const;
    bool binding(const NativeGmuClockEntry &,const NativeCcfBulkSlot &) const;
    bool bulkBinding() const;void setNamed(const char (&)[8],uint64_t,NamedClockResult &);
    void returned(int32_t);
};
}
#endif
