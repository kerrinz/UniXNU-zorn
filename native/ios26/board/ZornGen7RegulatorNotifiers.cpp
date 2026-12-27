/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7RegulatorNotifiers.h"
namespace ZornGen7Rpmh {
NativeRegulatorNotifiers::NativeRegulatorNotifiers(IORWLock *lock,NativeNotifierNode *const *head)
    :lock_(lock),head_(head){}
NativeNotifierResult NativeRegulatorNotifiers::registerActual(NativeNotifierNode **head, NativeNotifierNode &node)
{
    constexpr uint64_t aif = (uint64_t(1) << 6) | (uint64_t(1) << 7) | (uint64_t(1) << 8);
    if ((__builtin_arm_rsr64("DAIF") & aif) || !lock_ || !head || head != head_ || !node.call)
        return {};

    IORWLockWrite(lock_);
    auto **slot = head;
    for (; *slot; slot = &(*slot)->next) {
        if (*slot == &node) {
            IORWLockUnlock(lock_);
            return {true, -17}; // Source -EEXIST.
        }
        if (node.priority > (*slot)->priority)
            break;
    }
    node.next = *slot;
    __atomic_store_n(slot, &node, __ATOMIC_RELEASE);
    IORWLockUnlock(lock_);
    return {true, 0};
}
NativeNotifierResult NativeRegulatorNotifiers::callActual(const NativeVoltageNotification &notification)
{
    NativeNotifierResult out{};constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    const uintptr_t at=reinterpret_cast<uintptr_t>(head_);
    if ((__builtin_arm_rsr64("DAIF")&aif)!=0 || !lock_ || !at || (at&7u) || at>UINTPTR_MAX-7u) return out;
    if (!__atomic_load_n(head_,__ATOMIC_ACQUIRE)) {out.actual_return_available=true;out.actual_return=0;return out;}
    IORWLockRead(lock_);
    NativeNotifierNode *node=__atomic_load_n(head_,__ATOMIC_ACQUIRE);int32_t raw=0;
    while (node) {
        NativeNotifierNode *next=node->next; // Exact source next-before-call order.
        if (!node->call) {IORWLockUnlock(lock_);return out;}
        raw=node->call(node,notification);
        if (raw&0x8000) break;
        node=next;
    }
    IORWLockUnlock(lock_);out.actual_return_available=true;out.actual_return=raw;return out;
}
}
