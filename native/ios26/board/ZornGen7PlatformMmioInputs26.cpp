// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornGen7PlatformMmioInputs26.h"
#include "ZornGen7NativeDtEntry26.h"
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IOKitKeys.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOLib.h>
#include <libkern/c++/OSArray.h>
#include <kern/sched_prim.h>
#include <machine/machine_routines.h>

OSDefineMetaClassAndStructors(ZornGen7PlatformMmioInputs26, OSObject);
namespace {
constexpr const char *paths[2] = {"arm-io/gpu-smmu", "gcc"};
constexpr const char *originalPaths[2] = {"arm-io/gpu", "arm-io/gmu"};
// Match the actual full declarations. GCC's smaller read-only mapping is a
// later real descriptor subview, not a fabricated shortened descriptor.
constexpr uint64_t physical[2] = {0x3da0000, 0x100000};
constexpr uint64_t lengths[2] = {0x40000, 0x1f4200};
bool nativeContext()
{
    return preemption_enabled() && !ml_at_interrupt_context();
}
}

struct ZornGen7PlatformMmioInputs26::Storage {
    IOService *platform = nullptr;
    IORegistryEntry *root = nullptr;
    OSObject *treeAndHardwareOwner = nullptr;
    IORegistryEntry *nodes[2] = {}, *parents[2] = {}, *originalPeers[2] = {};
    IOService *providers[2] = {};
    IOPlatformDevice *nubs[2] = {};
    OSObject *properties[2] = {}, *existingProperties[2] = {};
    IOMemoryDescriptor *descriptors[2] = {};
    OSObject *borrower = nullptr; // Borrower is self-pinned; no new lease.
    OSObject *smmuStartupBorrower=nullptr;
    IORegistryEntry *smmuStartupPeers[2]{};
    bool smmuStartupAttempted=false;
    bool attempted = false;
    Result result;
    static void *operator new(size_t, void *p) noexcept { return p; }
};

IOReturn ZornGen7PlatformMmioInputs26::create(IOService &platform,
    IORegistryEntry &root, OSObject &treeOwner,
    ZornGen7PlatformMmioInputs26 *&output)
{
    if (output || !nativeContext()) return kIOReturnBadArgument;
    auto *owner = new ZornGen7PlatformMmioInputs26;
    if (!owner) return kIOReturnNoMemory;
    if (!owner->init()) { owner->release(); return kIOReturnError; }
    owner->retain();
    owner->pinned_ = true;
    output = owner;
    // Retain before any registry lookup or transfer. Failed later allocation
    // does not silently release a borrowed root/context.
    platform.retain();
    root.retain();
    treeOwner.retain();
    void *bytes = IOMallocZero(sizeof(Storage));
    if (!bytes) return kIOReturnNoMemory;
    owner->storage_ = new(bytes) Storage;
    auto &s = *owner->storage_;
    s.platform = &platform;
    s.root = &root;
    s.treeAndHardwareOwner = &treeOwner;
    s.result.phase = Phase::Retained;
    owner->gate_ = IORecursiveLockAlloc();
    if (!owner->gate_) return kIOReturnNoMemory;
    return owner->resolve() ? kIOReturnSuccess : kIOReturnNotReady;
}

bool ZornGen7PlatformMmioInputs26::resolve()
{
    if (!storage_ || !gate_ || !nativeContext()) return false;
    auto &s = *storage_;
    IORecursiveLockLock(gate_);
    if (s.attempted) {
        const bool ready = s.result.ready;
        IORecursiveLockUnlock(gate_);
        return ready;
    }
    s.attempted = true;
    auto *expert = OSDynamicCast(IODTPlatformExpert, s.platform);
    for (unsigned i = 0; i < 2; ++i) {
        s.result.phase = Phase::Lookup;
        s.nodes[i] = IORegistryEntry::fromPath(paths[i], gIODTPlane,
                                              nullptr, nullptr, s.root);
        s.result.lookupReturned[i] = true;
        s.result.nodeFound[i] = s.nodes[i] != nullptr;
        if (!s.nodes[i]) goto retained;
        s.parents[i] = s.nodes[i]->copyParentEntry(gIODTPlane);
        if (!s.parents[i]) goto retained;
        s.result.phase = Phase::Provider;
        auto *existing=OSDynamicCast(IOService,s.nodes[i]);
        if(ZornGen7NativeDtEntry26::canPromote(*s.nodes[i]))existing=nullptr;
        if (existing) {
            auto *parent = existing->getProvider();
            if (!parent) goto retained;
            s.result.reusedProvider[i] = true;
            if (auto *native = OSDynamicCast(IOPlatformDevice, existing)) {
                if (expert && parent == expert) {
                    s.existingProperties[i] = existing->copyProperty(gIODeviceMemoryKey);
                    if (s.existingProperties[i] && !OSDynamicCast(OSArray, s.existingProperties[i]))
                        goto retained;
                    if (!s.existingProperties[i]) {
                        s.result.phase = Phase::Resources;
                        s.result.resourceStatus[i] = native->IOPlatformDevice::getResources();
                        s.result.resourceCallReturned[i] = true;
                        if (s.result.resourceStatus[i]) goto retained;
                    }
                }
            }
            existing->retain();
            s.providers[i] = existing;
        } else {
            if (!expert || !ZornGen7NativeDtEntry26::canPromote(*s.nodes[i])) goto retained;
            s.result.phase = Phase::Allocate;
            s.nubs[i] = new IOPlatformDevice;
            if (!s.nubs[i]) goto retained;
            s.result.allocated[i] = true;
            s.result.phase = Phase::Initialize;
            s.result.initialized[i] = s.nubs[i]->init(s.nodes[i], gIODTPlane);
            s.result.initReturned[i] = true;
            if (!s.result.initialized[i]) goto retained;
            s.result.phase = Phase::Attach;
            s.result.attached[i] = s.nubs[i]->attach(expert);
            s.result.attachReturned[i] = true;
            if (!s.result.attached[i]) goto retained;
            s.result.phase = Phase::Resources;
            s.result.resourceStatus[i] = s.nubs[i]->getResources();
            s.result.resourceCallReturned[i] = true;
            if (s.result.resourceStatus[i]) goto retained;
            s.providers[i] = s.nubs[i];
        }
        s.result.phase = Phase::Descriptor;
        s.properties[i] = s.providers[i]->copyProperty(gIODeviceMemoryKey);
        s.result.propertyRead[i] = true;
        auto *array = OSDynamicCast(OSArray, s.properties[i]);
        s.result.arrayFound[i] = array != nullptr;
        if (!array) goto retained;
        s.result.descriptorCount[i] = array->getCount();
        IOMemoryDescriptor *found = nullptr;
        for (unsigned j = 0; j < s.result.descriptorCount[i]; ++j) {
            auto *descriptor = OSDynamicCast(IOMemoryDescriptor, array->getObject(j));
            if (!descriptor || descriptor->getLength() != lengths[i]) continue;
            IOByteCount contiguous = 0;
            const auto address = descriptor->getPhysicalSegment(0, &contiguous, kIOMemoryMapperNone);
            if (address != physical[i] || contiguous < lengths[i]) continue;
            if (found) { s.result.ambiguousDescriptor[i] = true; goto retained; }
            found = descriptor;
        }
        if (!found) goto retained;
        found->retain();
        s.descriptors[i] = found;
        s.result.descriptorFound[i] = true;
    }
    s.result.ready = true;
    s.result.phase = Phase::Ready;
retained:
    const bool ready = s.result.ready;
    IORecursiveLockUnlock(gate_);
    return ready;
}

bool ZornGen7PlatformMmioInputs26::borrowForSmmuStartup(IOService &platform,IORegistryEntry &root,
    OSObject &borrower,IOService *const (&existing)[2],IOService *&controller,IOMemoryDescriptor *&descriptor)
{
    if(!storage_ || !gate_ || !nativeContext() || controller || descriptor)return false;
    auto &s=*storage_;IORecursiveLockLock(gate_);
    auto finish=[&](bool r){IORecursiveLockUnlock(gate_);return r;};
    if(!s.result.ready || s.smmuStartupAttempted || s.platform!=&platform || s.root!=&root)return finish(false);
    s.smmuStartupAttempted=true;
    for(size_t i=0;i<2;++i) {
        s.smmuStartupPeers[i]=IORegistryEntry::fromPath(originalPaths[i],gIODTPlane,nullptr,nullptr,s.root);
        if(!s.smmuStartupPeers[i] || s.smmuStartupPeers[i]!=existing[i])return finish(false);
    }
    // Independent borrow slot; original MMIO borrower remains available and
    // keeps its own access/lifetime checks. This exposes no public address.
    if(!s.providers[0] || !s.descriptors[0])return finish(false);
    s.smmuStartupBorrower=&borrower;controller=s.providers[0];descriptor=s.descriptors[0];
    return finish(true);
}
bool ZornGen7PlatformMmioInputs26::borrowForMmio(OSObject &borrower,
    IOService *const (&existing)[2], IOService *(&providers)[2],
    IOMemoryDescriptor *(&descriptors)[2])
{
    if (!storage_ || !gate_ || !nativeContext()) return false;
    auto &s = *storage_;
    IORecursiveLockLock(gate_);
    if (!s.result.ready || s.result.borrowAttempted) {
        IORecursiveLockUnlock(gate_);
        return false;
    }
    s.result.borrowAttempted = true;
    s.result.phase = Phase::Borrow;
    // Tie this input to the same actual native composition as the original
    // GPU/GMU objects, not another root containing matching scalar ranges.
    // This identity check is NOT hardware exclusion or an access grant.
    for (unsigned i = 0; i < 2; ++i) {
        s.originalPeers[i] = IORegistryEntry::fromPath(originalPaths[i], gIODTPlane,
                                                     nullptr, nullptr, s.root);
        s.result.originalPeerLookupReturned[i] = true;
        s.result.originalPeerMatches[i] = s.originalPeers[i] && s.originalPeers[i] == existing[i];
        if (!s.result.originalPeerMatches[i]) {
            IORecursiveLockUnlock(gate_);
            return false;
        }
    }
    s.borrower = &borrower;
    for (unsigned i = 0; i < 2; ++i) {
        providers[i] = s.providers[i];
        descriptors[i] = s.descriptors[i];
    }
    s.result.borrowAcquired = true;
    IORecursiveLockUnlock(gate_);
    return true;
}

ZornGen7PlatformMmioInputs26::Result ZornGen7PlatformMmioInputs26::readResult()
{
    if (!storage_ || !gate_ || !nativeContext()) return {};
    IORecursiveLockLock(gate_);
    Result result = storage_->result;
    IORecursiveLockUnlock(gate_);
    return result;
}

void ZornGen7PlatformMmioInputs26::free()
{
    if (pinned_) return;
    if (storage_) { IOFree(storage_, sizeof(Storage)); storage_ = nullptr; }
    OSObject::free();
}
