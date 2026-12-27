/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7NativeCcfBulk.h"
namespace ZornGen7Clock {
NativeCcfBulkSlot::NativeCcfBulkSlot(IORecursiveLock *prepare_gate,IOSimpleLock *enable_lock,
    NativeCcfPrepareNode *const *core):prepare_gate_(prepare_gate),enable_gate_(enable_lock),core_(core){}
NativeCcfBulk::NativeCcfBulk(const ActualCcfBulkFields &fields):fields_(fields){}
bool NativeCcfBulk::cell(const volatile void *p,size_t width)
{const uintptr_t at=reinterpret_cast<uintptr_t>(p);return at && !(at&(width-1u)) && at<=UINTPTR_MAX-(width-1u);}
bool NativeCcfBulk::span(const void *p,size_t n,size_t width,size_t alignment)
{const uintptr_t at=reinterpret_cast<uintptr_t>(p);return at && !(at&(alignment-1u)) && n && n<=SIZE_MAX/width && n*width-1u<=UINTPTR_MAX-at;}
int32_t NativeCcfBulk::admittedCount() const
{
    const auto &f = fields_;
    if (!cell(f.num_clocks, alignof(int32_t)))
        return -1;
    const int32_t count = __atomic_load_n(f.num_clocks, __ATOMIC_RELAXED);
    if (count > 0 && (size_t(count) > f.slots_capacity ||
        !span(f.slots, size_t(count), sizeof(NativeCcfBulkSlot), alignof(NativeCcfBulkSlot))))
        return -1;
    return count;
}
void NativeCcfBulk::returned(int32_t raw)
{result_.assessment=CcfBulkAssessment::SourceReturned;result_.source_return_available=true;result_.source_return=raw;}
CcfBulkResult NativeCcfBulk::prepareEnableActual()
{
    if (release_attempted_) return {};
    if (attempted_) return result_;attempted_=true;
    const auto &f=fields_;
    const int32_t n=admittedCount();
    if (n<0) return result_; // Actual successful source GMU probe admission,not manufactured negative-private input errno.
    if (n==0) {returned(0);return result_;} // Genuine observed empty source count only.
    for (uint32_t i=0;i<uint32_t(n);++i) {
        const auto &slot=f.slots[i];NativeCcfPrepare fresh(slot.prepare_gate_,slot.core_);
        result_.prepare=fresh.prepareActual();
        if (!result_.prepare.source_return_available) {result_.assessment=CcfBulkAssessment::NativePrepareUnavailable;return result_;}
        if (result_.prepare.source_return) {returned(result_.prepare.source_return);return result_;}
        result_.prepare_entries_returned=int32_t(i+1u);
    }
    for (uint32_t i=0;i<uint32_t(n);++i) {
        const auto &slot=f.slots[i];NativeCcfEnable fresh(slot.enable_gate_,slot.core_);
        result_.enable=fresh.enableActual();
        if (!result_.enable.source_return_available) {result_.assessment=CcfBulkAssessment::NativeEnableUnavailable;return result_;}
        if (result_.enable.source_return) {returned(result_.enable.source_return);return result_;}
        result_.enable_entries_returned=int32_t(i+1u);
    }
    returned(0);return result_;
}

CcfBulkReleaseResult NativeCcfBulk::disableUnprepareActual()
{
    CcfBulkReleaseResult release{};
    constexpr uint64_t aif = (uint64_t(1) << 6) | (uint64_t(1) << 7) | (uint64_t(1) << 8);
    if ((__builtin_arm_rsr64("DAIF") & aif) || release_attempted_ ||
        result_.assessment != CcfBulkAssessment::SourceReturned ||
        !result_.source_return_available || result_.source_return)
        return release;
    release_attempted_ = true;

    const int32_t count = admittedCount();
    if (count < 0 || count != result_.prepare_entries_returned || count != result_.enable_entries_returned)
        return release;
    const uint32_t total = uint32_t(count);
    for (uint32_t remaining = total; remaining != 0; --remaining) {
        const auto &slot = fields_.slots[remaining - 1u];
        NativeCcfDisable disable(slot.enable_gate_, slot.core_);
        release.disable = disable.disableActual();
        if (!release.disable.source_void_returned) {
            release.assessment = CcfBulkReleaseAssessment::NativeDisableIncomplete;
            return release;
        }
        release.disable_entries_returned = int32_t(total - remaining + 1u);
    }
    for (uint32_t remaining = total; remaining != 0; --remaining) {
        const auto &slot = fields_.slots[remaining - 1u];
        NativeCcfUnprepare unprepare(slot.prepare_gate_, slot.core_);
        release.unprepare = unprepare.unprepareActual();
        if (!release.unprepare.source_void_returned) {
            release.assessment = CcfBulkReleaseAssessment::NativeUnprepareIncomplete;
            return release;
        }
        release.unprepare_entries_returned = int32_t(total - remaining + 1u);
    }
    release.assessment = CcfBulkReleaseAssessment::SourceVoidReturned;
    normal_release_complete_=true;
    return release;
}
bool NativeCcfBulk::beginNextAfterNormalRelease()
{
    if(!normal_release_complete_ || !release_attempted_ || !attempted_ ||
       result_.assessment!=CcfBulkAssessment::SourceReturned ||
       !result_.source_return_available || result_.source_return)return false;
    // Real core/count/slot fields remain unchanged. Only the fully balanced
    // operation actor starts fresh; this path is never reached after error.
    normal_release_complete_=false;release_attempted_=false;attempted_=false;result_={};
    return true;
}
static_assert(__is_trivially_destructible(NativeCcfPrepare) && __is_trivially_destructible(NativeCcfEnable),"Only synchronous pass wrappers end here;real native requests/owners remain persistent");
static_assert(__is_trivially_destructible(NativeCcfDisable) && __is_trivially_destructible(NativeCcfUnprepare));
static_assert(sizeof(int)==4,"Actual source GMU/bulk count width");
}
