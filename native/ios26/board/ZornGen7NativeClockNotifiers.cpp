/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7NativeClockNotifiers.h"
#include "ZornGen7NativeCcfSetRate.h"
#include <IOKit/IOLib.h>
#include <sys/errno.h>
namespace ZornGen7Clock {
namespace {
bool normalContext()
{constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);return (__builtin_arm_rsr64("DAIF")&aif)==0;}
ClockNotificationResult returned(int32_t raw) {return {true,raw};}
}
NativeClockNotifiers::NativeClockNotifiers(IORecursiveLock *gate):gate_(gate){}
bool NativeClockNotifiers::cell(const volatile void *p,size_t width)
{const uintptr_t at=reinterpret_cast<uintptr_t>(p);return at && !(at&(width-1u)) && at<=UINTPTR_MAX-(width-1u);}
bool NativeClockNotifiers::clockInputs(const ActualClockRateConsumer *clock,NativeClockRateNode *&core) const
{
    if (!clock || clock->notifications!=this || clock->prepare_gate!=gate_ || !cell(clock->core,8)) return false;
    core=*clock->core;return core && core->fields_.prepare_gate==gate_ && cell(core->fields_.notifier_count,4);
}
int32_t NativeClockNotifiers::registerChain(NativeClockNotifierNode **head,NativeClockNotifierNode *node)
{
    while (*head) {
        if (*head==node) return -EEXIST;
        if (node->priority>(*head)->priority) break;
        head=&(*head)->next; // Equal priority preserves original append-after order.
    }
    node->next=*head;__atomic_store_n(head,node,__ATOMIC_RELEASE);return 0;
}
int32_t NativeClockNotifiers::unregisterChain(NativeClockNotifierNode **head,NativeClockNotifierNode *node)
{
    while (*head) {
        if (*head==node) {__atomic_store_n(head,node->next,__ATOMIC_RELEASE);return 0;}
        head=&(*head)->next;
    }
    return -ENOENT;
}
ClockNotificationResult NativeClockNotifiers::registerActual(const ActualClockRateConsumer *clock,NativeClockNotifierNode *node)
{
    if (!clock || !node) return returned(-EINVAL);
    if (!normalContext() || !gate_) return {};IORecursiveLockLock(gate_);
    auto finish=[&](ClockNotificationResult out) {IORecursiveLockUnlock(gate_);return out;};
    NativeClockRateNode *core;if (calling_ || !clockInputs(clock,core)) return finish({});
    auto *record=head_;for (;record;record=record->next) if (record->clock==clock) break;
    if (!record) {
        record=static_cast<NativeClockNotifierRecord *>(IOMallocZero(sizeof(NativeClockNotifierRecord)));
        if (!record) return finish(returned(-ENOMEM));
        record->clock=clock;record->next=head_;__atomic_store_n(&head_,record,__ATOMIC_RELEASE);
    }
    const int32_t raw=registerChain(&record->head,node);
    const uint32_t count=__atomic_load_n(core->fields_.notifier_count,__ATOMIC_RELAXED);
    __atomic_store_n(core->fields_.notifier_count,count+1u,__ATOMIC_RELAXED); // Original increment even EEXIST.
    return finish(returned(raw));
}
ClockNotificationResult NativeClockNotifiers::unregisterActual(const ActualClockRateConsumer *clock,NativeClockNotifierNode *node)
{
    if (!clock || !node) return returned(-EINVAL);
    if (!normalContext() || !gate_) return {};IORecursiveLockLock(gate_);
    auto finish=[&](ClockNotificationResult out) {IORecursiveLockUnlock(gate_);return out;};
    NativeClockRateNode *core;if (calling_ || !clockInputs(clock,core)) return finish({});
    auto **place=&head_;for (;*place;place=&(*place)->next) if ((*place)->clock==clock) break;
    if (!*place) return finish(returned(-ENOENT));
    auto *record=*place;const int32_t raw=unregisterChain(&record->head,node);
    const uint32_t count=__atomic_load_n(core->fields_.notifier_count,__ATOMIC_RELAXED);
    __atomic_store_n(core->fields_.notifier_count,count-1u,__ATOMIC_RELAXED); // Original decrement even ENOENT in found record.
    if (!record->head) {
        __atomic_store_n(place,record->next,__ATOMIC_RELEASE);
        IOFree(record,sizeof(NativeClockNotifierRecord)); // Only this owned native record,no borrowed callback/consumer/core.
    }
    return finish(returned(raw));
}
ClockNotificationResult NativeClockNotifiers::callWithActualHeldGate(IORecursiveLock *gate,NativeClockRateNode *core,uint64_t event,uint64_t old_rate,uint64_t new_rate)
{
    if (!normalContext() || !gate || gate!=gate_ || !core || !IORecursiveLockHaveLock(gate) || calling_) return {};
    calling_=true;auto finish=[&](ClockNotificationResult out) {calling_=false;return out;};int32_t raw=0;
    for (auto *record=__atomic_load_n(&head_,__ATOMIC_ACQUIRE);record;record=record->next) {
        NativeClockRateNode *actual;if (!clockInputs(record->clock,actual)) return finish({});
        if (actual!=core) continue;
        const NativeClockNotification data{record->clock,old_rate,new_rate};raw=0;
        for (auto *node=__atomic_load_n(&record->head,__ATOMIC_ACQUIRE);node;) {
            auto *next=__atomic_load_n(&node->next,__ATOMIC_ACQUIRE);
            if (!node->call) return finish({});raw=node->call(node,event,data);
            if (raw&0x8000) return finish(returned(raw));node=next;
        }
    }
    return finish(returned(raw));
}
static_assert(EINVAL==22 && ENOMEM==12 && EEXIST==17 && ENOENT==2,"Pinned source common errno representation");
static_assert(sizeof(NativeClockNotifierRecord)==24 && alignof(NativeClockNotifierRecord)==8,"Pointer-containing native registry record");
}
