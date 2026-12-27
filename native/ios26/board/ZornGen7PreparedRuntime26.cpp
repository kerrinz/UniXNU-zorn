// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornGen7PreparedRuntime26.h"
#include "ZornGen7DarwinBoardOwner.h"
#include <IOKit/IOLib.h>
#include <kern/sched_prim.h>
#include <machine/machine_routines.h>

OSDefineMetaClassAndStructors(ZornGen7PreparedRuntime26, OSObject);

struct ZornGen7PreparedRuntime26::Storage {
    FhrStorage controller = {}; // Stable owned heap storage, never a stack copy.
    FhrOps ops = {};
    ZornGen7PreparedObjects26 objects;
    Result result;
    static void *operator new(size_t, void *p) noexcept { return p; }
};

static bool zornGen7RuntimeContext26()
{
    return preemption_enabled() && !ml_at_interrupt_context();
}

IOReturn ZornGen7PreparedRuntime26::create(ZornGen7InactiveOwner26 &actualParent,
    OSObject &actualCallbackStorageOwner, ZornGen7PreparedRuntime26 *&output)
{
    if (output || !zornGen7RuntimeContext26()) return kIOReturnBadArgument;
    auto *owner = new ZornGen7PreparedRuntime26;
    if (!owner) return kIOReturnNoMemory;
    if (!owner->init()) { owner->release(); return kIOReturnError; }
    owner->retain();
    owner->pinned_ = true;
    output = owner;
    actualParent.retain();
    actualCallbackStorageOwner.retain();
    owner->parent_ = &actualParent;
    owner->callbackOwner_ = &actualCallbackStorageOwner;
    void *bytes = IOMallocZero(sizeof(Storage));
    if (!bytes) return kIOReturnNoMemory;
    owner->storage_ = new(bytes) Storage;
    static_assert(alignof(Storage) >= FHR_STORAGE_ALIGNMENT);
    auto &s = *owner->storage_;
    s.result.phase = Phase::Retained;
    owner->gate_ = IOLockAlloc();
    if (!owner->gate_) return kIOReturnNoMemory;
    s.result.phase = Phase::Borrow;
    s.result.borrowAttempted = true;
    if (!actualParent.borrowForRuntime(*owner, s.objects)) return kIOReturnNotReady;
    s.objects.controller = &s.controller;
    // The parent already owns these; explicit child retains keep the exact
    // actual references in this new lifetime as well, without new factories.
    for (auto *provider : s.objects.providers) provider->retain();
    for (auto *resource : s.objects.resources) resource->retain();
    s.objects.clocks->retain();
    s.result.borrowAcquired = true;
    s.result.phase = Phase::Borrowed;
    return kIOReturnSuccess;
}

ZornGen7PreparedRuntime26::Result ZornGen7PreparedRuntime26::bind(
    const FhrOps &actualImmutableOps)
{
    if (!storage_ || !gate_ || !zornGen7RuntimeContext26()) return {};
    auto &s = *storage_;
    IOLockLock(gate_);
    if (s.result.borrowAcquired && !s.result.bindAttempted) {
        s.result.bindAttempted = true;
        s.result.phase = Phase::Binding;
        s.ops = actualImmutableOps;
        // Actual lower validation, including callbacks/envelope/ABI. No
        // default owner/cookie, callback adapters or made-up successful ops.
        s.result.initStatus = fhr_init(&s.controller, sizeof(s.controller),
                                       &s.ops, sizeof(s.ops));
        s.result.initReturned = true;
        if (s.result.initStatus == FHR_OK) s.result.phase = Phase::Bound;
    }
    Result result = s.result;
    IOLockUnlock(gate_);
    return result;
}

ZornGen7PreparedRuntime26::Result ZornGen7PreparedRuntime26::attempt()
{
    if (!storage_ || !gate_ || !zornGen7RuntimeContext26()) return {};
    auto &s = *storage_;
    IOLockLock(gate_);
    if (!s.result.initReturned || s.result.initStatus != FHR_OK ||
        s.result.attemptAdmitted) {
        Result result = s.result;
        IOLockUnlock(gate_);
        return result;
    }
    s.result.attemptAdmitted = true;
    s.result.phase = Phase::AttemptAdmission;
    // Derive only from the actual borrowed zero object. The original lower
    // API retains all consumed zero-width/alignment checks and errors.
    if (!s.objects.zero->backed() || s.objects.zero->ownedSpanCount() != 1) {
        Result result = s.result;
        IOLockUnlock(gate_);
        return result;
    }
    const uint64_t zeroPhysical = s.objects.zero->ownedSpans()[0].physical;
    s.result.zeroSourceAvailable = true;
    s.result.phase = Phase::Running;
    IOLockUnlock(gate_);

    // The callback owner excludes concurrent FHR mutations. No local state
    // gate spans callbacks, sleeps, original stop logic or continuations.
    uint32_t lowerCode = 0;
    const int api = fhr_run(&s.controller, sizeof(s.controller),
        s.objects.graph, sizeof(*s.objects.graph), zeroPhysical, &lowerCode);
    FhrSummary summary = {};
    const int summaryApi = fhr_summary(&s.controller, sizeof(s.controller),
                                       &summary, sizeof(summary));

    IOLockLock(gate_);
    s.result.runStatus = api;
    s.result.runReturned = true;
    s.result.lowerCodeValid = api == FHR_OK;
    if (s.result.lowerCodeValid) s.result.lowerCode = lowerCode;
    s.result.summaryReturned = true;
    s.result.summaryStatus = summaryApi;
    s.result.summaryValid = summaryApi == FHR_OK;
    if (s.result.summaryValid) s.result.summary = summary;
    s.result.phase = Phase::Returned;
    Result result = s.result;
    IOLockUnlock(gate_);
    return result;
}

bool ZornGen7PreparedRuntime26::borrowForCallback(OSObject &actualOwner,
    ZornGen7PreparedObjects26 &output)
{
    if (!storage_ || !gate_ || !zornGen7RuntimeContext26() ||
        &actualOwner != callbackOwner_) return false;
    IOLockLock(gate_);
    const bool available = storage_->result.borrowAcquired;
    if (available) output = storage_->objects;
    IOLockUnlock(gate_);
    return available;
}

ZornGen7PreparedRuntime26::Result ZornGen7PreparedRuntime26::readResult()
{
    if (!storage_ || !gate_ || !zornGen7RuntimeContext26()) return {};
    IOLockLock(gate_);
    Result result = storage_->result;
    IOLockUnlock(gate_);
    return result;
}

void ZornGen7PreparedRuntime26::free()
{
    if (pinned_) return;
    if (storage_) { IOFree(storage_, sizeof(Storage)); storage_ = nullptr; }
    OSObject::free();
}
