// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "ZornGen7CxStartup.h"
#include <IOKit/IOService.h>
#include <IOKit/IOWorkLoop.h>
#include <libkern/c++/OSObject.h>
class ZornGen7DarwinBoardOwner;
class ZornGen7SmmuDomain26;
class ZornGen7RscRuntime26;
// Actual immutable transition authority and callback/code storage are owned
// independently for the epoch. CPU usage0, a timer expiry or a real descriptor
// cannot stand in for normal suspend, power/security or DMA/stop authority.
struct ZornGen7SmmuRuntimeAuthority26 {
    void *cookie=nullptr;
    int (*admitRuntimeUse)(void *,IOService &)=nullptr;
    int (*admitNormalSuspend)(void *,IOService &)=nullptr;
};
class ZornGen7SmmuRuntimePm26 final : public OSObject {
    OSDeclareDefaultStructors(ZornGen7SmmuRuntimePm26);
public:
    void free() override;
private:
    friend class ZornGen7DarwinBoardOwner;
    friend class ZornGen7SmmuDomain26;
    friend class ZornGen7QtbFence26;
    friend class ZornGen7RegisterMaps26;
    bool nativeHeldFor(IOService &,IORecursiveLock &) const;
    static IOReturn create(IOService &actualController,ZornGen7Smmu::ControllerPower &,
        IORecursiveLock &actualStartupGate,IOWorkLoop &actualRscCompletionLoop,ZornGen7RscRuntime26 &actualRsc,
        OSObject &actualControllerOwner,OSObject &actualAuthorityCodeOwner,
        const ZornGen7SmmuRuntimeAuthority26 &,ZornGen7SmmuRuntimePm26 *&actualPartialOutput);
    // Actual completed startup reference and existing exclusive claim only.
    static IOReturn createNativeHeld(IOService &,ZornGen7Smmu::ControllerPower &,
        ZornGen7Smmu::ControllerPower::Reference &,IOService &actualClaimant,
        IORecursiveLock &,IOWorkLoop &,ZornGen7RscRuntime26 &,OSObject &,OSObject &,
        ZornGen7SmmuRuntimePm26 *&,const ZornGen7SmmuRuntimeAuthority26 *);
    ZornGen7Smmu::ControllerRuntimePm *interfaceForBoundDomain();
    // Called by the real domain owner only after its actual source attachment;
    // construction does not enable the source's 20ms domain-attach setting.
    bool setSourceAutosuspendAfterAttach();
    ZornGen7Smmu::RuntimeGetResult resumeAndGet();
    ZornGen7ColdBoot::OperationResult markLastBusy(const ZornGen7Smmu::ControllerPower::Reference &);
    ZornGen7ColdBoot::OperationResult putAutosuspend(const ZornGen7Smmu::ControllerPower::Reference &);
    bool context() const;
    static void timerFired(void *,void *);
    struct Storage;Storage *storage_=nullptr;bool pinned_=false;
};
