// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "ArmSmmu4KProgram.h"
#include "sparse/ArmSmmu4KProgram.h"
#include <IOKit/IOService.h>
class ZornGen7SmmuDomain26;
// The actual platform implementation must hold exclusive stream-table access,
// cover the ENTIRE effective match set, quiesce/fault it, and authorize initial
// blocking and eventual reassignment to this owned bank. Snapshots/DT/CPU slot
// availability do not establish those conditions. No default grant exists.
struct ZornGen7SmmuStreamAuthority26 {
    void *cookie=nullptr;
    int (*acquireActualStream)(void *,IOService &actualController,IOService &actualConsumer,
        unsigned bank,uint32_t requestedPacked,uint32_t effectivePacked,unsigned slot,
        bool actualExtendedMode,const uint32_t *actualSmrOrNullForIndexing,
        uint32_t actualS2cr,bool actualExistingMatch)=nullptr;
};
class ZornGen7SmmuStream26 final : public OSObject {
    OSDeclareDefaultStructors(ZornGen7SmmuStream26);
public:
    void free() override;
private:
    friend class ZornGen7SmmuDomain26;
    static IOReturn prepareBlocked(IOService &,IOService &,unsigned actualBank,uint32_t actualId0,
        uint32_t actualRequestedPacked,const uint32_t *actualOtherEndpointIds,size_t actualOtherCount,
        bool (&actualSlotLedger)[256],const ArmSmmu4KIo &actualGlobal,
        OSObject &actualGlobalOwner,OSObject &actualAuthorityOwner,const ZornGen7SmmuStreamAuthority26 &,
        OSObject &actualParent,const volatile uint32_t &actualFaultLatch,ZornGen7SmmuStream26 *&);
    bool ready() const;
    IOReturn verifyBlocked();
    IOReturn activatePrepared();
    IOReturn activatePreparedWithPeer(const ZornGen7SmmuStream26 *);
    IOReturn verifyActive();
    IOReturn verifyActiveConflicts();IOReturn faultActiveForRuntime();
    IOReturn applyActlrToDisabledBank(const ArmSmmu4KIo &actualContext,
        const ZornSmmuSparse4KIo &actualScopedProgram,size_t actualContextOffset,
        unsigned actualAsid,unsigned explicitPollBudget);
    IOReturn selectActualActlr(IOService &);
    struct Storage;Storage *storage_=nullptr;bool pinned_=false;
};
