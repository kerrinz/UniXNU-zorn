/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7InitialClockCaller.h"
#include <IOKit/IOLib.h>
namespace ZornGen7Clock {
NativeGmuClockEntry::NativeGmuClockEntry(const char *id,size_t bytes,ActualClockRateConsumer *const *consumer,
    NativeCcfPrepareNode *const *lifecycle):id_(id),id_bytes_(bytes),consumer_(consumer),lifecycle_(lifecycle){}
GmuClockEnable::GmuClockEnable(const ActualInitialClockFields &fields,const ActualInitialCxRdpmFields &rdpm,uint32_t level,
    const ActualCcfBulkFields &bulk,const ActualClockParentFramework &framework):fields_(fields),rdpm_(rdpm,level),bulk_(bulk),framework_(framework){}
bool GmuClockEnable::cell(const volatile void *p,size_t width)
{const uintptr_t at=reinterpret_cast<uintptr_t>(p);return at && !(at&(width-1u)) && at<=UINTPTR_MAX-(width-1u);}
bool GmuClockEnable::span(const void *p,size_t n,size_t width,size_t alignment)
{const uintptr_t at=reinterpret_cast<uintptr_t>(p);return at && !(at&(alignment-1u)) && n && n<=SIZE_MAX/width && n*width-1u<=UINTPTR_MAX-at;}
bool GmuClockEnable::name(const NativeGmuClockEntry &e,const char (&id)[8],bool &equal) const
{
    equal=false;const uintptr_t start=reinterpret_cast<uintptr_t>(e.id_);if (!start) return false;
    for (size_t i=0;i<8u;++i) {
        if (i>=e.id_bytes_ || start>UINTPTR_MAX-i) return false;
        if (e.id_[i]!=id[i]) return true; // Source strcmp equality only,no string conversion/policy.
    }
    equal=true;return true; // Real NUL matched at7;no supplied synthetic name/array fixture.
}
bool GmuClockEnable::binding(const NativeGmuClockEntry &entry,const NativeCcfBulkSlot &slot) const
{
    if (!cell(entry.consumer_,8) || !cell(entry.lifecycle_,8) ||
        slot.prepare_gate_!=framework_.prepare_gate || slot.enable_gate_!=framework_.enable_gate ||
        slot.core_!=entry.lifecycle_) return false;
    auto *consumer=*entry.consumer_;
    if (!consumer) return *entry.lifecycle_==nullptr; // Actual source filtered NULL clk,not assumed membership.
    if (consumer->prepare_gate!=framework_.prepare_gate || !cell(consumer->core,8) || !*consumer->core) return false;
    return (*consumer->core)->topology_.lifecycle==*entry.lifecycle_;
}
bool GmuClockEnable::bulkBinding() const
{
    const auto &f=fields_;const auto &b=bulk_;
    if (b.num_clocks!=f.num_clocks || !cell(f.num_clocks,4) || !cell(f.entries,8)) return false;
    const int32_t n=__atomic_load_n(f.num_clocks,__ATOMIC_RELAXED);if (n<0) return false;if (!n) return true;
    auto *entries=*f.entries;
    if (size_t(n)>f.entries_capacity || size_t(n)>b.slots_capacity || !span(entries,size_t(n),sizeof(NativeGmuClockEntry),alignof(NativeGmuClockEntry)) ||
        !span(b.slots,size_t(n),sizeof(NativeCcfBulkSlot),alignof(NativeCcfBulkSlot))) return false;
    for (uint32_t i=0;i<uint32_t(n);++i) if (!binding(entries[i],b.slots[i])) return false;
    return true;
}
void GmuClockEnable::setNamed(const char (&id)[8],uint64_t rate,NamedClockResult &out)
{
    const auto &f=fields_;if (!cell(f.num_clocks,4)) return;
    const int32_t n=__atomic_load_n(f.num_clocks,__ATOMIC_RELAXED);if (n<0) return;
    auto absent=[&] {out.source_return_available=true;out.source_return=-19;}; // Exact source -ENODEV after genuine traversal/NULL.
    if (!n) {absent();return;}if (!cell(f.entries,8)) return;auto *entries=*f.entries;if (!entries) {absent();return;}
    if (size_t(n)>f.entries_capacity || !span(entries,size_t(n),sizeof(NativeGmuClockEntry),alignof(NativeGmuClockEntry))) return;
    for (uint32_t i=0;i<uint32_t(n);++i) {
        auto &entry=entries[i];bool equal;if (!name(entry,id,equal)) return;if (!equal) continue;
        if (!cell(entry.consumer_,8)) return;auto *consumer=*entry.consumer_;if (!consumer) {absent();return;}
        const auto &bulk=bulk_;
        if (bulk.num_clocks!=f.num_clocks || size_t(n)>bulk.slots_capacity ||
            !span(bulk.slots,size_t(n),sizeof(NativeCcfBulkSlot),alignof(NativeCcfBulkSlot)) || !binding(entry,bulk.slots[i])) return;
        void *storage=&out==&result_.gmu?static_cast<void *>(gmuSetterStorage_):
            (&out==&result_.hub?static_cast<void *>(hubSetterStorage_):nullptr);
        if(!storage)return;
        auto *fresh=::new(storage) NativeCcfSetRate(*consumer,framework_);out.rate=fresh->setRateActual(rate);out.source_return_available=out.rate.source_return_available;
        if (out.rate.source_return_available) out.source_return=out.rate.source_return;
        return; // First actual name match,whether success/error/unknown;no alternate peer/retry.
    }
    absent();
}
void GmuClockEnable::returned(int32_t raw)
{result_.assessment=GmuClockEnableAssessment::SourceReturned;result_.source_return_available=true;result_.source_return=raw;}
GmuClockEnableResult GmuClockEnable::run()
{return runActual();}
const GmuClockEnableResult &GmuClockEnable::runActual()
{
    static const GmuClockEnableResult repeatUnavailable{};
    if (attempted_) return repeatUnavailable;attempted_=true;const auto &f=fields_;
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    if ((__builtin_arm_rsr64("DAIF")&aif)!=0) {result_.assessment=GmuClockEnableAssessment::IrqContextUnavailable;return result_;}
    if (!f.startup_gate || !framework_.prepare_gate || !framework_.enable_gate) return result_;
    IORecursiveLockLock(f.startup_gate);auto finish=[&]() -> const GmuClockEnableResult & {IORecursiveLockUnlock(f.startup_gate);return result_;};
    result_.rdpm=rdpm_.run();if (!result_.rdpm.source_step_returned) {result_.assessment=GmuClockEnableAssessment::RdpmUnavailable;return finish();}
    // Source evaluates freqs[level] again after RDPM returned;not replayed cached frequency/provider output.
    const uint32_t frequency=__atomic_load_n(&rdpm_.fields_.gmu_frequencies[rdpm_.level_],__ATOMIC_RELAXED);
    setNamed("gmu_clk",frequency,result_.gmu);
    if (!result_.gmu.source_return_available) {result_.assessment=GmuClockEnableAssessment::GmuRateRetained;return finish();}
    if (result_.gmu.source_return) {returned(result_.gmu.source_return);return finish();}
    if (!cell(f.hub_frequency,8)) return finish();const uint64_t hub_rate=__atomic_load_n(f.hub_frequency,__ATOMIC_RELAXED);
    setNamed("hub_clk",hub_rate,result_.hub);
    if (!result_.hub.source_return_available) {result_.assessment=GmuClockEnableAssessment::HubRateRetained;return finish();}
    if (result_.hub.source_return && result_.hub.source_return!=-19) {returned(result_.hub.source_return);return finish();}
    if (!bulkBinding()) {result_.assessment=GmuClockEnableAssessment::ArrayBindingUnavailable;return finish();}
    auto *fresh_bulk=::new(static_cast<void *>(bulkStorage_)) NativeCcfBulk(bulk_);result_.bulk=fresh_bulk->prepareEnableActual();
    if (!result_.bulk.source_return_available) {result_.assessment=GmuClockEnableAssessment::BulkRetained;return finish();}
    if (result_.bulk.source_return) {returned(result_.bulk.source_return);return finish();}
    if (!cell(f.num_clocks,4) || !cell(f.device_state,4)) return finish();const int32_t count=__atomic_load_n(f.num_clocks,__ATOMIC_RELAXED);
    if (result_.bulk.prepare_entries_returned!=count || result_.bulk.enable_entries_returned!=count) return finish();
    __atomic_store_n(f.device_state,0x20u,__ATOMIC_RELAXED);result_.state_published=true;returned(0);return finish(); // Source AWARE software state only.
}
static_assert(__is_trivially_destructible(NativeCcfBulk),"Only synchronous bulk wrapper ends after actual returned result;no native request/owner cleanup");
static_assert(__is_trivially_destructible(NativeCcfSetRate),"Named setter frame has no destructor resource cleanup or escaping native request");
static_assert(sizeof(unsigned long)==8 && sizeof(int)==4,"Actual source count/rate LP64 widths");
}

static_assert(__is_trivially_destructible(ZornGen7Clock::NativeCcfSetRate),"Retained synchronous actor has no cleanup/ownership transfer destructor");
