/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_ARC_AGGREGATE_H
#define ZORN_GEN7_ARC_AGGREGATE_H
#include "ZornGen7RpmhNativeCache.h"
namespace ZornGen7Rpmh {
// Native CPU request/cache fields corresponding to exact ARC source fields.
// No instances,initial votes,levels,addresses or provider responses supplied.
struct ArcRequest {uint32_t reg[4];uint32_t valid;};
struct ArcVoter {bool set_active,set_sleep;ArcRequest req;};
struct ActualArcFields {
    IOLock *aggregate_lock;
    ArcVoter *voters;size_t voters_capacity;const volatile int32_t *voter_count;
    const uint32_t *levels;size_t levels_capacity;const volatile int32_t *level_count;
    const volatile uint32_t *command_db_address;
    const volatile bool *always_wait_for_ack;
    volatile bool *next_wait_for_ack,*sleep_request_sent;
    ArcRequest *aggr_active,*aggr_sleep;
};
enum class ArcAssessment : uint32_t {
    InputUnavailable,ActualSelectorAdmissionUnavailable,
    NativeCacheUnavailable,NativeAsyncUnavailable,
    NativeSyncUnavailable,SourceCallbackReturned
};
struct ArcResult {
    ArcAssessment assessment;bool source_return_available;int32_t source_return;
    bool request_changed,active_command_needed,native_sync_called,active_cache_updated;
    NativeCacheResult last_cache;bool sleep_cache_updated,wake_cache_returned;
    SyncResult synchronous;AsyncResult asynchronous;bool native_async_called;
};
/* Concrete ARC producer/caller over actual live native voter/cache/CommandDB
 * state;contains its OWN persistent real synchronous AND asynchronous requests,not supplied ACK,
 * integer success callback,transport fixture or count-only vote ledger.
 *
 * The real native root must establish ARC DT/slave-ID match,CommandDB aux
 * mapping and address,all voters/caches/DT set-active/sleep and wait flags,
 * SAME actual controller cache/native reservation producer,rail/controller/IRQ/map epochs and correct regulator-core selector
 * admission BEFORE calling. This implements only original ARC driver callback
 * scope,not regulator-core range mapping,consumer constraints/refcounts/supply
 * sequencing/voltage delay,full clk_prepare or physical-voltage attestation.
 * No K80 corner,proxy/TURBO/init voltage,route or consumer count is selected.
 *
 * Actual aggregate mutex is dedicated,distinct from RSC sender/IRQ gate and
 * registry guard;ALL users of the borrowed fields share that same mutex.
 * Normal single native sender invokes THIS persistent operation once,outside
 * completion workloop/gate. Root owns and pins all actual fields/maps/locks/
 * registry/command data;especially THIS object survives every possible late
 * IRQ after issue/timeout. No implicit teardown/retry/free/unvote/disable.
 *
 * Exact max aggregation uses both ARC level and pseudo-enable across actual
 * active/sleep voters. Only actual level[0]==0 permits OFF masking;missing
 * enable invalidates level in that branch,pseudo-enable never becomes wire.
 * Exact source cache comparisons/resend/increasing-level wait-for-ACK choose
 * SLEEP async,WAKE async,ACTIVE async or real ACTIVE sync. Actual same RSC
 * NativeCommandCache performs original sleep/wake cache-only async semantics;
 * no fake tx_done/completion callback or hardware flush is added. Sleep cache
 * publication follows real cache0,wake cache precedes active controller check.
 * Active async hardware sends through THIS private real persistent request
 * AFTER actual cache mutation,returning Posted0 separately from genuine sync
 * IRQ-completed0. Never substitute sync/omit sleep/wake or claim deferred PM flush.
 *
 * Real sync0 only after embedded same request's actual IRQ/native completion.
 * Async0 only after real trigger/CPU bookkeeping/native wake returns;not IRQ
 * completion. Then original active-cache/next-wait publication follows for
 * each source-selected branch. No-command source0
 * is explicitly distinguishable and proves no physical voltage/clock/lease.
 * Source nonzero restores only original voter's CPU register via original
 * set-reg semantics (valid bit stays set),not rail/map/ref/owner rollback.
 * Unknown native outcome retains request state;no invented errno/rollback.
 * All results/commands are private native interfaces,not existing ABI/wire/log.
 * No native/regulator/IRQ/MMIO/API/parser/model/device operation runs in build.
 */
class ArcOperation final {
public:
    ArcOperation(const ActualArcFields &,ArcVoter *actual_voter,
        NativeCommandCache &,NativeReservation &);
    ArcResult setActualAdmittedSelector(uint32_t actual_selector);
    ArcResult enableActualVoter();
    ArcOperation(const ArcOperation &)=delete;ArcOperation &operator=(const ArcOperation &)=delete;
private:
    friend class UncoupledArcCoreDisable;
    const ActualArcFields fields_;ArcVoter *const voter_;
    NativeCommandCache &cache_;SynchronousRequest synchronous_;AsynchronousRequest asynchronous_;
    bool attempted_=false;ArcResult result_{};
    ArcRequest active_{},sleep_{};TcsCommand command_{};
    bool inputs(int32_t &,int32_t &) const;
    void aggregate(int32_t);
    bool cacheActualCommand(NativeCacheState);
    void sendActualAggregate(uint32_t actual_address);
    ArcResult changeActualRegister(uint32_t index,uint32_t value,bool selector);
};
static_assert(sizeof(ArcRequest)==20 && alignof(ArcRequest)==4);
}
#endif
