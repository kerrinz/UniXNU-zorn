/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7RscRegistry26.h"
#include "ZornGen7InactiveOwner26.h"
#include "ZornGen7RscControllerOwner26.h"
#include <pexpert/pexpert.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <libkern/c++/OSSharedPtr.h>
IOReturn ZornGen7PrepareRscFromRegistry26(ZornGen7InactiveOwner26 &parent,IOService &platform,
    IORegistryEntry &root,IOWorkLoop &loop,OSObject &authorityOwner,
    const ZornGen7RscIrqAuthority26 &,const ZornGen7RscColdAuthority26 &cold,
    ZornGen7RscProvider26 *&provider,ZornGen7RscProbe26 *&probe)
{
    if(provider || probe || !parent.rscPlatformAdmitted(platform))return kIOReturnNotReady;
    unsigned managed=0;
    if(PE_parse_boot_argn("zorn26_rsc_managed",&managed,sizeof(managed)) && managed==1){
        ZornGen7RscControllerOwner26 *owner=nullptr;
        const auto raw=ZornGen7RscControllerOwner26::createAndRead(parent,platform,root,authorityOwner,owner);
        if(raw!=kIOReturnSuccess)return raw;
        return owner->prepareManagedRuntime(parent,loop,provider,probe);
    }
    OSSharedPtr<IORegistryEntry> node(IORegistryEntry::fromPath("soc/rsc@17a00000",gIODTPlane,nullptr,nullptr,&root),OSNoRetain);
    if(!node)return kIOReturnNotFound;
    // The selected native GIC backend performs real exclusive masked SPI
    // registration and configuration readback. The legacy argument remains
    // source-ABI compatible;it is not called or promoted to a returned grant.
    const auto raw=ZornGen7RscProvider26::createWithNativeGic(platform,*node,authorityOwner,provider);
    if(raw!=kIOReturnSuccess)return raw;
    // Actual source-checked K80 native child. Source drv-id still selects the
    // descriptor/IRQ index; this name never supplies a numeric hardware value.
    OSSharedPtr<IORegistryEntry> drv(IORegistryEntry::fromPath("drv@2",gIODTPlane,nullptr,nullptr,provider),OSNoRetain);
    if(!drv)return kIOReturnNotFound;
    return ZornGen7PrepareRscFromProvider26(parent,platform,*provider,*drv,loop,authorityOwner,cold,probe);
}
