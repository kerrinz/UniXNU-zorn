// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <IOKit/IOService.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOLocks.h>
class ZornGen7DarwinBoardOwner;

// This is a distinct, immutable read/write clock-window authorization. The
// existing narrow GCC read-only guard cannot be passed in its place. Actual
// code/cookie and exclusive power/security/clock ownership must stay valid for
// the entire retained clock-owner lifetime, including its native clock calls.
// Nothing here manufactures that authorization from DT or descriptor shape.
// The private unmanaged-controller source path also requires exclusion of
// concurrent native PMinit/PMstop while its CCF PM cell is cached. A local
// observation of pm_vars==NULL does not itself establish that lifetime right.
struct ZornGen7ClockWindowAuthority26 {
    void *cookie = nullptr;
    int (*authorizeRetainedReadWriteWindow)(void *, IOService &,
        IOMemoryDescriptor &, uint64_t actualPhysical, size_t actualBytes) = nullptr;
};

class ZornGen7ClockResources26 final : public OSObject {
    OSDeclareDefaultStructors(ZornGen7ClockResources26);
public:
    static IOReturn create(IOService &actualPlatform, IORegistryEntry &actualRoot,
        OSObject &actualStableTreeAndAuthorityOwner,
        const ZornGen7ClockWindowAuthority26 &,
        ZornGen7ClockResources26 *&actualPartialOutput);
    // Actual node/resource construction, checked native mappings, then binding
    // to the same platform's clock owner. Exactly one attempt; partial nubs,
    // descriptors and maps survive failure. No clock operation is invoked.
    IOReturn prepareAndBind(ZornGen7DarwinBoardOwner &);
    struct Result {
        bool attempted = false, nodeFound[2] = {}, reusedProvider[2] = {};
        bool resourceReturned[2] = {}, descriptorFound[2] = {};
        IOReturn resourceStatus[2] = {kIOReturnNotReady, kIOReturnNotReady};
        bool authorityReturned[2] = {}, mappingReturned[2] = {}, viewAccepted[2] = {};
        int authorityStatus[2] = {}; // Only valid with authorityReturned.
        bool bindReturned = false;
        IOReturn bindStatus = kIOReturnNotReady;
    };
    Result readResult();
    void free() override;
private:
    friend class ZornGen7InactiveOwner26;
    // Fresh,unmatched native nubs are created and held by this owner. Mapping
    // success is not a power/security grant or proof of register accessibility.
    static IOReturn createNativeOwned(IOService &,IORegistryEntry &,OSObject &,ZornGen7ClockResources26 *&);
    static IOReturn createImpl(IOService &,IORegistryEntry &,OSObject &,
        const ZornGen7ClockWindowAuthority26 &,ZornGen7ClockResources26 *&,bool nativeOwned);
    struct Storage;
    Storage *storage_ = nullptr;
    IOLock *gate_ = nullptr;
    bool pinned_ = false;
};
