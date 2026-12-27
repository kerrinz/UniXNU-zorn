// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornGen7MmioCallbacks26.h"
#include "ZornGen7PlatformMmioInputs26.h"
#include <IOKit/IOLib.h>
#include <kern/task.h>
#include <kern/thread.h>
#include <kern/sched_prim.h>
#include <machine/machine_routines.h>

OSDefineMetaClassAndStructors(ZornGen7MmioCallbacks26, OSObject);

namespace {
bool nativeContext()
{
    return preemption_enabled() && !ml_at_interrupt_context();
}
void orderedIo()
{
    __asm__ volatile("dsb sy" ::: "memory");
}
}

struct ZornGen7MmioCallbacks26::Storage {
    FhrOps semantic = {}, composed = {};
    ZornGen7PreparedRuntime26 *runtime = nullptr;
    ZornGen7PreparedObjects26 objects;
    ZornGen7RegisterMaps26 *registerMaps=nullptr;
    Result result;
    // Non-owning only within this same thread's synchronous attempt frame.
    // No worker/thread creation, retained thread handle or cross-epoch use.
    thread_t activeCpuThread = THREAD_NULL;
    static void *operator new(size_t, void *p) noexcept { return p; }
};

IOReturn ZornGen7MmioCallbacks26::create(ZornGen7InactiveOwner26 &parent,OSObject &owner,
    const ZornGen7OperationGuard26 &guard,ZornGen7MmioCallbacks26 *&out)
{return createInternal(parent,owner,&guard,nullptr,out);}
IOReturn ZornGen7MmioCallbacks26::createWithMappings(ZornGen7InactiveOwner26 &parent,OSObject &owner,
    ZornGen7RegisterMaps26 &maps,ZornGen7MmioCallbacks26 *&out)
{return createInternal(parent,owner,nullptr,&maps,out);}
IOReturn ZornGen7MmioCallbacks26::createInternal(ZornGen7InactiveOwner26 &actualParent,
    OSObject &actualCodeOwner,const ZornGen7OperationGuard26 *guard,ZornGen7RegisterMaps26 *existing,
    ZornGen7MmioCallbacks26 *&output)
{
    if (output || !nativeContext() || (guard?(!guard->admitMap || !guard->admitAccess ||
        !guard->observeAccess):!existing))
        return kIOReturnBadArgument;
    auto *owner = new ZornGen7MmioCallbacks26;
    if (!owner) return kIOReturnNoMemory;
    if (!owner->init()) { owner->release(); return kIOReturnError; }
    owner->retain();
    owner->pinned_ = true;
    output = owner;
    actualParent.retain();
    actualCodeOwner.retain();
    owner->parent_ = &actualParent;
    owner->codeOwner_ = &actualCodeOwner;
    void *bytes = IOMallocZero(sizeof(Storage));
    if (!bytes) return kIOReturnNoMemory;
    owner->storage_ = new(bytes) Storage;
    auto &s = *owner->storage_;
    s.result.phase = Phase::Retained;
    owner->gate_ = IOLockAlloc();
    if (!owner->gate_) return kIOReturnNoMemory;
    s.result.phase = Phase::RuntimeCreate;
    s.result.runtimeCreateStatus = ZornGen7PreparedRuntime26::create(
        actualParent, *owner, s.runtime);
    s.result.runtimeCreateReturned = true;
    if (s.result.runtimeCreateStatus != kIOReturnSuccess)
        return s.result.runtimeCreateStatus;
    s.result.phase = Phase::Borrow;
    if (!s.runtime->borrowForCallback(*owner, s.objects))
        return kIOReturnNotReady;
    // Actual references, never POD/address reconstruction. Both the child
    // and this owner keep the same supplied objects through all later results.
    for (auto *provider : s.objects.providers) provider->retain();
    for (auto *resource : s.objects.resources) resource->retain();
    if(existing) {existing->retain();s.registerMaps=existing;}
    else {
        const auto raw=ZornGen7RegisterMaps26::create(actualParent,actualCodeOwner,*guard,s.registerMaps);
        if(raw!=kIOReturnSuccess)return raw;
    }
    if(!s.registerMaps->bindCallbackOwner(*owner,actualParent,s.objects.providers,s.objects.resources))
        return kIOReturnNotReady;
    s.result.borrowAcquired = true;
    s.result.phase = Phase::Borrowed;
    return kIOReturnSuccess;
}

ZornGen7MmioCallbacks26::Result ZornGen7MmioCallbacks26::bindActualSemanticOps(
    const FhrOps &actual)
{
    return bindSemanticOps(actual, false);
}

ZornGen7MmioCallbacks26::Result ZornGen7MmioCallbacks26::bindWithOwnedCpuOps(
    const FhrOps &actual)
{
    return bindSemanticOps(actual, true);
}

ZornGen7MmioCallbacks26::Result ZornGen7MmioCallbacks26::bindSemanticOps(
    const FhrOps &actual, bool ownedCpuOps)
{
    if (!storage_ || !gate_ || !nativeContext()) return {};
    auto &s = *storage_;
    IOLockLock(gate_);
    if (!s.result.borrowAcquired || s.result.semanticAttempted ||
        s.result.mappingAttempted) {
        Result result = s.result;
        IOLockUnlock(gate_);
        return result;
    }
    s.result.semanticAttempted = true;
    s.result.phase = Phase::SemanticInput;
    if (actual.read32 || actual.read64 || actual.write32 || actual.write64 ||
        (ownedCpuOps && (actual.sha256 || actual.barrier || actual.delay_us))) {
        s.result.phase = Phase::SemanticRejected;
        Result result = s.result;
        IOLockUnlock(gate_);
        return result;
    }
    s.semantic = actual;
    s.composed = actual; // Preserve original version/reserved for validation.
    s.composed.cookie = this;
    s.composed.read32 = read32;
    s.composed.read64 = read64;
    s.composed.write32 = write32;
    s.composed.write64 = write64;
    // A forwarding wrapper must NEVER hide a missing real operation.
    s.composed.sha256 = ownedCpuOps ? ownedCpuHash : (actual.sha256 ? sha256 : nullptr);
    s.composed.prepare_claim = actual.prepare_claim ? prepareClaim : nullptr;
    s.composed.barrier = ownedCpuOps ? ownedCpuBarrier : (actual.barrier ? barrier : nullptr);
    s.composed.delay_us = ownedCpuOps ? ownedCpuDelay : (actual.delay_us ? delay : nullptr);
    s.composed.prerequisite = actual.prerequisite ? prerequisite : nullptr;
    s.composed.publish_graph = actual.publish_graph ? publishGraph : nullptr;
    s.composed.checkpoint = actual.checkpoint ? checkpoint : nullptr;
    s.composed.stopped = actual.stopped ? stopped : nullptr;
    s.composed.stage_guard = actual.stage_guard ? stageGuard : nullptr;
    s.composed.publish_record = actual.publish_record ? publishRecord : nullptr;
    s.composed.after_prepare = actual.after_prepare ? afterPrepare : nullptr;
    s.composed.retain_live = actual.retain_live ? retainLive : nullptr;
    s.result.semanticInputCaptured = true;
    s.result.phase = Phase::SemanticBinding;
    IOLockUnlock(gate_);

    // Genuine original init validation; no semantic callback or mapping is
    // invoked by fhr_init. The child remains private, so its Bound state alone
    // cannot bypass this owner's separate map/access admission.
    const auto bound = s.runtime->bind(s.composed);
    IOLockLock(gate_);
    s.result.runtime = bound;
    s.result.semanticBindReturned = true;
    s.result.semanticsBound = bound.initReturned && bound.initStatus == FHR_OK;
    s.result.ownedCpuOpsBound = ownedCpuOps && s.result.semanticsBound;
    s.result.phase = s.result.semanticsBound ? Phase::SemanticsBound : Phase::SemanticRejected;
    Result result = s.result;
    IOLockUnlock(gate_);
    return result;
}

ZornGen7MmioCallbacks26::Result ZornGen7MmioCallbacks26::capturePlatformInputs(ZornGen7PlatformMmioInputs26 &actual)
{
    if(!storage_ || !gate_ || !nativeContext())return {};
    auto &s=*storage_;IOLockLock(gate_);
    if(!s.result.borrowAcquired || s.result.platformCaptureAttempted || s.result.mappingAttempted || !s.registerMaps) {
        const auto r=s.result;IOLockUnlock(gate_);return r;
    }
    s.result.platformCaptureAttempted=true;s.result.phase=Phase::PlatformCapture;IOLockUnlock(gate_);
    const auto captured=s.registerMaps->capturePlatformInputs(actual);
    IOLockLock(gate_);s.result.platformInputsCaptured=captured.platformInputsCaptured;
    const auto r=s.result;IOLockUnlock(gate_);return r;
}
ZornGen7MmioCallbacks26::Result ZornGen7MmioCallbacks26::prepareMappings()
{
    if(!storage_ || !gate_ || !nativeContext())return {};
    auto &s=*storage_;IOLockLock(gate_);
    if(s.result.mappingAttempted){const auto r=s.result;IOLockUnlock(gate_);return r;}
    s.result.mappingAttempted=true;
    if(!s.result.semanticsBound || !s.result.platformInputsCaptured || !s.registerMaps) {
        const auto r=s.result;IOLockUnlock(gate_);return r;
    }
    s.result.phase=Phase::Mapping;IOLockUnlock(gate_);
    const auto mapped=s.registerMaps->prepareMappings();
    IOLockLock(gate_);
    for(size_t i=0;i<6;++i) {
        s.result.shapeRead[i]=mapped.shapeRead[i];s.result.mapGuardReturned[i]=mapped.mapGuardReturned[i];
        s.result.mapGuardStatus[i]=mapped.mapGuardStatus[i];s.result.mapCallReturned[i]=mapped.mapCallReturned[i];
        s.result.mapObjectReturned[i]=mapped.mapObjectReturned[i];s.result.mapViewAccepted[i]=mapped.mapViewAccepted[i];
    }
    using P=ZornGen7RegisterMaps26::Phase;
    switch(mapped.phase) {
    case P::DescriptorRejected:s.result.phase=Phase::DescriptorRejected;break;
    case P::MapGuardRejected:s.result.phase=Phase::MapGuardRejected;break;
    case P::MapUnavailable:s.result.phase=Phase::MapUnavailable;break;
    case P::MapViewRejected:s.result.phase=Phase::MapViewRejected;break;
    case P::Bound:s.result.phase=Phase::Bound;break;
    default:break;
    }
    s.result.mapsReady=mapped.mapsReady;const auto r=s.result;IOLockUnlock(gate_);return r;
}
int ZornGen7MmioCallbacks26::access(uint32_t address,unsigned width,bool write,uint64_t &value)
{
    if(!storage_ || !gate_ || !nativeContext() ||
       (width!=4 && width!=8) || (address&(width-1u)))return FHR_ARGUMENT;
    auto &s=*storage_;IOLockLock(gate_);
    const bool ready=s.result.mapsReady && s.registerMaps;IOLockUnlock(gate_);
    if(!ready)return FHR_NOT_AVAILABLE;
    const int raw=s.registerMaps->access(address,width,write,value);const auto observed=s.registerMaps->readResult();
    IOLockLock(gate_);s.result.lastAccessGuardReturned=observed.lastAccessGuardReturned;
    s.result.lastAccessGuardStatus=observed.lastAccessGuardStatus;
    s.result.lastAccessPrimitiveReturned=observed.lastAccessPrimitiveReturned;
    s.result.lastAccessObserverReturned=observed.lastAccessObserverReturned;
    s.result.lastAccessObserverStatus=observed.lastAccessObserverStatus;IOLockUnlock(gate_);return raw;
}

int ZornGen7MmioCallbacks26::read32(void *cookie, uint32_t address, uint32_t *out)
{
    if (!cookie || !out || (reinterpret_cast<uintptr_t>(out) & 3U)) return FHR_ARGUMENT;
    uint64_t value = 0;
    const int status = static_cast<ZornGen7MmioCallbacks26 *>(cookie)->access(address, 4, false, value);
    if (!status) *out = uint32_t(value);
    return status;
}
int ZornGen7MmioCallbacks26::read64(void *cookie, uint32_t address, uint64_t *out)
{
    if (!cookie || !out || (reinterpret_cast<uintptr_t>(out) & 7U)) return FHR_ARGUMENT;
    uint64_t value = 0;
    const int status = static_cast<ZornGen7MmioCallbacks26 *>(cookie)->access(address, 8, false, value);
    if (!status) *out = value;
    return status;
}
int ZornGen7MmioCallbacks26::write32(void *cookie, uint32_t address, uint32_t value)
{
    if (!cookie) return FHR_ARGUMENT;
    uint64_t wide = value;
    return static_cast<ZornGen7MmioCallbacks26 *>(cookie)->access(address, 4, true, wide);
}
int ZornGen7MmioCallbacks26::write64(void *cookie, uint32_t address, uint64_t value)
{
    if (!cookie) return FHR_ARGUMENT;
    return static_cast<ZornGen7MmioCallbacks26 *>(cookie)->access(address, 8, true, value);
}

// Exactly the original ABI's semantic call sites, with its actual immutable
// cookie. No constants replace missing functions or original 0/1 semantics.
#define ZORN_FORWARD0(method, field) \
int ZornGen7MmioCallbacks26::method(void *cookie) { \
    if (!cookie) return FHR_NOT_AVAILABLE; \
    auto *owner = static_cast<ZornGen7MmioCallbacks26 *>(cookie); \
    if (!owner->storage_ || !owner->storage_->result.semanticInputCaptured || \
        !owner->storage_->semantic.field) return FHR_NOT_AVAILABLE; \
    const auto &actual = owner->storage_->semantic; \
    return actual.field(actual.cookie); \
}
ZORN_FORWARD0(prepareClaim, prepare_claim)
ZORN_FORWARD0(barrier, barrier)
ZORN_FORWARD0(prerequisite, prerequisite)
ZORN_FORWARD0(publishGraph, publish_graph)
ZORN_FORWARD0(stopped, stopped)
ZORN_FORWARD0(publishRecord, publish_record)
ZORN_FORWARD0(afterPrepare, after_prepare)
ZORN_FORWARD0(retainLive, retain_live)
#undef ZORN_FORWARD0

#define ZORN_FORWARD1(method, field) \
int ZornGen7MmioCallbacks26::method(void *cookie, unsigned value) { \
    if (!cookie) return FHR_NOT_AVAILABLE; \
    auto *owner = static_cast<ZornGen7MmioCallbacks26 *>(cookie); \
    if (!owner->storage_ || !owner->storage_->result.semanticInputCaptured || \
        !owner->storage_->semantic.field) return FHR_NOT_AVAILABLE; \
    const auto &actual = owner->storage_->semantic; \
    return actual.field(actual.cookie, value); \
}
ZORN_FORWARD1(delay, delay_us)
ZORN_FORWARD1(checkpoint, checkpoint)
ZORN_FORWARD1(stageGuard, stage_guard)
#undef ZORN_FORWARD1

int ZornGen7MmioCallbacks26::sha256(void *cookie, const uint8_t *bytes,
    size_t count, uint8_t *digest)
{
    if (!cookie) return FHR_NOT_AVAILABLE;
    auto *owner = static_cast<ZornGen7MmioCallbacks26 *>(cookie);
    if (!owner->storage_ || !owner->storage_->result.semanticInputCaptured ||
        !owner->storage_->semantic.sha256) return FHR_NOT_AVAILABLE;
    const auto &actual = owner->storage_->semantic;
    return actual.sha256(actual.cookie, bytes, count, digest);
}

bool ZornGen7MmioCallbacks26::cpuCallbackAdmitted()
{
    if (!storage_ || !gate_ || !nativeContext()) return false;
    IOLockLock(gate_);
    const auto &s = *storage_;
    const bool admitted = s.result.ownedCpuOpsBound && s.result.borrowAcquired &&
        s.result.mapsReady && s.result.semanticsBound && s.result.attemptAdmitted &&
        !s.result.attemptReturned && s.result.phase == Phase::Running &&
        s.activeCpuThread == current_thread();
    IOLockUnlock(gate_);
    return admitted;
}

int ZornGen7MmioCallbacks26::ownedCpuHash(void *cookie, const uint8_t *bytes,
    size_t count, uint8_t *digest)
{
    if (!cookie || !bytes || !digest || !count ||
        reinterpret_cast<uintptr_t>(bytes) > UINTPTR_MAX - count)
        return 1;
    auto *owner = static_cast<ZornGen7MmioCallbacks26 *>(cookie);
    if (!owner->cpuCallbackAdmitted()) return 1;
    // Original algorithm, actual bytes and real output; no allocator/provider
    // or hardware ownership claim. Firmware identity remains checked by FHR.
    NativeAdrenoSha256::hash(bytes, count, digest);
    return 0;
}

int ZornGen7MmioCallbacks26::ownedCpuBarrier(void *cookie)
{
    if (!cookie || !static_cast<ZornGen7MmioCallbacks26 *>(cookie)->cpuCallbackAdmitted())
        return 1;
    orderedIo(); // Same genuine dsb sy as the retained original CPU service.
    return 0;
}

int ZornGen7MmioCallbacks26::ownedCpuDelay(void *cookie, unsigned us)
{
    if (!cookie || (us != 1 && us != 10)) return 1;
    auto *owner = static_cast<ZornGen7MmioCallbacks26 *>(cookie);
    if (!owner->cpuCallbackAdmitted()) return 1;
    IODelay(us);
    return owner->cpuCallbackAdmitted() ? 0 : 1;
}

ZornGen7MmioCallbacks26::Result ZornGen7MmioCallbacks26::attempt()
{
    if (!storage_ || !gate_ || !nativeContext()) return {};
    auto &s = *storage_;
    IOLockLock(gate_);
    if (!s.result.mapsReady || !s.result.semanticsBound || s.result.attemptAdmitted) {
        Result result = s.result;
        IOLockUnlock(gate_);
        return result;
    }
    s.result.attemptAdmitted = true;
    s.result.phase = Phase::Running;
    s.activeCpuThread = current_thread();
    IOLockUnlock(gate_);
    const auto returned = s.runtime->attempt();
    IOLockLock(gate_);
    s.result.runtime = returned;
    s.activeCpuThread = THREAD_NULL;
    s.result.attemptReturned = true;
    s.result.phase = Phase::Returned;
    Result result = s.result;
    IOLockUnlock(gate_);
    return result;
}

ZornGen7MmioCallbacks26::Result ZornGen7MmioCallbacks26::readResult()
{
    if (!storage_ || !gate_ || !nativeContext()) return {};
    IOLockLock(gate_);
    Result result = storage_->result;
    IOLockUnlock(gate_);
    return result;
}

void ZornGen7MmioCallbacks26::free()
{
    if (pinned_) return;
    if (storage_) { IOFree(storage_, sizeof(Storage)); storage_ = nullptr; }
    OSObject::free();
}
