/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_REGULATOR_NOTIFIERS_H
#define ZORN_GEN7_REGULATOR_NOTIFIERS_H
#include <IOKit/IOLocks.h>
#include <stdint.h>
namespace ZornGen7CxGdsc { class Completion; }
namespace ZornGen7Rpmh {
struct NativePreVoltageData {uint64_t old_value,min_value,max_value;};
// Private typed native notification,NOT Linux notifier_block/void* ABI or wire.
// Scalar source payload is preserved as raw bits,never invented CPU address.
struct NativeVoltageNotification {
    uint64_t action;const NativePreVoltageData *pre_data;
    bool scalar_present;uint64_t scalar_bits;
};
struct NativeNotifierNode;
using NativeNotifierCall=int32_t (*)(NativeNotifierNode *,const NativeVoltageNotification &);
struct NativeNotifierNode {NativeNotifierCall call;NativeNotifierNode *next;int32_t priority;};
struct NativeNotifierResult {bool actual_return_available;int32_t actual_return;};
/* Exact blocking notifier forward semantics over actual current native
 * registered chain and real IORWLock. Root supplies initialized lock and actual
 * native head cell,priority-ordered valid acyclic nodes/function lifetimes;
 * registration/removal use SAME real write lock+atomic release publication.
 * No nodes/callbacks/empty-list value/success provider is constructed here.
 * Actual NULL head yields original NOTIFY_DONE,no hardware-capability claim.
 * Cache next before actual call;return actual last code;STOP_MASK ends traversal.
 * Shared read lock spans actual native calls,not a replacement exclusive mutex.
 * Caller owns dependency lock/order;callbacks must not recursively acquire the
 * same core dependency lock or attempt chain write under its own read lock.
 * Pre-data pointer is synchronous call-local and must not be retained/cross OS
 * epochs. Events/scalar bits match primary source,private typed form avoids
 * scalar-as-address transport. No Linux struct/API/ABI reuse is asserted.
 * No callback/notifier/native/API/model/provider/device execution in build.
 */
class NativeRegulatorNotifiers final {
public:
    NativeRegulatorNotifiers(IORWLock *actual_lock,NativeNotifierNode *const *actual_head);
    NativeNotifierResult callActual(const NativeVoltageNotification &);
private:
    friend class ZornGen7CxGdsc::Completion;
    NativeNotifierResult registerActual(NativeNotifierNode **, NativeNotifierNode &);
    IORWLock *const lock_;NativeNotifierNode *const *const head_;
};
static_assert(sizeof(NativePreVoltageData)==24 && alignof(NativePreVoltageData)==8);
}
#endif
