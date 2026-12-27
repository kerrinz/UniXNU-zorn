/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_RPMH_NATIVE_BATCH_H
#define ZORN_GEN7_RPMH_NATIVE_BATCH_H
#include "ZornGen7RpmhNativeCache.h"
namespace ZornGen7Icc {class NativeBcmRpmhCommit;}
namespace ZornGen7Rpmh {
class NativeBatchRequest;
// Native CPU batch-cache slots,distinct from the source250 non-batch entries.
// Empty CPU allocation state only;no supplied command/queue/controller fixture.
class NativeBatchSlot final {
public:
    NativeBatchSlot()=default;
    NativeBatchSlot(const NativeBatchSlot &)=delete;NativeBatchSlot &operator=(const NativeBatchSlot &)=delete;
private:
    friend class NativeBatchController;friend class NativeBatchRequest;
    TcsCommand commands_[16]{};uint32_t count_=0,state_=0;bool wait_for_completion_=false;
    void clear();
};
struct ActualNativeBatchFields {
    NativeBatchSlot *sleep,*wake;
    const volatile bool *standalone;
};
enum class NativeBatchAssessment : uint32_t {
    InputUnavailable,ForwardRetained,SourceStandaloneReturned,SourceSolverRejected,
    SourceInputRejected,NativeActiveRetained,SourceFirstPayloadReturned
};
struct NativeBatchResult {
    NativeBatchAssessment assessment;bool source_return_available;int32_t source_return;
    SyncResult native_active;
    bool cache_cleared,dirty_stored;uint32_t commands_consumed;
    bool unconsumed_command_suffix,standalone_source_skip;
};
struct NativeBatchInvalidateResult {bool source_step_returned,standalone_source_skip;};
/* Exact pinned rpmh_write_batch/invalidate source boundary. The function in
 * THIS commit consumes only *n,NOT an entire zero-terminated grouping list.
 * Actual callers supply their genuine first group count and actual total
 * command count;an ignored suffix is preserved,never silently posted/retried.
 * SLEEP/WAKE clear and replace ONLY their native batch slot under SAME actual
 * cache guard,then dirty=true even if __fill rejects. No non-batch cache calls
 * or completion/physical vote is invented for deferred PM cache writes.
 *
 * ACTIVE runs actual shared solver check then SAME persistent native RSC
 * reservation/IRQ/wait request. Source batch timeout BUG_ON is NOT advertised
 * as a returned -ETIMEDOUT:actual native wait/status remains in native_active,
 * batch source return stays unavailable and approved retain stops forward.
 * Root supplies genuine standalone/solver/flags/dirty/slots and same ICC gate,
 * actual owned RSC/cache/IRQ/PM lifetimes. No default standalone=false,guessed
 * source route or controller geometry/owner/lease. Source standalone true is
 * explicitly observed software-only skip,never a hardware-completion claim.
 * All controllers/slots/requests stay owner-held and immovable through late
 * IRQ/fault,even after returned0. No implicit unlink/free/reset/retry/unwind.
 * No native/API/clock/MMIO/allocator/parser/model/device execution in build.
 */
class NativeBatchController final {
public:
    NativeBatchController(NativeCommandCache &,NativeReservation &,IORecursiveLock *actual_shared_icc_gate,
        const ActualNativeBatchFields &);
    NativeBatchInvalidateResult invalidateActual();
    NativeBatchController(const NativeBatchController &)=delete;
    NativeBatchController &operator=(const NativeBatchController &)=delete;
private:
    friend class NativeBatchRequest;friend class ZornGen7Icc::NativeBcmRpmhCommit;
    NativeCommandCache &cache_;NativeReservation &reservation_;IORecursiveLock *const gate_;
    const ActualNativeBatchFields fields_;NativeBatchRequest *pending_=nullptr;bool stopped_=false;
    bool context() const;
};
class NativeBatchRequest final {
public:
    explicit NativeBatchRequest(NativeBatchController &);
    NativeBatchResult beginActual(NativeCacheState,const TcsCommand *,uint32_t actual_first_count,size_t actual_total_commands);
    NativeBatchRequest(const NativeBatchRequest &)=delete;NativeBatchRequest &operator=(const NativeBatchRequest &)=delete;
private:
    NativeBatchController &controller_;SynchronousRequest active_;
    bool attempted_=false;NativeBatchResult result_{};
    TcsCommand commands_[16]{};
};
}
#endif
