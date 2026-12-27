/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include "ZornGen7RscRuntime26.h"
#include <IOKit/IOMemoryDescriptor.h>
class ZornGen7InactiveOwner26;
class ZornGen7RscControllerOwner26;
class ZornGen7RscProvider26;
class IORegistryEntry;
// Independently implemented platform authority must cover a fresh exclusive
// cold controller, current power/security/IRQ ownership, retained RW mapping,
// frozen native DT cells and no concurrent PM/other-controller users. It must
// keep those conditions for this retained startup. No default grant exists.
struct ZornGen7RscColdAuthority26 {
    void *cookie=nullptr;
    int (*authorizeRetainedColdController)(void *,IOService &,IOMemoryDescriptor &,
        uint32_t drvId,uint64_t physical,size_t bytes)=nullptr;
};
class ZornGen7RscProbe26 final : public OSObject {
    OSDeclareDefaultStructors(ZornGen7RscProbe26)
public:
    struct Result {
        bool attempted=false,authorityReturned=false,mapped=false;
        int authorityReturn=0;
        bool revisionRead=false,configurationRead=false,solverRead=false;
        uint32_t revision=0,configuration=0,solver=0;
        uint32_t channelsInitialized=0;
        bool nativeManaged=false,freshIdleChecked=false,irqMaskWrittenAndReadBack=false,runtimeInputsPrepared=false;
        bool runtimeReturned=false;
        IOReturn runtimeReturn=0;
    };
    // provider is the genuine apps RSC IOService, drvNode its actual DT-plane
    // child. Scalar properties are normalized native LE cells, never raw FDT.
    static IOReturn create(IOService &platform,IOService &provider,IORegistryEntry &drvNode,
        IOWorkLoop &,OSObject &actualAuthorityAndTreeOwner,const ZornGen7RscColdAuthority26 &,
        ZornGen7RscProbe26 *&);
    IOReturn probeAndPrepare(ZornGen7InactiveOwner26 &);
    Result readResult() const;
    void free() override;
private:
    friend class ZornGen7RscControllerOwner26;
    static IOReturn createManaged(IOService &,ZornGen7RscProvider26 &,IORegistryEntry &,IOWorkLoop &,
        ZornGen7RscControllerOwner26 &,IOService &actualClaimant,ZornGen7RscProbe26 *&);
    static IOReturn createImpl(IOService &,IOService &,IORegistryEntry &,IOWorkLoop &,OSObject &,
        const ZornGen7RscColdAuthority26 *,ZornGen7RscControllerOwner26 *,IOService *,ZornGen7RscProbe26 *&);
    struct Storage;Storage *storage_=nullptr;
    bool pinned_=false;
};
IOReturn ZornGen7PrepareRscFromProvider26(ZornGen7InactiveOwner26 &,IOService &platform,
    IOService &provider,IORegistryEntry &drvNode,IOWorkLoop &,OSObject &actualAuthorityAndTreeOwner,
    const ZornGen7RscColdAuthority26 &,ZornGen7RscProbe26 *&);
