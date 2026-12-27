/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_HFI_PENDING_H
#define ZORN_GEN7_HFI_PENDING_H
#include <IOKit/IOLocks.h>
#include <mach/kern_return.h>
#include <stdint.h>
#include <stddef.h>
class ZornGen7HwschedHfi26;
namespace ZornGen7ColdBoot { class HfiPendingBackend; }
namespace ZornGen7Hfi {
class PendingRegistry;
class Pending final {
public:
    Pending()=default;
    ~Pending()=default; // never implicitly unlinks, wakes, frees or releases
    Pending(const Pending &)=delete;
    Pending &operator=(const Pending &)=delete;
private:
    friend class PendingRegistry;
    PendingRegistry *owner_=nullptr;
    Pending *next_=nullptr;
    uint32_t sent_header_=0,results_[19]{},copied_words_=0,completions_=0;
    bool linked_=false,native_wait_active_=false,result_available_=false;
};
enum class PendingAssessment : uint32_t { InputUnavailable, Busy, Linked, Unlinked };
enum class DeliveryAssessment : uint32_t { InputUnavailable, NotGenericAck, NoMatchingPending, ActualAckStored };
struct DeliveryResult {
    DeliveryAssessment assessment;
    uint32_t native_wake_return_available;
    kern_return_t native_wake_return;
};
enum class WaitAssessment : uint32_t {
    InputUnavailable, Busy, ActualAckTokenConsumed,
    DeadlineReachedNeedsFinalDispatch, NativeWaitUnavailable
};
struct WaitResult { WaitAssessment assessment; uint32_t native_wait_return_available; int32_t native_wait_return; };
enum class InspectAssessment : uint32_t { InputUnavailable, ActualTokenPresent, NoTokenObserved };
enum class CopyAssessment : uint32_t { InputUnavailable, NoActualResult, CapacityUnavailable, Copied };
struct CopyResult { CopyAssessment assessment; uint32_t actual_words; };
enum class GenericAssessment : uint32_t { InputUnavailable, ShortActualResult, SourceRejected, SourceAccepted };
struct GenericResult { GenericAssessment assessment; uint32_t raw_value_available,raw_value; };
/* Actual common startup pending-list/match/copy/completion mechanism. Caller
 * supplies the REAL initialized IOSimpleLock dedicated to this registry and
 * caller-owned disjoint persistent Pending objects. No lock/event allocator,
 * kernel thread/callback registration, provider peer or hardware handle exists.
 * Registry, lock and each linked/waiting Pending MUST remain alive. Its private
 * CPU event key never becomes a GMU address, lease or exported handle.
 *
 * Supports the source one sending/waiting thread per pending command. ACK result
 * storage and saturating completion count follow actual Linux completion.c;
 * existing FIFO/multiwaiter scheduling is NOT selected or claimed. The real
 * caller registers before notification and dispatches an ACTUAL received frame
 * to deliver(). Generic async matching ignores RECORD19 only, copies at most
 * the source19 result words, and wakes the actual native event. A returned native
 * KERN_NOT_WAITING is retained: an early ACK token still exists for a later wait.
 * Hardware-fence ACK151 belongs to its actual separate owner/dispatcher, not this
 * generic branch. No frame/ACK is fabricated, parsed or executed during build.
 *
 * All calls require actual owner serialization/lifetime; spin-lock entry only
 * admits standard A/I/F state0 or7 because the actual IOKit boolean IRQ helper
 * cannot restore arbitrary mixed A/F states. D is preserved. Wait requires a
 * real sleepable normal thread, IRQs/preemption available and NO other spin lock
 * held. Assert-wait under the real lock, unlock, then actual thread_block follows
 * selected XNU IOWorkLoop ordering and closes the early-wakeup race.
 *
 * Native wait retains source1000ms and consumes a real completion token. A
 * deadline return is ONLY DeadlineReachedNeedsFinalDispatch: actual source
 * adreno_hwsched_wait_ack_completion still requires one final process_msgq.
 * inspectAfterActualFinalDispatch does not perform that dispatch or consume its
 * token. No substitute drain/retry/IRQ/stop policy or fabricated timeout errno.
 * Actual native return codes are available only after those APIs return.
 *
 * A Pending stays associated with this CPU registry for its actual epoch, even
 * after unlink, so another registry lock cannot be used to read its results.
 * The real caller excludes reuse/relink while reading the retained result.
 * unlink requires no active native waiter and excludes in-flight delivery via
 * the actual lock. This closes a CPU borrowed record only, not DMA or resource
 * stop/free authority. Result copying reports actual stored words only; generic
 * check proves3 actual/declared words and preserves source0xffffffff failure
 * sentinel, not a universal nonzero-error or command-specific tail policy.
 */
class PendingRegistry final {
public:
    explicit PendingRegistry(IOSimpleLock *actual_owner_lock);
    PendingAssessment link(Pending &,uint32_t actual_sent_header);
    PendingAssessment unlink(Pending &);
    DeliveryResult deliver(const uint32_t *actual_received_frame,size_t actual_words);
    WaitResult waitNative(Pending &);
    // Context unregister uses its actual owner-supplied deadline.
    WaitResult waitNativeUntil(Pending &, uint64_t deadline);
    CopyResult copyActualResult(Pending &,uint32_t *actual_output,size_t capacity_words);
    GenericResult checkGenericActualResult(Pending &);
    PendingRegistry(const PendingRegistry &)=delete;
    PendingRegistry &operator=(const PendingRegistry &)=delete;
private:
    friend class ZornGen7ColdBoot::HfiPendingBackend;
    friend class ::ZornGen7HwschedHfi26;
    InspectAssessment finishAfterActualFinalDispatch(Pending &, bool keep_completed);
    PendingAssessment unlinkWithTokenSnapshot(Pending &, bool *token_present,
        bool keep_completed = false);
    IOSimpleLock *const lock_;
    Pending *head_=nullptr;
    bool context(bool must_have_irqs_enabled=false) const;
    bool owns(const Pending &) const;
};
}
#endif
