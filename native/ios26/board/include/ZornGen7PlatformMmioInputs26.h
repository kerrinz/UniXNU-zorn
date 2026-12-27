// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <libkern/c++/OSObject.h>
#include <IOKit/IOService.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOLocks.h>

class ZornGen7MmioCallbacks26;
class ZornGen7InactiveOwner26;

// Actual native metadata objects for the GPU-SMMU and GCC domains only.
// Root/platform/tree-owner lifetimes are retained, not inferred from ranges.
// The caller freezes actual DT topology and resource properties, serializes
// this composition and owns hardware/code independently; retention does not
// establish that condition. Raw nodes must be unpublished/exclusive because
// native IOPlatformDevice::init transfers their real DT-plane links.
// No native operation below is authorized for execution by compilation.
class ZornGen7PlatformMmioInputs26 final : public OSObject {
    OSDeclareDefaultStructors(ZornGen7PlatformMmioInputs26);
public:
    enum class Phase { Unavailable, Retained, Lookup, Provider,
                       Allocate, Initialize, Attach, Resources,
                       Descriptor, Ready, Borrow };
    struct Result {
        Phase phase = Phase::Unavailable;
        bool lookupReturned[2] = {}, nodeFound[2] = {};
        bool reusedProvider[2] = {}, allocated[2] = {};
        bool initReturned[2] = {}, initialized[2] = {};
        bool attachReturned[2] = {}, attached[2] = {};
        bool resourceCallReturned[2] = {};
        IOReturn resourceStatus[2] = {kIOReturnNotReady, kIOReturnNotReady};
        bool propertyRead[2] = {}, arrayFound[2] = {};
        uint32_t descriptorCount[2] = {}; // Actual property count, not permission.
        bool descriptorFound[2] = {}, ambiguousDescriptor[2] = {};
        bool ready = false, borrowAttempted = false, borrowAcquired = false;
        bool originalPeerLookupReturned[2] = {}, originalPeerMatches[2] = {};
    };
    static IOReturn create(IOService &actualPlatform,
                           IORegistryEntry &actualNativeDtRoot,
                           OSObject &actualStableTreeAndHardwareOwner,
                           ZornGen7PlatformMmioInputs26 *&actualPartialOutput);
    Result readResult();
    void free() override;
private:
    friend class ZornGen7MmioCallbacks26;
    friend class ZornGen7RegisterMaps26;
    friend class ZornGen7InactiveOwner26;
    bool borrowForSmmuStartup(IOService &actualPlatform,IORegistryEntry &actualRoot,
        OSObject &actualBorrower,IOService *const (&actualOriginalProviders)[2],
        IOService *&actualController,IOMemoryDescriptor *&actualDescriptor);
    bool resolve();
    bool borrowForMmio(OSObject &actualBorrower,
                        IOService *const (&actualOriginalProviders)[2],
                        IOService *(&providers)[2],
                        IOMemoryDescriptor *(&descriptors)[2]);
    struct Storage;
    Storage *storage_ = nullptr;
    IORecursiveLock *gate_ = nullptr;
    bool pinned_ = false;
};
