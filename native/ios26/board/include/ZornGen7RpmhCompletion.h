/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_RPMH_COMPLETION_H
#define ZORN_GEN7_RPMH_COMPLETION_H
#include "ZornGen7RpmhActiveTcs.h"
#include "ZornGen7RpmhInterruptSource.h"
#include <IOKit/IOLocks.h>
#include <mach/kern_return.h>
class OSObject;class IOService;class IOWorkLoop;class IOInterruptEventSource;
namespace ZornGen7Rpmh {
class SynchronousRequest;
class AsynchronousRequest;
class NativeReservation;
class CompletionRegistry;
enum class BindingAssessment : uint32_t { InputUnavailable,FactoryUnavailable,WorkloopRefused,DisabledSourceInstalled,NativeDisableUnavailable };
struct BindingResult {BindingAssessment assessment;bool native_return_available;IOReturn native_return;};
struct EnableResult {bool call_returned,software_enabled,provider_return_available;};
// Native borrowed controller/channel metadata;no instance/default configuration.
struct RscBaseRegion {volatile void *mapped;size_t bytes;uint32_t source_byte_origin;};
struct ActualTcsGroup {const volatile uint32_t *offset,*num_tcs,*commands_per_tcs;};
struct ActualRscChannel {ActualTcsGroup active,wake;const volatile bool *initialized;};
struct ActualReservationFields {
    RscBaseRegion drv_base;
    const ActualRscChannel *channels;size_t channels_capacity;
    const volatile uint32_t *num_channels,*total_tcs;
    const volatile bool *rsc_in_solver_mode;
};
enum class ReservationAssessment : uint32_t {
    InputUnavailable,SourceChannelRejected,SourceSolverRejected,NativeWaitUnavailable,Reserved
};
struct ReservationResult {
    ReservationAssessment assessment;bool source_error_available;int32_t source_error;
    bool native_wait_return_available;int32_t native_wait_return;
};
/* Native source producer for SAME real registry/request,not a supplied slot,
 * channel/IRQ/resource model or owner. Actual root supplies source-probed group
 * and channel data,source layout,current powered owned base+TCS mappings and
 * both distinct real solver states,cache/registry guards/lifetimes. Metadata/
 * shape/private reservation confers no hardware/rail/IRQ/security lease.
 *
 * Exact get_channel:actual num_channels1 selects source CH0;otherwise actual
 * CHN_UPDATE/CHN_BUSY reads repeat until equal,then source bit0=>CH1,bit1=>CH0,
 * neither=>-EBUSY. No new timeout/guessed channel or channel-switch store.
 * Actual channel ACTIVE count0 selects actual WAKE group. Actual RSC solver
 * rejects before wait. Source conflict walk reads actual enabled commands/
 * addresses in current in-use slots,with original accelerator4/16byte VREG
 * comparison. Select original first zero CPU bit,then actual status up to100
 * reads with1us after every miss,including final. No fabricated idle/values.
 *
 * Original busy claim waits for a real slot event with native assert-wait under
 * SAME guard,unlock guard/gate,block,reacquire gate/guard,then recheck. No new
 * retry interval/deadline/automatic reset/free/stop policy;original waits/polls
 * remain unbounded in SOURCE and cannot be advertised as bounded hardware.
 * Same-native borrowed-WAKE pending link must retire at real IRQ before reuse;
 * private pending guards prevent replacing actual callback identity even when
 * source async already cleared CPU in-use. Never skip to alternate slot using
 * metadata or infer physical idle/permission from bit0. Native wake error is
 * raw/unavailable,not an invented Linux errno. Approved forward-stop/retain
 * after actual native uncertainty remains,without selecting cleanup policy.
 *
 * Actual chosen index/total/NCPT/active count stay inside same persistent native
 * request and CPU bit is marked before its registry link/trigger,under SAME
 * sender/IRQ gate. No public selected-slot/address getter or successful owner
 * instance. Core voltage/VDD/PM flush/platform/fault root remain required.
 * No native/API/read/wait/MMIO/callback/provider/model/device execution in build.
 */
class NativeReservation final {
public:
    NativeReservation(CompletionRegistry &,const ActualReservationFields &);
    NativeReservation(const NativeReservation &)=delete;
    NativeReservation &operator=(const NativeReservation &)=delete;
private:
    friend class SynchronousRequest;friend class AsynchronousRequest;
    CompletionRegistry &registry_;const ActualReservationFields fields_;
    bool actual_channel_words_available_=false;uint32_t channel_update_=0,channel_busy_=0;
    bool actual_status_available_=false;uint32_t last_status_=0;
    ReservationResult reserveActual(const TcsCommand *,uint32_t,uint32_t &index,
        uint32_t &total,uint32_t &capacity,uint32_t &actual_active_count);
    bool baseFits(size_t) const;
};
enum class SyncAssessment : uint32_t {
    InputUnavailable,SourceInputRejected,NativeIssueUnavailable,NativeIrqUncertain,
    ActualDeadlineReached,NativeWaitUnavailable,SourceRpmhWriteReturned,SourceRscRejected
};
struct SyncResult {
    SyncAssessment assessment;IssueResult issue;ReservationResult reservation;
    bool source_return_available;int32_t source_return;
    bool native_wait_return_available;int32_t native_wait_return;
    bool native_wake_return_available;kern_return_t native_wake_return;
    bool actual_irq_status_available;uint32_t actual_irq_status;
    bool actual_cleanup_word_available;uint32_t actual_cleanup_word;
};
/* Actual CPU registry/native IRQ bridge,NOT a native power/clock/RSC owner.
 * Actual root controller supplies initialized dedicated native sender/IRQ gate,
 * guard and real current tcs_in_use bitmap,owned powered TCS mapping/revision,
 * provider/IRQ route and real reservation/group fields. No claim/borrow/solver/
 * geometry/epoch policy or successful peer/lease is constructed from metadata.
 * Caller must use THIS same real gate/guard for controller reservation changes.
 *
 * Source ISR handling reads hardware IRQ_STATUS itself,never a supplied IRQ
 * word/ACK or simulated callback. Only SAME linked persistent native request
 * can consume its slot. Source commands/wait clear,IRQ W1C and actual TCS CPU
 * bitmap clear occur for actual matched completion;borrowed-wake untrigger and
 * IRQ-mask clear depend ONLY on actual channel active-count captured at arm.
 * TCS CPU-bookkeeping completion is never GPU DMA/clock/owner/stop/free proof.
 * Unknown/foreign pending slots are left untouched and require real root fault
 * handling. The actual platform fault sink is REQUIRED/pure,not success stub.
 *
 * Persistent request is linked BEFORE real issue. Native sender/IRQ IOLock
 * serializes MMIO against callback;workloop action may arrive before issue
 * returns and never treats a post-store flag as IRQ authority. Native10s wait
 * uses selected real XNU assert-wait/unlock/block pattern. Actual early IRQ token
 * is consumed without a fabricated wait return. No RSC final-HFI drain/retry.
 *
 * Timeout/error never unlinks/reuses/destroys request or drops native references.
 * Actual late IRQ is W1C-acknowledged but leaves slot/bitmap/resources retained,
 * never rewrites failed caller result as0. If native cleanup becomes uncertain,
 * keep remaining resources and stop new forward submissions;no reset/disable/
 * unmap/free/retry/power unwind. Root fault-owner policy/physical authority still
 * missing:class stays abstract and no runtime instance/caller is supplied.
 *
 * Factory/add references stay retained after all outcomes. The genuine source
 * subclass records real provider disable/enable/primary-disable returns once
 * per operation. Installed requires an observed successful initial disable and
 * workloop add. A raw provider0 still does not prove a physical IRQ/lease. Any
 * native interrupt failure refuses forward work; no automatic teardown.
 * THESE objects,locks,maps,source,provider/loop/owner,actual resource/CommandDB
 * state and requests must stay alive/immovable after attempted binding/issue.
 * No native/API/IRQ/MMIO/wait/allocator/provider/model/device execution in build.
 */
class CompletionRegistry {
public:
    BindingResult installDisabled(OSObject *,IOService *,IOWorkLoop *,int actual_irq_index);
    EnableResult enableForActualOwner();
    InterruptResult actualInterruptResult() const;
    bool forwardWorkStopped() const {return nativeInterruptFailed() || __atomic_load_n(&forward_stopped_,__ATOMIC_ACQUIRE);}
    CompletionRegistry(const CompletionRegistry &)=delete;
    CompletionRegistry &operator=(const CompletionRegistry &)=delete;
protected:
    CompletionRegistry(const TcsRegion &,ActualLayout,IOSimpleLock *actual_guard,
        IOLock *actual_sender_irq_gate,volatile uint64_t *actual_tcs_in_use);
    ~CompletionRegistry()=default;
    // Actual native root fault owner required;no logger/default IRQ-disable policy.
    virtual void handleActualRscIrqUncertainty(uint32_t actual_status)=0;
    // Called in primary IRQ or workloop context: CPU atomics only, no sleep.
    virtual void handleActualNativeInterruptUncertainty(InterruptOperation,IOReturn)=0;
private:
    friend class SynchronousRequest;
    friend class AsynchronousRequest;
    friend class NativeReservation;
    friend class ObservedInterruptSource;
    const TcsRegion region_;const ActualLayout layout_;
    IOSimpleLock *const guard_;IOLock *const gate_;
    volatile uint64_t *const in_use_;
    SynchronousRequest *slots_[32]{};
    AsynchronousRequest *async_slots_[32]{};
    bool forward_stopped_=false;
    uint32_t slot_event_=0;
    OSObject *owner_=nullptr;IOService *provider_=nullptr;IOWorkLoop *workloop_=nullptr;
    ObservedInterruptSource *event_=nullptr;
    volatile bool native_interrupt_failed_=false;
    bool nativeInterruptFailed() const {return __atomic_load_n(&native_interrupt_failed_,__ATOMIC_ACQUIRE);}
    void noteNativeInterruptFailure(InterruptOperation,IOReturn);
    bool install_attempted_=false,enable_attempted_=false;
    BindingResult binding_{};EnableResult enabled_{};
    bool context(bool normal=false) const;
    bool fits(size_t) const;
    bool baseInputs() const;
    uint32_t read(size_t);
    void write(size_t,uint32_t);
    bool syncWrite(size_t,uint32_t,uint32_t &actual_last_word);
    bool arm(SynchronousRequest &);
    bool arm(AsynchronousRequest &);
    void handleAsynchronousInterrupt(uint32_t index,uint32_t actual_status,uint32_t &unresolved);
    void handleNativeInterrupt();
    static void action(OSObject *,IOInterruptEventSource *,int);
};
class SynchronousRequest final {
public:
    SynchronousRequest(CompletionRegistry &,const ActualTcsFields &,
        const volatile uint32_t *actual_channel_active_tcs_count);
    explicit SynchronousRequest(NativeReservation &);
    ~SynchronousRequest()=default; // Never implicitly cancels/unlinks/frees.
    SyncResult beginAndWaitActual(const TcsCommand *actual_commands,uint32_t actual_count);
    SynchronousRequest(const SynchronousRequest &)=delete;
    SynchronousRequest &operator=(const SynchronousRequest &)=delete;
private:
    friend class CompletionRegistry;
    CompletionRegistry &registry_;const ActualTcsFields &source_fields_;
    const volatile uint32_t *const active_count_;
    uint32_t index_=0,total_=0,capacity_=0,captured_active_count_=0;
    NativeReservation *reservation_=nullptr;
    const ActualTcsFields captured_fields_;
    ActiveTcsIssue issue_;
    TcsCommand commands_[16]{};uint32_t count_=0;
    bool attempted_=false,linked_=false,borrowed_wake_=false,cleanup_attempted_=false;
    bool issue_failed_=false,wait_failed_=false,uncertain_=false,native_wait_active_=false;
    uint32_t completions_=0;
    SyncResult result_{};
    SyncResult waitActual();
    SyncResult finishGuard(IOInterruptState);
};
enum class AsyncAssessment : uint32_t {
    InputUnavailable,SourceInputRejected,NativeIssueUnavailable,SourceRpmhAsyncPosted,SourceRscRejected
};
struct AsyncResult {
    AsyncAssessment assessment;IssueResult issue;ReservationResult reservation;
    bool source_return_available;int32_t source_return;
    bool cpu_in_use_cleared,native_slot_wake_return_available;kern_return_t native_slot_wake_return;
};
/* Actual rpmh_write_async ACTIVE_ONLY path,global wait_for_compl=false.
 * Own persistent copied commands and SAME concrete native IRQ registry,not a
 * caller-supplied successful peer or callback. Root must first genuinely reserve
 * THIS idle/conflict-free/solver-admitted native slot/channel under same gate/
 * guard,and retain all current maps/power/route/fields/commands/owner epochs.
 * Snapshot actual channel ACTIVE.num_tcs exactly as get_tcs_for_msg source;
 * zero selects borrowed WAKE,not unknown/assumed geometry or a new policy.
 *
 * Link before trigger. Dedicated ACTIVE clears its IRQ bit;borrowed WAKE sets
 * it. Command wait bits remain actual u32 and affect MSGID/wait mask only.
 * After returned actual trigger store,source clears only CPU tcs_in_use bit
 * and wakes actual native slot wait event;returns source0 WITHOUT waiting.
 * This is Posted ONLY,not native completion/voltage-applied/GPU-stop/lease.
 * Dedicated no-IRQ CPU pending link is removed then;real idle/address/solver
 * checks before next reservation remain root obligations,not bypassed by0bit.
 * Borrowed-WAKE link persists for actual IRQ cleanup;return doesn't expose an
 * invented completion token. IRQ clears trigger/enable,command/wait,W1C and
 * IRQ mask from the SAME persistent request. It signals only slot CPU wait,
 * never a synthetic request completion or rewrites prior posted return.
 *
 * Uncertain issue/cleanup retains actual slot/pending/object state,invokes real
 * required root fault service where applicable,and stops further submissions.
 * No bitmap0/IRQ/reference as permission to free,reuse,DMA-stop/unmap/reset or
 * actual ownership. Same source approved single attempt;no lifecycle teardown.
 * All THIS objects and actual borrowed/native resources remain persistent even
 * after Posted0. Native class/source code only;no active instance/execution.
 */
class AsynchronousRequest final {
public:
    AsynchronousRequest(CompletionRegistry &,const ActualTcsFields &,
        const volatile uint32_t *actual_channel_active_tcs_count);
    explicit AsynchronousRequest(NativeReservation &);
    ~AsynchronousRequest()=default;
    AsyncResult beginActualActive(const TcsCommand *,uint32_t);
    AsynchronousRequest(const AsynchronousRequest &)=delete;
    AsynchronousRequest &operator=(const AsynchronousRequest &)=delete;
private:
    friend class CompletionRegistry;
    CompletionRegistry &registry_;const ActualTcsFields &source_fields_;
    const volatile uint32_t *const active_count_;
    uint32_t index_=0,total_=0,capacity_=0,captured_active_count_=0;
    NativeReservation *reservation_=nullptr;
    const ActualTcsFields captured_fields_;ActiveTcsIssue issue_;
    TcsCommand commands_[16]{};uint32_t count_=0;
    bool attempted_=false,linked_=false,borrowed_wake_=false,cleanup_attempted_=false;
    bool issue_failed_=false,uncertain_=false;
    // Actual IRQ observations stay private and distinct from posted caller result.
    bool irq_status_available_=false,cleanup_word_available_=false,irq_slot_wake_available_=false;
    uint32_t irq_status_=0,cleanup_word_=0;kern_return_t irq_slot_wake_return_=0;
    AsyncResult result_{};
};
}
#endif
