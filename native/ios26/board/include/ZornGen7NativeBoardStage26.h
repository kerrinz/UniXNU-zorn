// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "ZornGen7BoardInputs26.h"
// Actual CPU board-preparation owner. Caller owns/fixes the native DT topology
// and complete imported-backing inventory for this composition. Its retained
// OSObject and CPU composition mutex do not constitute hardware permission.
// Original native clock CPU maps are prepared;no MMIO,power,SCM,SMMU,IRQ or GPU start.
class ZornGen7NativeBoardStage26 final : public OSObject {
    OSDeclareDefaultStructors(ZornGen7NativeBoardStage26);
public:
    enum class Phase {Unavailable,Retained,Preparing,Prepared,Rejected,HandedOff};
    struct ProviderObservation {
        bool entryFound=false,serviceFound=false,parentFound=false;
        bool isOpen=false,isInactive=false,parentIsOpen=false,parentIsInactive=false;
        uint64_t entryId=0,parentId=0;
        char className[40]{};
        char parentClassName[40]{};
    };
    struct Status {
        Phase phase=Phase::Unavailable;
        bool boardConstructionReturned=false,boardPreparationReturned=false;
        IOReturn boardConstructionRaw=kIOReturnNotReady;
        bool clocksReturned=false,xoReturned=false,xoCoreInitialized=false;
        IOReturn clocksRaw=kIOReturnNotReady;
        bool gpuGmuShareParentObserved=false;
        ProviderObservation gpuProvider{},gmuProvider{};
        bool providerClaimRequested=false,providerClaimAttempted=false,providerClaimHeld=false;
        IOReturn providerClaimRaw=kIOReturnNotReady;
    };
    static IOReturn createAndPrepare(IOService &actualPlatform,IORegistryEntry &actualRoot,
        const HoujiFullHostNativeMemory::Span *actualForeign,unsigned actualCount,
        OSObject &actualForeignStorage,OSObject &actualStableTopologyOwner,
        IORecursiveLock &actualCompositionGate,ZornGen7NativeBoardStage26 *&actualPartialOutput);
    bool matchesPreparedInputs(IOService &,IORegistryEntry &,
        const HoujiFullHostNativeMemory::Span *,unsigned,OSObject &,OSObject &);
    // Single consuming CPU ownership transition. Output is the actual retained
    // board owner/result,not a reconstructed descriptor or successful grant.
    bool takePreparedPrefixOnce(IOService &,IORegistryEntry &,
        const HoujiFullHostNativeMemory::Span *,unsigned,OSObject &,OSObject &,
        OSObject &actualBorrower,ZornGen7InactiveOwner26 *&,ZornGen7ClockBoardInputResult26 &);
    Status readStatus();
    bool gpuProviderClaimsHeld() const;
    void free() override;
private:
    bool matchesHeld(IOService &,IORegistryEntry &,const HoujiFullHostNativeMemory::Span *,unsigned,OSObject &,OSObject &);
    struct Storage;Storage *storage_=nullptr;IOLock *gate_=nullptr;bool pinned_=false;
};
