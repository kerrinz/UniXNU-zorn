/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
#include <IOKit/IOService.h>
#include <IOKit/IOMemoryDescriptor.h>
extern "C" {
#include "ZornCommandDbFile.h"
}
class ZornGen7CommandDbReadIntent26;
struct ZornGen7CommandDbCapturedStatus26;
class ZornGen7InactiveOwner26;
class ZornGen7CommandDbResources26;
// The real platform implementation must establish stable firmware contents,
// current CPU read rights, writeback-compatible aliases and exclusion from
// ordinary allocations for this retained physical extent. The native no-map
// property or an IODeviceMemory descriptor supplies none of those conditions.
struct ZornGen7CommandDbReadAuthority26 {
    void *cookie=nullptr;
    int (*authorizeStableWritebackRead)(void *,IOService &,IOMemoryDescriptor &,
        uint64_t actualPhysical,size_t actualBytes)=nullptr;
};
class ZornGen7CommandDbRegion26 final : public OSObject {
    OSDeclareDefaultStructors(ZornGen7CommandDbRegion26)
public:
    // Bounded private-copy observation only,not a live clock resource reader.
    // No conversion to Resources26/Snapshot26 or hardware readiness exists.
    struct Observation {
        bool decoderReturned=false,headerObserved=false;
        ZornCommandDbFileStatus status=ZCDF_ARGUMENT;
        uint32_t observedVersion=0;size_t copiedBytes=0,entryCount=0;
    };
    struct Result {
        bool attempted=false,nodeFound=false,providerReused=false;
        bool resourcesReturned=false,descriptorFound=false,authorityReturned=false;
        IOReturn resourcesReturn=0;int authorityReturn=0;
        uint64_t declaredPhysical=0,declaredBytes=0;
        bool ownedVmBoundsObserved=false,outsideOwnedVm=false;
        uint64_t actualOwnedVmBase=0,actualOwnedVmBytes=0;
        bool mappingReturned=false,mappingAccepted=false,bufferReturned=false,copyReturned=false;
        size_t copiedBytes=0;
        bool readIntentReturned=false;IOReturn readIntentReturn=kIOReturnNotReady;
        bool snapshotReturned=false;
        IOReturn snapshotReturn=0;
    };
    static IOReturn create(IOService &actualPlatform,IORegistryEntry &actualNativeRoot,
        OSObject &actualStableTreeAndReadAuthorityOwner,const ZornGen7CommandDbReadAuthority26 &,
        uint32_t independentlyExpectedVersion,ZornGen7CommandDbRegion26 *&);
    static IOReturn createForResources(IOService &,IORegistryEntry &,OSObject &,
        const ZornGen7CommandDbReadAuthority26 &,ZornGen7CommandDbRegion26 *&);
    IOReturn prepareResourceReader(ZornGen7InactiveOwner26 &,ZornGen7CommandDbResources26 *&);
    // One real read-only WB map, one complete byte copy, then the existing
    // owned snapshot decoder/binder. No file I/O or synthesized header/data.
    static IOReturn createForObservation(IOService &,IORegistryEntry &,OSObject &actualScopeCodeOwner,
        ZornGen7CommandDbReadIntent26 &,ZornGen7CommandDbRegion26 *&);
    static IOReturn createForCapturedResources(IOService &,IORegistryEntry &,OSObject &,
        ZornGen7CommandDbReadIntent26 &,ZornGen7CommandDbRegion26 *&);
    IOReturn captureAndBindPrivateResources(ZornGen7InactiveOwner26 &,ZornGen7CommandDbCapturedStatus26 &);
    IOReturn captureObservation(ZornGen7InactiveOwner26 &,Observation &actualReturnedObservation);
    IOReturn prepareAndBind(ZornGen7InactiveOwner26 &);
    IOReturn prepareAndBindResources(ZornGen7InactiveOwner26 &);
    Result readResult();
    void free() override;
private:
    static IOReturn createImpl(IOService &,IORegistryEntry &,OSObject &,
        const ZornGen7CommandDbReadAuthority26 &,uint32_t,bool,ZornGen7CommandDbRegion26 *&,ZornGen7CommandDbReadIntent26 * = nullptr,bool capturedResources=false);
    IOReturn captureBufferOnce(ZornGen7InactiveOwner26 &);
    struct Storage;Storage *storage_=nullptr;
    bool pinned_=false;
};
