/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_RPMH_XO_CLOCK_H
#define ZORN_GEN7_RPMH_XO_CLOCK_H
#include "ZornGen7RpmhNativeCache.h"
#include "ZornGen7CommandDbResourceReader.h"
extern "C" {
#include "ZornCommandDbFile.h"
}
namespace ZornGen7Clock {class NativeClockRoot;class NativeCcfPrepare;class NativeCcfUnprepare;class NativeCcfParentMigration;}
namespace ZornGen7Rpmh {
struct ActualXoCommandDbSnapshot {
    const uint8_t *bytes;size_t byte_count;uint32_t independently_expected_version;
    ZornCommandDbFileEntry *scratch;size_t scratch_capacity;
};
enum class XoClockBindingAssessment : uint32_t {InputUnavailable,FileRejected,VersionUnavailable,SourceResourceMissing,SourceResourceBound};
struct XoClockBindingResult {
    XoClockBindingAssessment assessment;ZornCommandDbFileStatus file_status;
    bool source_return_available;int32_t source_return;
};
enum class XoClockAssessment : uint32_t {InputUnavailable,NativeAllocationRefused,CacheRetained,SyncRetained,AsyncRetained,SourceAggregateReturned};
struct XoClockResult {
    XoClockAssessment assessment;bool source_return_available;int32_t source_return;
    uint32_t states_returned;bool no_command;
    NativeCacheResult cache;SyncResult synchronous;AsyncResult asynchronous;
};
// Real private Pineapple xo_pad/xo_pad_ao pair, not a supplied peer model.
// Source CPU state starts at the macro's zero initialization. Source masks
// 7/6 and ARC on-value3 are exact clk-rpmh metadata, not a selected live vote.
// The caller owns this pair, the actual shared clock mutex, immutable CommandDB
// snapshot/scratch and the SAME native RSC cache/reservation/IRQ lifetimes.
// Binding file data is not physical ownership, snapshot authenticity or a lease.
// Every actually issued request owns persistent sync/async storage through late
// IRQ/error. No cancellation, retry, unvote, release or destructor cleanup.
class NativeRpmhXoPair final {
public:
    NativeRpmhXoPair(const ActualXoCommandDbSnapshot &,IORecursiveLock *actual_ccf_prepare_gate,
        IOLock *actual_shared_rpmh_clock_mutex,NativeCommandCache &,NativeReservation &);
    NativeRpmhXoPair(NativeCommandDbResourceReader &,IORecursiveLock *,IOLock *,
        NativeCommandCache &,NativeReservation &);
    XoClockBindingResult bindActualCommandDb();
    NativeRpmhXoPair(const NativeRpmhXoPair &)=delete;NativeRpmhXoPair &operator=(const NativeRpmhXoPair &)=delete;
private:
    friend class ZornGen7Clock::NativeClockRoot;
    friend class ZornGen7Clock::NativeCcfPrepare;
    friend class ZornGen7Clock::NativeCcfUnprepare;
    friend class ZornGen7Clock::NativeCcfParentMigration;
    struct Allocation;struct Request;
    struct Channel {uint32_t state=0,aggregate=0,last_sent=0;};
    union Input {
        ActualXoCommandDbSnapshot snapshot;
        NativeCommandDbResourceReader *reader;
        explicit Input(const ActualXoCommandDbSnapshot &s):snapshot(s){}
        explicit Input(NativeCommandDbResourceReader &r):reader(&r){}
    };
    const Input input_;const bool resource_route_;
    IORecursiveLock *const ccf_gate_;IOLock *const clock_mutex_;
    NativeCommandCache &cache_;NativeReservation &reservation_;
    Allocation *allocations_=nullptr;Request *requests_=nullptr;Channel channels_[2]{};
    bool binding_attempted_=false,bound_=false,stopped_=false;uint32_t address_=0;
    XoClockBindingResult binding_{};XoClockResult last_{};
    XoClockResult changeWithActualHeldGate(IORecursiveLock *,bool active_only,bool enable);
    void *allocate(size_t,size_t);
    static bool normal();static bool overlap(const void *,size_t,const void *,size_t);
};
}
#endif
