/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include <IOKit/IOService.h>
#include "ZornGen7RscControllerStatus26.h"
class ZornGen7InactiveOwner26;
class ZornGen7RscProvider26;
class ZornGen7RscProbe26;
class IOWorkLoop;
struct ZornGen7RscRuntimePreparationStatus26 {
    bool operationReturned=false;IOReturn operationRaw=kIOReturnNotReady;
    bool cpuPowerReturned=false;IOReturn cpuPowerRaw=kIOReturnNotReady;
    bool probeReturned=false;IOReturn probeRaw=kIOReturnNotReady;
};
struct ZornGen7RscMaskedInterruptStatus26 {
    bool operationReturned=false;IOReturn operationRaw=kIOReturnNotReady;
    bool nativeAttachReturned=false;kern_return_t nativeAttachRaw=KERN_FAILURE;
    ZornGicSpiObservation26 gic{};
};
// Retained native controller resources. Readonly inspection and masked GIC
// reservation remain separate from the explicitly selected managed runtime.
// The managed route acquires the actual XNU CPU-power hold before programming
// the IRQ mask and installing the existing RPMh runtime;no legacy cold grant.
class ZornGen7RscControllerOwner26 final : public OSObject {
    OSDeclareDefaultStructors(ZornGen7RscControllerOwner26);
public:
    static IOReturn createAndRead(ZornGen7InactiveOwner26 &,IOService &,IORegistryEntry &,
        OSObject &actualCodeAndTreeOwner,ZornGen7RscControllerOwner26 *&);
    // Same actual worker only; explicit separate candidate selector required.
    IOReturn reserveMaskedNativeInterrupt();
    IOReturn prepareManagedRuntime(ZornGen7InactiveOwner26 &,IOWorkLoop &,
        ZornGen7RscProvider26 *&,ZornGen7RscProbe26 *&);
    bool copyCompletedManagedStatus(ZornGen7RscManagedStatus26 &);
    bool copyCompletedRuntimePreparationStatus(ZornGen7RscRuntimePreparationStatus26 &);
    bool copyCompletedMaskedInterruptStatus(ZornGen7RscMaskedInterruptStatus26 &);
    bool copyCompletedStatus(ZornGen7RscControllerStatus26 &);
    void free() override;
private:
    friend class ZornGen7RscProvider26;
    friend class ZornGen7RscProbe26;
    IOReturn acquireCpuPowerHold();
    bool cpuPowerHoldActive();
    bool canReserveNativeInterrupt(ZornGen7RscProvider26 &,uint32_t);
    IOReturn readOnce(ZornGen7InactiveOwner26 &);
    struct Storage;Storage *storage_=nullptr;bool pinned_=false;
};
