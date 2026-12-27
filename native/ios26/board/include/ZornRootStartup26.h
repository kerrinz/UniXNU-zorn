// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "ZornUfsOwner26.h"
#include <IOKit/IOService.h>
#include <IOKit/IOPlatformExpert.h>

// Independent, uninstalled producer. This object owns references/lifetime,
// never grants controller/DMA/SMMU authority by retaining an object or matching
// a descriptor. Caller supplies the genuine exclusive handoff owner and keeps
// scope and topology exclusive/stable. A standard native nub may populate an
// absent resource property under that exclusion; captured arrays/descriptors
// then stay immutable for the retained lifetime. Actual
// device execution still requires a separately authorized runtime composition.
// The actual handoff/provenance/publication-exclusion prerequisites must hold
// before staging becomes visible to any root lookup, not after stage returns.
// All methods require a normal preemptible noninterrupt kernel thread.
class ZornRootStartup26 final : public OSObject {
    OSDeclareDefaultStructors(ZornRootStartup26);
public:
    struct RootInputs {
        int reservedMdevIndex;
        uint64_t authorizedByteStart;
        uint64_t authorizedBytes;
    };
    enum class Phase { Unavailable, Retained, RootInputRejected, RegistryLookup,
        PlatformNodeInput, PlatformNubAllocate, PlatformNubInit,
        PlatformNubAttach, PlatformNubResources, ResourceProperty,
        ResourceDescriptor, OwnerConstruction, RootStaging, InputsStaged };
    struct Result {
        Phase phase = Phase::Unavailable;
        bool attempted = false;
        bool registryLookupReturned[2] = {}, registryNodeFound[2] = {};
        bool reusedProvider[2] = {};
        bool nubAllocated[2] = {};
        bool nubInitReturned[2] = {}, nubInitialized[2] = {};
        bool nubAttachReturned[2] = {}, nubAttached[2] = {};
        bool nubResourcesReturned[2] = {};
        IOReturn nubResourcesStatus[2] = {kIOReturnNotReady, kIOReturnNotReady};
        bool resourceCountReturned[2] = {};
        unsigned resourceCount[2] = {};
        unsigned retainedResourceMask = 0;
        bool ownerConstructionReturned = false;
        IOReturn ownerConstructionStatus = kIOReturnNotReady;
        bool stagingReturned = false;
        bool inputsStaged = false; // CPU configuration only, not hardware ready
    };
    static IOReturn create(IOService &actualPlatform,
                           OSObject &actualExclusiveHandoffOwner,
                           ZornRootStartup26 *&output);
    // Scope owner retains the real installed-image provenance and immutable
    // window/index/publication-exclusion contract; no guessed/default region.
    Result stageWithProviders(IOService &actualUfsProvider,
                               IOService &actualSmmuProvider,
                               const RootInputs &actualInputs,
                               OSObject &actualImageScopeOwner);
    // Nodes must be genuine unpublished/unconsumed DT-plane entries with
    // stable ancestry. init(from,gIODTPlane) transfers links; nubs remain
    // unregistered/unstarted and retained on every partial outcome.
    Result stageWithNodes(IORegistryEntry &actualUfsNode,
                           IORegistryEntry &actualSmmuNode,
                           const RootInputs &actualInputs,
                           OSObject &actualImageScopeOwner);
    // Lookups are relative to the actual qualified native DT root supplied
    // and held stable by the real handoff owner. Existing attached services
    // are reused; only raw unconsumed nodes undergo init/DT-link transfer.
    // Mixed raw/service input is supported without a second attempt. This
    // does not select/install a boot caller or supply missing scope/authority.
    Result stageFromRegistry(IORegistryEntry &actualNativeDtRoot,
                             const RootInputs &actualInputs,
                             OSObject &actualImageScopeOwner);
    Result readResult(); // staging snapshot only, not current device health
    void free() override;
private:
    IOLock *gate_ = nullptr;
    IOService *platform_ = nullptr;
    OSObject *handoffOwner_ = nullptr, *imageScopeOwner_ = nullptr;
    IORegistryEntry *inputNode_[2] = {}, *inputParent_[2] = {};
    IORegistryEntry *registryRoot_ = nullptr, *registryNode_[2] = {};
    OSObject *registryResourceProperty_[2] = {};
    IOPlatformDevice *nub_[2] = {};
    IOService *provider_[2] = {};
    OSObject *resourceProperty_[2] = {};
    IOMemoryDescriptor *resource_[2] = {};
    RootInputs inputs_ = {-1, 0, 0}; // unavailable; never a supplied window
    ZornUfsOwner26 *owner_ = nullptr;
    Result result_;
    bool beginLocked(const RootInputs &, OSObject &);
    void captureAndStageLocked(IOService &, IOService &);
    void resolveNodesAndStageLocked(IORegistryEntry &, IORegistryEntry &,
                                    bool allowExistingServices);
    static void trace(OSObject &, const char *);
};
