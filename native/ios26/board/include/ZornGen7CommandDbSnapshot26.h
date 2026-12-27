// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <IOKit/IOService.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOLocks.h>
#include "ZornGen7RpmhXoClock.h"
class ZornGen7DarwinBoardOwner;

// Whole raw CommandDB input only. The supplied source owner must own this real
// descriptor's complete, stable, CPU-readable file snapshot and establish its
// current provenance independently. No physical address, SMEM lookup, mapping,
// packet/header reconstruction, prepare(), device read or file open is supplied.
class ZornGen7CommandDbSnapshot26 final : public OSObject {
    OSDeclareDefaultStructors(ZornGen7CommandDbSnapshot26);
public:
    static IOReturn create(IOService &actualPlatform,
        IOMemoryDescriptor &actualCompleteReadonlySnapshot,
        uint32_t independentlyExpectedVersion,OSObject &actualSnapshotSourceOwner,
        ZornGen7CommandDbSnapshot26 *&actualPartialOutput);
    IOReturn bindToClockOwner(ZornGen7DarwinBoardOwner &);
    struct Result {
        bool lengthReturned=false,allocationReturned=false,readReturned=false;
        uint64_t sourceBytes=0,bytesRead=0;
        bool decoderReturned=false;
        ZornCommandDbFileStatus decoderStatus=ZCDF_ARGUMENT;
        bool versionMatched=false,ready=false,bindAttempted=false,bindReturned=false;
        bool modeObserved=false,standaloneDeclared=false;
        IOReturn bindStatus=kIOReturnNotReady;
    };
    Result readResult();
    void free() override;
private:
    struct Storage;
    Storage *storage_=nullptr;
    IOLock *gate_=nullptr;
    bool pinned_=false;
};
