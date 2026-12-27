// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornRootStartup26.h"
#include "ZornHfsImage26.h"
#include "ZornRootRegistryNames26.h"
#include "GccUfs.h"
#include <IOKit/IOKitKeys.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <libkern/c++/OSArray.h>
#include <machine/machine_routines.h>
#include <kern/sched_prim.h>

OSDefineMetaClassAndStructors(ZornRootStartup26, OSObject);
namespace {
bool creationContext() {
    return preemption_enabled() && !ml_at_interrupt_context();
}
// Identity/coverage of the actual retained initializer's consumed apertures.
// GccUfs.h supplies UFS; smmuBypassStream maps the second exact source range.
// These scalars do not construct a descriptor, map or hardware permission.
constexpr struct { uint64_t physical, bytes; } required[] = {
    {UFS_HC_BASE, UFS_HC_SIZE},
    {0x15000000ULL, 0xd0000},
};
}

IOReturn ZornRootStartup26::create(IOService &actualPlatform,
                                  OSObject &actualHandoffOwner,
                                  ZornRootStartup26 *&output) {
    if (output || !creationContext()) return kIOReturnBadArgument;
    auto *creator = new ZornRootStartup26;
    if (!creator) return kIOReturnNoMemory;
    if (!creator->init()) { creator->release(); return kIOReturnError; }
    creator->retain();
    actualPlatform.retain();
    actualHandoffOwner.retain();
    creator->platform_ = &actualPlatform;
    creator->handoffOwner_ = &actualHandoffOwner;
    creator->result_.phase = Phase::Retained;
    output = creator;
    creator->gate_ = IOLockAlloc();
    return creator->gate_ ? kIOReturnSuccess : kIOReturnNoMemory;
}

bool ZornRootStartup26::beginLocked(const RootInputs &inputs,
                                   OSObject &actualScopeOwner) {
    if (result_.attempted) return false;
    result_.attempted = true;
    result_.phase = Phase::RootInputRejected;
    if (!ZornHfsImage26::window(inputs.reservedMdevIndex,
                                inputs.authorizedByteStart,
                                inputs.authorizedBytes)) return false;
    actualScopeOwner.retain();
    imageScopeOwner_ = &actualScopeOwner;
    inputs_ = inputs;
    return true;
}

void ZornRootStartup26::captureAndStageLocked(IOService &ufs,
                                             IOService &smmu) {
    IOService *supplied[2] = {&ufs, &smmu};
    result_.phase = Phase::ResourceProperty;
    OSArray *arrays[2] = {};
    for (unsigned i = 0; i < 2; ++i) {
        supplied[i]->retain();
        provider_[i] = supplied[i];
        // OSPtr is an actual OSSharedPtr in this target. Transfer its +1
        // reference into permanent retained storage, not a temporary borrow.
        resourceProperty_[i] = supplied[i]->copyProperty(gIODeviceMemoryKey).detach();
        arrays[i] = OSDynamicCast(OSArray, resourceProperty_[i]);
        if (arrays[i]) {
            result_.resourceCount[i] = arrays[i]->getCount();
            result_.resourceCountReturned[i] = true;
        }
    }
    if (!arrays[0] || !arrays[1]) return;
    result_.phase = Phase::ResourceDescriptor;
    for (unsigned role = 0; role < 2; ++role) {
        IOMemoryDescriptor *found = nullptr;
        for (unsigned i = 0; i < result_.resourceCount[role]; ++i) {
            // IODeviceMemory's real range factory can produce an
            // IOGeneralMemoryDescriptor, so test the genuine base type.
            auto *descriptor = OSDynamicCast(IOMemoryDescriptor,
                                             arrays[role]->getObject(i));
            if (!descriptor) continue;
            const uint64_t length = descriptor->getLength();
            if (length < required[role].bytes) continue;
            IOByteCount contiguous = 0;
            const uint64_t physical = descriptor->getPhysicalSegment(
                0, &contiguous, kIOMemoryMapperNone);
            if (physical > required[role].physical) continue;
            const uint64_t offset = required[role].physical - physical;
            if (offset > length || required[role].bytes > length - offset ||
                offset > contiguous || required[role].bytes > contiguous - offset)
                continue;
            if (found) return; // ambiguous real covering descriptors
            found = descriptor;
        }
        if (!found) return;
        found->retain();
        resource_[role] = found;
        result_.retainedResourceMask |= 1U << role;
    }
    result_.phase = Phase::OwnerConstruction;
    result_.ownerConstructionStatus = ZornUfsOwner26::create(
        *handoffOwner_, *this, trace, owner_);
    result_.ownerConstructionReturned = true;
    if (result_.ownerConstructionStatus != kIOReturnSuccess) return;
    result_.phase = Phase::RootStaging;
    result_.inputsStaged = owner_->stageRoot(inputs_.reservedMdevIndex,
        inputs_.authorizedByteStart, inputs_.authorizedBytes);
    result_.stagingReturned = true;
    if (result_.inputsStaged) result_.phase = Phase::InputsStaged;
    // No prepare/bind call here. Only the original unselected root hook can
    // invoke those as soon as staging is visible; the real external handoff
    // must already be established by the caller before this publication.
}

ZornRootStartup26::Result ZornRootStartup26::stageWithProviders(
    IOService &ufs, IOService &smmu, const RootInputs &inputs,
    OSObject &scopeOwner) {
    if (!gate_ || !creationContext()) return {};
    IOLockLock(gate_);
    if (beginLocked(inputs, scopeOwner)) captureAndStageLocked(ufs, smmu);
    const Result result = result_;
    IOLockUnlock(gate_);
    return result;
}

void ZornRootStartup26::resolveNodesAndStageLocked(
    IORegistryEntry &ufs, IORegistryEntry &smmu, bool allowExisting) {
    result_.phase = Phase::PlatformNodeInput;
    auto *expert = OSDynamicCast(IODTPlatformExpert, platform_);
    IORegistryEntry *nodes[2] = {&ufs, &smmu};
    IOService *existing[2] = {OSDynamicCast(IOService, nodes[0]),
                              OSDynamicCast(IOService, nodes[1])};
    // XNU MakeReferenceTable imports raw DT entries as exact IOService
    // objects,attached only to gIODTPlane. They are node inputs,not an
    // already attached provider. Preserve all existing subclass/service-plane
    // admission checks;create a real IOPlatformDevice through the existing
    // init/attach/getResources path for these actual raw DT nodes.
    for (unsigned i = 0; i < 2; ++i) {
        if (existing[i] && existing[i]->getMetaClass() == IOService::metaClass &&
            nodes[i]->inPlane(gIODTPlane) && !nodes[i]->inPlane(gIOServicePlane))
            existing[i] = nullptr;
    }
    if (nodes[0] == nodes[1] ||
        (!allowExisting && (existing[0] || existing[1])) ||
        ((!existing[0] || !existing[1]) && !expert)) return;
    // Hold both actual nodes and their real DT ancestry before any transfer.
    for (unsigned i = 0; i < 2; ++i) {
        nodes[i]->retain();
        inputNode_[i] = nodes[i];
        inputParent_[i] = nodes[i]->copyParentEntry(gIODTPlane).detach();
        if (!inputParent_[i]) return;
    }
    IOService *resolved[2] = {};
    for (unsigned i = 0; i < 2; ++i) {
        if (existing[i]) {
            auto *parent = existing[i]->getProvider();
            if (!parent) return; // actual attached provider required
            result_.reusedProvider[i] = true;
            auto *platformDevice = OSDynamicCast(IOPlatformDevice, existing[i]);
            if (platformDevice && expert && parent == expert) {
                // The actual standard nub resource producer, bound to this
                // real expert. No init, attach, start, registration or guessed
                // resource factory on an existing service. Other services
                // must already carry the frozen real property we capture.
                registryResourceProperty_[i] = existing[i]->copyProperty(
                    gIODeviceMemoryKey).detach();
                if (registryResourceProperty_[i] && !OSDynamicCast(
                        OSArray, registryResourceProperty_[i])) return;
                // Never replace/repair an existing property or manufacture a
                // descriptor. The real standard producer handles absence;
                // the subsequent actual capture still rejects no resources.
                if (!registryResourceProperty_[i]) {
                    result_.phase = Phase::PlatformNubResources;
                    result_.nubResourcesStatus[i] =
                        platformDevice->IOPlatformDevice::getResources();
                    result_.nubResourcesReturned[i] = true;
                    if (result_.nubResourcesStatus[i]) return;
                }
            }
            resolved[i] = existing[i];
            continue;
        }
        result_.phase = Phase::PlatformNubAllocate;
        nub_[i] = new IOPlatformDevice;
        if (!nub_[i]) return;
        result_.nubAllocated[i] = true;
        result_.phase = Phase::PlatformNubInit;
        result_.nubInitialized[i] = nub_[i]->init(nodes[i], gIODTPlane);
        result_.nubInitReturned[i] = true;
        if (!result_.nubInitialized[i]) return;
        result_.phase = Phase::PlatformNubAttach;
        result_.nubAttached[i] = nub_[i]->attach(expert);
        result_.nubAttachReturned[i] = true;
        if (!result_.nubAttached[i]) return;
        result_.phase = Phase::PlatformNubResources;
        result_.nubResourcesStatus[i] = nub_[i]->getResources();
        result_.nubResourcesReturned[i] = true;
        if (result_.nubResourcesStatus[i]) return;
        resolved[i] = nub_[i];
    }
    captureAndStageLocked(*resolved[0], *resolved[1]);
}

ZornRootStartup26::Result ZornRootStartup26::stageWithNodes(
    IORegistryEntry &ufs, IORegistryEntry &smmu, const RootInputs &inputs,
    OSObject &scopeOwner) {
    if (!gate_ || !creationContext()) return {};
    IOLockLock(gate_);
    if (beginLocked(inputs, scopeOwner)) resolveNodesAndStageLocked(ufs, smmu, false);
    const Result result = result_;
    IOLockUnlock(gate_);
    return result;
}

ZornRootStartup26::Result ZornRootStartup26::stageFromRegistry(
    IORegistryEntry &actualRoot, const RootInputs &inputs, OSObject &scopeOwner) {
    if (!gate_ || !creationContext()) return {};
    IOLockLock(gate_);
    if (beginLocked(inputs, scopeOwner)) {
        actualRoot.retain();
        registryRoot_ = &actualRoot;
        result_.phase = Phase::RegistryLookup;
        for (unsigned i = 0; i < 2; ++i) {
            registryNode_[i] = IORegistryEntry::fromPath(
                ZornRootRegistry26::Paths[i], gIODTPlane,
                nullptr, nullptr, registryRoot_).detach();
            result_.registryLookupReturned[i] = true;
            result_.registryNodeFound[i] = registryNode_[i] != nullptr;
        }
        if (registryNode_[0] && registryNode_[1])
            resolveNodesAndStageLocked(*registryNode_[0], *registryNode_[1], true);
    }
    const Result result = result_;
    IOLockUnlock(gate_);
    return result;
}

void ZornRootStartup26::trace(OSObject &actualContext, const char *stage) {
    // This actual creator is retained by ZornUfsOwner26. The resident kernel
    // IOLog implementation needs no UFS or old framebuffer/DAIF adapter.
    (void)actualContext;
    IOLog("%s\n", stage);
}

ZornRootStartup26::Result ZornRootStartup26::readResult() {
    if (!creationContext()) return {};
    if (!gate_) return result_;
    IOLockLock(gate_);
    const Result result = result_;
    IOLockUnlock(gate_);
    return result;
}

void ZornRootStartup26::free() {
    // Only pre-init failure reaches free. Every initialized creator self-pins
    // before actual provider/scope/callback borrows, including lock failure.
    OSObject::free();
}
