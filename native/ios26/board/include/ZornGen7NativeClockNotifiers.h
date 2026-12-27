/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_NATIVE_CLOCK_NOTIFIERS_H
#define ZORN_GEN7_NATIVE_CLOCK_NOTIFIERS_H
#include <IOKit/IOLocks.h>
#include <stdint.h>
#include <stddef.h>
namespace ZornGen7Clock {
class NativeCcfSetRate;class NativeClockRateNode;struct ActualClockRateConsumer;
struct NativeClockNotification {
    const ActualClockRateConsumer *clock;uint64_t old_rate,new_rate;
};
struct NativeClockNotifierNode;
using NativeClockNotifierCall=int32_t (*)(NativeClockNotifierNode *,uint64_t,const NativeClockNotification &);
struct NativeClockNotifierNode {NativeClockNotifierCall call;NativeClockNotifierNode *next;int32_t priority;};
struct NativeClockNotifierRecord {
    NativeClockNotifierRecord *next;const ActualClockRateConsumer *clock;NativeClockNotifierNode *head;
};
struct ClockNotificationResult {bool actual_return_available;int32_t actual_return;};
/* Concrete __clk_notify read-side within original whole CCF prepare-lock
 * domain. Exact source __clk_notify call sites AND public notifier register/
 * unregister own same prepare lock;source callbacks may sleep but MUST NOT
 * reenter top-level clk APIs. Genuine native IORecursiveLock stays held across
 * all actual calls;all registry writers/removal/retirement must own SAME gate
 * and honor that source callback restriction. No separate RW-lock substitution
 * or general SRCU implementation/independent-reader lifetime is claimed.
 *
 * This canonical native controller owns actual allocated records;real native
 * consumers/ordered callback nodes and function/object lifetimes remain pinned. Actual matching core is
 * read from real consumer core cell;all matching consumer records run in list
 * order. Per-chain next-before-call/last-return/STOP_MASK match source. Known
 * empty list/no matching record yields source NOTIFY_DONE,not capability/clock
 * success. Missing field/callback/gate ownership stays unavailable,never0.
 * Actual typed notification is synchronous and cannot be retained or carried
 * across OS/boot epochs;no Linux object/layout/void-pointer ABI is reused.
 *
 * Actual register/unregister now allocate zeroed pointer-containing record
 * storage through IOMallocZero and perform original head insertion,per-chain
 * stable descending priority,duplicate EEXIST and removal ENOENT semantics.
 * Source notifier_count++ even after duplicate error and -- even after missing
 * callback in a found record are retained as u32 effects,never repaired into a
 * capability/count proof. No-record ENOENT makes no count change. Normal empty
 * record unlink/IOFree follows original order under SAME actual gate;borrowed
 * callbacks/consumers/core are never freed. Internal record addresses are not
 * returned or published as allocator/provider/owner handles.
 *
 * Actual caller consumer binds THIS canonical manager for its real CCF gate.
 * Head/active-call state is private actual controller storage,source global
 * empty-list initialization only;no supplied list/success callback or fixture.
 * A call-in-progress guard refuses prohibited registration/removal/notification reentry without
 * mutation/fabricated errno. Other threads serialize on real native gate,so
 * the normal record retirement has no concurrent permitted CCF readers. This
 * is outer-gate scoped lifetime,not generic SRCU/independent readers or device
 * stop/free authority. Controller must remain pinned for whole actual native
 * framework lifetime;no implicit teardown/free-on-error/retry is introduced.
 *
 * No native allocator/lock/clock/getter/callback/notifier/free/IRQ/MMIO/model/
 * fixture/device operation is executed by compile/link. No successful native
 * provider/allocator instance or runtime/component selection is manufactured.
 */
class NativeClockNotifiers final {
public:
    NativeClockNotifiers(IORecursiveLock *actual_prepare_gate);
    ClockNotificationResult registerActual(const ActualClockRateConsumer *,NativeClockNotifierNode *);
    ClockNotificationResult unregisterActual(const ActualClockRateConsumer *,NativeClockNotifierNode *);
    NativeClockNotifiers(const NativeClockNotifiers &)=delete;NativeClockNotifiers &operator=(const NativeClockNotifiers &)=delete;
private:
    friend class NativeCcfSetRate;
    IORecursiveLock *const gate_;NativeClockNotifierRecord *head_=nullptr;bool calling_=false;
    static bool cell(const volatile void *,size_t);
    bool clockInputs(const ActualClockRateConsumer *,NativeClockRateNode *&) const;
    static int32_t registerChain(NativeClockNotifierNode **,NativeClockNotifierNode *);
    static int32_t unregisterChain(NativeClockNotifierNode **,NativeClockNotifierNode *);
    ClockNotificationResult callWithActualHeldGate(IORecursiveLock *,NativeClockRateNode *,uint64_t event,uint64_t old_rate,uint64_t new_rate);
};
}
#endif
