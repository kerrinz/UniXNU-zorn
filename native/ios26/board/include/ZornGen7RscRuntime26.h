/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include <libkern/c++/OSObject.h>
#include "ZornGen7RpmhNativeCache.h"
class IOService;class IOWorkLoop;class ZornGen7DarwinBoardOwner;class IORegistryEntry;class ZornGen7IccVoter26;
// References below are canonical LIVE cells of one actual RSC, not snapshots
// of solver/bitmap/cache state and not initialized from caller guesses. Their
// genuine owner freezes mapping/geometry and shares these same guards/cells
// with every PM/IRQ/cache path. Ownership/IRQ/power authority is independent.
struct ZornGen7RscInputs26 {
    OSObject &actualFieldsAndMappingOwner;
    IOService &actualIrqProvider;
    IOWorkLoop &actualWorkloop;
    int actualIrqIndex;
    ZornGen7Rpmh::TcsRegion actualTcs;
    ZornGen7Rpmh::ActualLayout actualLayout;
    IOSimpleLock *actualTcsGuard;
    IOLock *actualSenderIrqGate;
    volatile uint64_t *actualTcsInUse;
    ZornGen7Rpmh::ActualNativeCacheFields actualCache;
    ZornGen7Rpmh::ActualReservationFields actualReservation;
};
class ZornGen7RscRuntime26 final : public OSObject {
    OSDeclareDefaultStructors(ZornGen7RscRuntime26)
public:
    struct Result {
        bool constructed=false,installationReturned=false,enableReturned=false;
        ZornGen7Rpmh::BindingResult installation{};
        ZornGen7Rpmh::EnableResult enable{};
        ZornGen7Rpmh::InterruptResult interrupt{};
        bool rscFaultAvailable=false;
        uint32_t actualRscFault=0;
        bool bindAttempted=false,bindReturned=false;
        IOReturn bindReturn=0; // Valid only when bindReturned.
        bool forwardAllowed=false;
    };
    static IOReturn create(IOService &actualPlatform,const ZornGen7RscInputs26 &,
        ZornGen7RscRuntime26 *&);
    // One actual disabled-install/enable sequence. No IRQ or map is guessed.
    IOReturn installDisabled();
    IOReturn enableInstalled();
    IOReturn installAndEnable();
    IOReturn bindToClockOwner(ZornGen7DarwinBoardOwner &);
    bool forwardAllowed() const;
    Result readResult();
    void free() override;
private:
    friend class ZornGen7DarwinBoardOwner;
    friend class ZornGen7InactiveOwner26;friend class ZornGen7IccVoter26;
    bool ownsIccVoterParent(IORegistryEntry &,ZornGen7Rpmh::NativeCommandCache &,ZornGen7Rpmh::NativeReservation &) const;
    bool usesCompletionWorkloop(IOWorkLoop &) const;
    class Registry;
    struct Storage;Storage *storage_=nullptr;
    bool pinned_=false;
    volatile bool ready_=false,nativeFault_=false;
    volatile uint32_t rscFaultState_=0;
    uint32_t rscFault_=0;
    void latchRscFault(uint32_t);
    void latchNativeFault();
};
