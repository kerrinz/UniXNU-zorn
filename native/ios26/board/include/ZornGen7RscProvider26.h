/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include <IOKit/IOPlatformExpert.h>
#include "ZornGicSpiObservation26.h"
class ZornGen7RscProbe26;
class ZornGen7RscControllerOwner26;
// Real platform implementation must authorize this exact SPI, Group1 access,
// source polarity/trigger and current-CPU routing for the retained lifetime.
// Metadata and callback presence confer none of those rights.
struct ZornGen7RscIrqAuthority26 {
    void *cookie=nullptr;
    int (*authorizeActualSpi)(void *,IOService &,int source,uint32_t intid,bool edge)=nullptr;
};
class ZornGen7RscProvider26 final : public IOPlatformDevice {
    OSDeclareDefaultStructors(ZornGen7RscProvider26)
public:
    static IOReturn create(IOService &actualPlatform,IORegistryEntry &actualNativeRscNode,
        OSObject &actualStableTreeAndIrqAuthorityOwner,const ZornGen7RscIrqAuthority26 &,
        ZornGen7RscProvider26 *&);
    // Explicit native OS-controller route. Actual GIC registration owns the
    // SPI and returns checked masked/configuration results; no external grant
    // callback is fabricated. This supplies no RSC power/security/cold grant.
    static IOReturn createWithNativeGic(IOService &actualRegisteredPlatform,
        IORegistryEntry &actualNativeRscNode,OSObject &actualStableOwner,
        ZornGen7RscProvider26 *&);
    IOReturn registerInterrupt(int,OSObject *,IOInterruptAction,void *) override;
    IOReturn unregisterInterrupt(int) override;
    IOReturn getInterruptType(int,int *) override;
    IOReturn enableInterrupt(int) override;
    IOReturn disableInterrupt(int) override;
    IOReturn causeInterrupt(int) override;
    void free() override;
private:
    friend class ZornGen7RscProbe26;
    friend class ZornGen7RscControllerOwner26;
    // Actual native GIC acquisition, kept masked until the real event source
    // adopts this slot. No RSC power/cold/PM permission is created here.
    IOReturn reserveNativeMaskedInterrupt(ZornGen7RscControllerOwner26 &,uint32_t,
        bool &actualAttachReturned,kern_return_t &actualAttachRaw,ZornGicSpiObservation26 &);
    IOReturn holdNativeRuntimeAfterPrepare(ZornGen7RscControllerOwner26 &,ZornGen7RscProbe26 &,uint32_t);
    IOReturn holdNativeRegistrationAfterCold(ZornGen7RscProbe26 &,uint32_t actualGrantedDrvId);
    static IOReturn createImpl(IOService &,IORegistryEntry &,OSObject &,
        const ZornGen7RscIrqAuthority26 &,bool nativeGic,ZornGen7RscProvider26 *&);
    struct Storage;Storage *storage_=nullptr;
    bool pinned_=false;
    static void deliver(void *,uint32_t);
};
