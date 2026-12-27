/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_INITIAL_CX_RDPM_H
#define ZORN_GEN7_INITIAL_CX_RDPM_H
#include <stdint.h>
#include <stddef.h>
#include <IOKit/IOLocks.h>
namespace ZornGen7Hfi {class AxiBandwidthRequest;}
namespace ZornGen7ColdBoot {class HwschedRunningBandwidthBackend;}
namespace ZornGen7Clock {
struct ActualInitialCxRdpmFields {
    const volatile uint32_t *gmu_frequencies;size_t frequency_array_capacity;
    volatile void *const *rdpm_cx_mapping;
    const volatile uint64_t *rdpm_cx_mapping_bytes;
};
enum class InitialCxRdpmAssessment : uint32_t {
    InputUnavailable,IrqContextUnavailable,ObservedNullMappingSourceSkip,NativeStoreReturned
};
struct InitialCxRdpmResult {
    InitialCxRdpmAssessment assessment;bool source_step_returned,actual_frequency_available;
    uint32_t actual_frequency_hz;
};
/* Actual gen7_gmu_enable_clks initial CX RDPM step,BEFORE GMU/HUB set-rate and
 * bulk prepare/enable. Exact453d caller reads freqs[level]/1000,then genuine
 * void gen7_rdpm_cx_freq_update divides its u32 argument by1000 again and stores
 * at source byte offset0xf14 followed by wmb. Source Hz->kHz->MHz integer units
 * preserved;no post-HFI clock ACK or CPU QoS compatibility decision is reused.
 * Table/level are genuine actual registered GMU data/caller argument,not chosen
 * fallback/min/max/bin/K80 performance values. Actual source array capacity is
 * native owned storage,not a guessed hardware geometry or public descriptor.
 *
 * Frequency argument is consumed BEFORE optional map check,as actual caller
 * does. Missing map CELL is unavailable;observed actual NULL mapping follows
 * source void skip,not proof absent resource or a successful mapping/provider.
 * Present pointer must be genuine owned/powered same-epoch native mapping of
 * the logical rdpm_cx resource base with actual native byte extent. Native root
 * supplies source registration/clock table/map/rail/security/lock/fault/ref
 * lifetime;integer span/offset checks cannot establish any hardware rights.
 *
 * Actual native relaxed store then full store ordering barrier;void helper has
 * no fabricated integer errno/ACK/clock-applied result. Nonreturning IO has no
 * invented status. Observed store/NULL skip is only this source step,not physical
 * frequency/CCF prepared/full clocks/HFI/owner/lease/stop/GPU qualification.
 * No setter/provider/owner success callback,allocator/getter/map/native service
 * instance constructed. One normal startup attempt;retain all actual resources
 * on any unavailable/error. No reset/unvote/free/retry or wire/log change.
 * No API/native/clock/getter/MMIO/provider/model/device execution in build.
 */
class InitialCxRdpm final {
public:
    InitialCxRdpm(const ActualInitialCxRdpmFields &,uint32_t actual_source_level);
    InitialCxRdpmResult run();
private:
    friend class GmuClockEnable;friend class ZornGen7Hfi::AxiBandwidthRequest;
    friend class ZornGen7ColdBoot::HwschedRunningBandwidthBackend;
    static InitialCxRdpmResult reportFrequency(const ActualInitialCxRdpmFields &,uint32_t actual_source_hz);
    static InitialCxRdpmResult reportFromActualGmuScale(const ActualInitialCxRdpmFields &,uint32_t actual_source_hz,IORecursiveLock *actual_startup_gate);
    const ActualInitialCxRdpmFields fields_;const uint32_t level_;bool attempted_=false;InitialCxRdpmResult result_{};
    static bool cell(const volatile void *,size_t);
};
}
#endif
