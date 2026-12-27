/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7RscProvider26.h"
#include "ZornGen7NativeDtEntry26.h"
#include "ZornGen7RscProbe26.h"
#include "ZornGen7RscControllerOwner26.h"
#include <IOKit/IOLib.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOInterrupts.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSSharedPtr.h>
#include <kern/sched_prim.h>
#include <machine/machine_routines.h>
#include <string.h>
extern "C" kern_return_t gic_v3_spi_attach_masked(uint32_t,bool,void (*)(void *,uint32_t),void *);
extern "C" kern_return_t gic_v3_spi_set_enabled_checked(uint32_t,void *,bool);
OSDefineMetaClassAndStructors(ZornGen7RscProvider26,IOPlatformDevice)
namespace {
bool normal(){return preemption_enabled() && !ml_at_interrupt_context();}
IOReturn translate(kern_return_t raw)
{
    switch(raw) {
    case KERN_SUCCESS:return kIOReturnSuccess;
    case KERN_INVALID_ARGUMENT:return kIOReturnBadArgument;
    case KERN_NAME_EXISTS:return kIOReturnExclusiveAccess;
    case KERN_RESOURCE_SHORTAGE:return kIOReturnNoResources;
    case KERN_INVALID_NAME:return kIOReturnNotReady;
    default:return kIOReturnIOError;
    }
}
}
struct ZornGen7RscProvider26::Storage {
    IOService *platform=nullptr;OSObject *authorityOwner=nullptr;
    ZornGen7RscIrqAuthority26 authority;
    bool nativeGic=false;
    ZornGen7RscProbe26 *nativeColdOwner=nullptr;
    uint32_t nativeColdSource=UINT32_MAX;
    ZornGen7RscControllerOwner26 *nativeManagedOwner=nullptr;
    uint32_t nativeManagedSource=UINT32_MAX;
    bool nativeManagedRuntimePrepared=false;
    bool prepared=false;
    struct Slot {
        ZornGen7RscProvider26 *provider=nullptr;int source=0;uint32_t intid=0;
        OSObject *target=nullptr;IOInterruptAction action=nullptr;void *refcon=nullptr;
        volatile uint32_t state=0; //0unused,1attempting,2ready-action,3failed-retained,4native-masked-reservation,5managed-action-PM-pending.
        volatile int grant=0;volatile bool grantReturned=false;
        volatile kern_return_t attachRaw=0,operationRaw=0;
        volatile bool attachReturned=false,operationReturned=false;
    } slots[3]; // Actual apps RSC software input shape, checked before publication.
    static void *operator new(size_t,void *p) noexcept{return p;}
};
IOReturn ZornGen7RscProvider26::create(IOService &platform,IORegistryEntry &node,OSObject &owner,
    const ZornGen7RscIrqAuthority26 &authority,ZornGen7RscProvider26 *&output)
{
    return createImpl(platform,node,owner,authority,false,output);
}
IOReturn ZornGen7RscProvider26::createWithNativeGic(IOService &platform,
    IORegistryEntry &node,OSObject &owner,ZornGen7RscProvider26 *&output)
{
    if(IOService::getPlatform()!=&platform)return kIOReturnNotAttached;
    const ZornGen7RscIrqAuthority26 noExternalCallback{};
    return createImpl(platform,node,owner,noExternalCallback,true,output);
}
IOReturn ZornGen7RscProvider26::createImpl(IOService &platform,IORegistryEntry &node,OSObject &owner,
    const ZornGen7RscIrqAuthority26 &authority,bool nativeGic,ZornGen7RscProvider26 *&output)
{
    if(output || !normal() || (!nativeGic && !authority.authorizeActualSpi) || !ZornGen7NativeDtEntry26::canPromote(node) ||
        !OSDynamicCast(IODTPlatformExpert,&platform))
        return kIOReturnBadArgument;
    OSSharedPtr<OSObject> compatible(node.copyProperty("compatible"),OSNoRetain);
    auto *compat=OSDynamicCast(OSData,compatible.get());
    constexpr char expected[]="qcom,rpmh-rsc";
    if(!compat || compat->getLength()!=sizeof(expected) || !compat->getBytesNoCopy() ||
        memcmp(compat->getBytesNoCopy(),expected,sizeof(expected)))return kIOReturnBadArgument;
    // The actual normalized native input preserves source order/indices.
    OSSharedPtr<OSObject> interrupts(node.copyProperty("interrupts"),OSNoRetain);
    auto *data=OSDynamicCast(OSData,interrupts.get());
    if(!data || data->getLength()!=9*sizeof(uint32_t) || !data->getBytesNoCopy())return kIOReturnBadArgument;
    uint32_t words[9];memcpy(words,data->getBytesNoCopy(),sizeof(words));
    for(unsigned i=0;i<3;++i) {
        // Standard GIC binding SPI=0, IRQ_TYPE_LEVEL_HIGH=4. Do not infer
        // permission, IRQ polarity or a route from some other board's flags.
        if(words[3*i]!=0 || words[3*i+1]>987 || words[3*i+2]!=4)return kIOReturnUnsupported;
    }
    auto *provider=new ZornGen7RscProvider26;if(!provider)return kIOReturnNoMemory;
    if(!provider->init(&node,gIODTPlane)){provider->release();return kIOReturnError;}
    provider->retain();provider->pinned_=true;output=provider;platform.retain();owner.retain();
    void *memory=IOMallocZero(sizeof(Storage));if(!memory)return kIOReturnNoMemory;
    provider->storage_=new(memory) Storage;auto &s=*provider->storage_;
    s.platform=&platform;s.authorityOwner=&owner;s.authority=authority;s.nativeGic=nativeGic;
    for(unsigned i=0;i<3;++i){s.slots[i].provider=provider;s.slots[i].source=static_cast<int>(i);s.slots[i].intid=words[3*i+1]+32u;}
    if(!provider->attach(&platform))return kIOReturnNotAttached;
    const IOReturn raw=provider->getResources();if(raw!=kIOReturnSuccess)return raw;
    if(provider->getDeviceMemoryCount()!=3)return kIOReturnNotReady;
    s.prepared=true;return kIOReturnSuccess;
}
IOReturn ZornGen7RscProvider26::holdNativeRegistrationAfterCold(ZornGen7RscProbe26 &probe,uint32_t drvId)
{
    if(!storage_ || !storage_->prepared || !normal())return kIOReturnNotReady;
    auto &s=*storage_;
    if(!s.nativeGic)return kIOReturnSuccess; // Legacy callback path unchanged.
    const auto actual=probe.readResult();
    if(drvId>=3 || !actual.authorityReturned || actual.authorityReturn ||
       __atomic_load_n(&s.nativeColdOwner,__ATOMIC_ACQUIRE))return kIOReturnNotReady;
    // Only the actual probe's private friend call,after its independent cold
    // controller operation returned,may publish this retained prerequisite.
    // A DT tuple,zero-initialized result or IOService attachment cannot do it.
    probe.retain();s.nativeColdSource=drvId;
    __atomic_store_n(&s.nativeColdOwner,&probe,__ATOMIC_RELEASE);
    return kIOReturnSuccess;
}
IOReturn ZornGen7RscProvider26::reserveNativeMaskedInterrupt(ZornGen7RscControllerOwner26 &owner,
    uint32_t source,bool &returned,kern_return_t &actualRaw,ZornGicSpiObservation26 &observed)
{
    returned=false;
    if(!storage_ || !normal() || !ml_get_interrupts_enabled() || source>=3 ||
       !storage_->prepared || !storage_->nativeGic ||
       !owner.canReserveNativeInterrupt(*this,source))return kIOReturnNotReady;
    auto &s=*storage_;auto &slot=s.slots[source];uint32_t empty=0;
    if(__atomic_load_n(&s.nativeColdOwner,__ATOMIC_ACQUIRE) ||
       __atomic_load_n(&s.nativeManagedOwner,__ATOMIC_ACQUIRE) ||
       !__atomic_compare_exchange_n(&slot.state,&empty,1u,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))
        return kIOReturnExclusiveAccess;
    // Context is the pinned slot. No action, synthetic handler or successful
    // external authority is installed in its place. The actual SPI stays masked.
    owner.retain();s.nativeManagedSource=source;
    __atomic_store_n(&s.nativeManagedOwner,&owner,__ATOMIC_RELEASE);
    const auto raw=gic_v3_spi_attach_boot_cpu_masked_observed(slot.intid,false,deliver,&slot,&observed);
    actualRaw=raw;returned=true;
    __atomic_store_n(&slot.attachRaw,raw,__ATOMIC_RELAXED);
    __atomic_store_n(&slot.attachReturned,true,__ATOMIC_RELEASE);
    __atomic_store_n(&slot.state,raw==KERN_SUCCESS?4u:3u,__ATOMIC_RELEASE);
    return translate(raw);
}
IOReturn ZornGen7RscProvider26::holdNativeRuntimeAfterPrepare(ZornGen7RscControllerOwner26 &owner,
    ZornGen7RscProbe26 &probe,uint32_t source)
{
    if(!storage_ || !normal() || !owner.cpuPowerHoldActive())return kIOReturnNotReady;
    auto &s=*storage_;const auto actual=probe.readResult();
    if(__atomic_load_n(&s.nativeManagedOwner,__ATOMIC_ACQUIRE)!=&owner || source!=s.nativeManagedSource ||
       source>=3 || __atomic_load_n(&s.slots[source].state,__ATOMIC_ACQUIRE)!=4 ||
       !actual.nativeManaged || !actual.mapped || !actual.freshIdleChecked ||
       !actual.irqMaskWrittenAndReadBack || !actual.runtimeInputsPrepared || !actual.channelsInitialized)
        return kIOReturnNotReady;
    __atomic_store_n(&s.nativeManagedRuntimePrepared,true,__ATOMIC_RELEASE);return kIOReturnSuccess;
}
IOReturn ZornGen7RscProvider26::registerInterrupt(int source,OSObject *target,IOInterruptAction action,void *refcon)
{
    if(!storage_ || !storage_->prepared || !normal() || source<0 || source>=3 || !target || !action)
        return kIOReturnBadArgument;
    auto &s=*storage_;auto &slot=s.slots[source];
    const bool reserved=s.nativeGic && __atomic_load_n(&s.nativeManagedOwner,__ATOMIC_ACQUIRE) &&
        uint32_t(source)==s.nativeManagedSource;
    uint32_t expected=reserved?4u:0u;
    if(!__atomic_compare_exchange_n(&slot.state,&expected,1,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return kIOReturnExclusiveAccess;
    if(s.nativeGic && !reserved && (!__atomic_load_n(&s.nativeColdOwner,__ATOMIC_ACQUIRE) ||
                      uint32_t(source)!=s.nativeColdSource)) {
        __atomic_store_n(&slot.state,3,__ATOMIC_RELEASE);return kIOReturnNotReady;
    }
    if(!s.nativeGic) {
        const int grant=s.authority.authorizeActualSpi(s.authority.cookie,*this,source,slot.intid,false);
        __atomic_store_n(&slot.grant,grant,__ATOMIC_RELAXED);__atomic_store_n(&slot.grantReturned,true,__ATOMIC_RELEASE);
        if(grant){__atomic_store_n(&slot.state,3,__ATOMIC_RELEASE);return kIOReturnNotPermitted;}
    }
    // Legacy cold/foreign authority checks remain above. The managed path
    // adopts only an actual masked GIC registration; it has not yet acquired
    // the independent CPU-cluster PM/runtime prerequisites for enable.
    target->retain();slot.target=target;slot.refcon=refcon;
    __atomic_store_n(&slot.action,action,__ATOMIC_RELEASE);
    if(reserved) {
        // Adopt the exact successful masked GIC registration, never attach a
        // second handler, clear another pending interrupt or reconfigure it.
        const auto prepared=__atomic_load_n(&s.nativeManagedRuntimePrepared,__ATOMIC_ACQUIRE);
        __atomic_store_n(&slot.state,prepared?2u:5u,__ATOMIC_RELEASE);return kIOReturnSuccess;
    }
    const kern_return_t raw=gic_v3_spi_attach_masked(slot.intid,false,deliver,&slot);
    __atomic_store_n(&slot.attachRaw,raw,__ATOMIC_RELAXED);__atomic_store_n(&slot.attachReturned,true,__ATOMIC_RELEASE);
    __atomic_store_n(&slot.state,raw==KERN_SUCCESS?2u:3u,__ATOMIC_RELEASE);
    return translate(raw);
}
void ZornGen7RscProvider26::deliver(void *context,uint32_t intid)
{
    auto *slot=static_cast<Storage::Slot *>(context);
    // Registration published these immutable references before GIC acquired
    // its entry. No synthetic completion/status is delivered to the action.
    if(!slot || slot->intid!=intid)return;
    const auto action=__atomic_load_n(&slot->action,__ATOMIC_ACQUIRE);
    if(action)action(slot->target,slot->refcon,slot->provider,slot->source);
}
IOReturn ZornGen7RscProvider26::getInterruptType(int source,int *type)
{
    if(!storage_ || !storage_->prepared || source<0 || source>=3 || !type)return kIOReturnBadArgument;
    *type=kIOInterruptTypeLevel;return kIOReturnSuccess; // Actual admitted source tuple, not physical verification.
}
IOReturn ZornGen7RscProvider26::enableInterrupt(int source)
{
    if(!storage_ || source<0 || source>=3)return kIOReturnBadArgument;
    auto &slot=storage_->slots[source];
    if(__atomic_load_n(&slot.state,__ATOMIC_ACQUIRE)!=2)return kIOReturnNotReady;
    const auto raw=gic_v3_spi_set_enabled_checked(slot.intid,&slot,true);
    __atomic_store_n(&slot.operationRaw,raw,__ATOMIC_RELAXED);__atomic_store_n(&slot.operationReturned,true,__ATOMIC_RELEASE);
    return translate(raw);
}
IOReturn ZornGen7RscProvider26::disableInterrupt(int source)
{
    if(!storage_ || source<0 || source>=3)return kIOReturnBadArgument;
    auto &slot=storage_->slots[source];
    const auto state=__atomic_load_n(&slot.state,__ATOMIC_ACQUIRE);
    if(state!=2 && state!=5)return kIOReturnNotReady;
    const auto raw=gic_v3_spi_set_enabled_checked(slot.intid,&slot,false);
    __atomic_store_n(&slot.operationRaw,raw,__ATOMIC_RELAXED);__atomic_store_n(&slot.operationReturned,true,__ATOMIC_RELEASE);
    return translate(raw);
}
IOReturn ZornGen7RscProvider26::unregisterInterrupt(int)
{return kIOReturnUnsupported;} // No unproven controller teardown or implicit resource release.
IOReturn ZornGen7RscProvider26::causeInterrupt(int)
{return kIOReturnUnsupported;} // Hardware-only delivery, no synthetic IRQ path.
void ZornGen7RscProvider26::free(){if(pinned_)return;IOPlatformDevice::free();}
