/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7RscStageScreen26.h"
#include "ZornGen7RscControllerOwner26.h"
#include "ZornGen7InactiveOwner26.h"
#include "ZornGen7RscProvider26.h"
#include "ZornGen7RscProbe26.h"
#include <IOKit/pwr_mgt/RootDomain.h>
#include <libkern/c++/OSSymbol.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSSharedPtr.h>
#include <libkern/OSByteOrder.h>
#include <kern/thread.h>
#include <kern/sched_prim.h>
#include <machine/machine_routines.h>
#include <pexpert/pexpert.h>
#include <string.h>
OSDefineMetaClassAndStructors(ZornGen7RscControllerOwner26,OSObject);
namespace {
uint32_t attempted=0;
bool normal(){return preemption_enabled() && !ml_at_interrupt_context() && ml_get_interrupts_enabled();}
bool words(IORegistryEntry &node,const char *name,uint32_t *out,size_t count){
    OSSharedPtr<OSObject> value(node.copyProperty(name),OSNoRetain);
    auto *data=OSDynamicCast(OSData,value.get());
    if(!data || data->getLength()!=count*sizeof(uint32_t) || !data->getBytesNoCopy())return false;
    memcpy(out,data->getBytesNoCopy(),count*sizeof(uint32_t));return true;
}
}
struct ZornGen7RscControllerOwner26::Storage {
    IOService *platform=nullptr,*claimant=nullptr;IORegistryEntry *root=nullptr,*node=nullptr,*drv=nullptr;
    OSObject *codeOwner=nullptr;ZornGen7InactiveOwner26 *parent=nullptr;
    ZornGen7RscProvider26 *provider=nullptr;IOMemoryDescriptor *descriptor=nullptr;IOMemoryMap *map=nullptr;
    thread_t readThread=THREAD_NULL;uint32_t returned=0;ZornGen7RscControllerStatus26 result;
    uint32_t reservationAttempt=0,reservationReturned=0;
    ZornGen7RscMaskedInterruptStatus26 reservation;
    IOPMrootDomain *powerRoot=nullptr;
    uint32_t runtimeAttempted=0,runtimeReturned=0;
    ZornGen7RscRuntimePreparationStatus26 runtime;
    ZornGen7RscProbe26 *probe=nullptr;
    bool usable() const {
        return normal() && readThread==current_thread() && platform && IOService::getPlatform()==platform &&
            provider && claimant && result.providerOpened && provider->getProvider()==platform &&
            claimant->getProvider()==platform && provider->isOpen(claimant) &&
            !platform->isInactive() && !provider->isInactive() && !claimant->isInactive();
    }
    static void *operator new(size_t,void *p)noexcept{return p;}
};
IOReturn ZornGen7RscControllerOwner26::createAndRead(ZornGen7InactiveOwner26 &parent,IOService &platform,
    IORegistryEntry &root,OSObject &codeOwner,ZornGen7RscControllerOwner26 *&out)
{
    if(out || !normal() || IOService::getPlatform()!=&platform || !parent.rscPlatformAdmitted(platform))
        return kIOReturnBadArgument;
    unsigned selected=0;
    // Reviewed execution selection only,not a cold/security/access lease.
    unsigned managed=0;
    const bool read=PE_parse_boot_argn("zorn26_rsc_layout_read",&selected,sizeof(selected)) && selected==1;
    const bool run=PE_parse_boot_argn("zorn26_rsc_managed",&managed,sizeof(managed)) && managed==1;
    if(!read && !run)return kIOReturnNotPermitted;
    uint32_t empty=0;
    if(!__atomic_compare_exchange_n(&attempted,&empty,1u,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return kIOReturnExclusiveAccess;
    auto *p=new ZornGen7RscControllerOwner26;if(!p)return kIOReturnNoMemory;
    if(!p->init()){p->release();return kIOReturnNoMemory;}
    p->retain();p->pinned_=true;out=p;
    void *memory=IOMallocZero(sizeof(Storage));if(!memory)return kIOReturnNoMemory;
    p->storage_=new(memory)Storage;auto &s=*p->storage_;
    platform.retain();root.retain();codeOwner.retain();parent.retain();
    s.platform=&platform;s.root=&root;s.codeOwner=&codeOwner;s.parent=&parent;
    s.readThread=current_thread();thread_reference(s.readThread);
    const auto raw=p->readOnce(parent);s.result.operationRaw=raw;s.result.operationReturned=true;
    __atomic_store_n(&s.returned,1u,__ATOMIC_RELEASE);return raw;
}
IOReturn ZornGen7RscControllerOwner26::readOnce(ZornGen7InactiveOwner26 &parent)
{
    auto &s=*storage_;auto &r=s.result;
    if(!normal() || current_thread()!=s.readThread || !parent.rscPlatformAdmitted(*s.platform))return kIOReturnNotReady;
    s.node=IORegistryEntry::fromPath("soc/rsc@17a00000",gIODTPlane,nullptr,nullptr,s.root);
    if(!s.node)return kIOReturnNotFound;
    r.providerRaw=ZornGen7RscProvider26::createWithNativeGic(*s.platform,*s.node,*this,s.provider);r.providerReturned=true;
    if(r.providerRaw!=kIOReturnSuccess || !s.provider)return r.providerRaw;
    // Genuine exclusive software provider claim;not power/security authority.
    s.claimant=new IOService;if(!s.claimant)return kIOReturnNoMemory;
    if(!s.claimant->init())return kIOReturnError;
    if(!s.claimant->attach(s.platform))return kIOReturnNotAttached;
    r.providerOpened=s.provider->open(s.claimant,0,nullptr);
    if(!r.providerOpened)return kIOReturnExclusiveAccess;
    if(!s.usable())return kIOReturnNotOpen;
    s.drv=IORegistryEntry::fromPath("drv@2",gIODTPlane,nullptr,nullptr,s.provider);
    if(!s.drv || s.drv->getParentEntry(gIODTPlane)!=s.provider ||
       !words(*s.drv,"qcom,drv-id",&r.drvId,1) || !words(*s.drv,"qcom,tcs-offset",&r.tcsOffset,1) ||
       r.drvId!=2 || r.tcsOffset!=0xd00)return kIOReturnBadArgument;
    auto *descriptor=s.provider->getDeviceMemoryWithIndex(r.drvId);if(!descriptor)return kIOReturnNotFound;
    descriptor->retain();s.descriptor=descriptor;const auto bytes=descriptor->getLength();IOByteCount contiguous=0;
    const auto physical=descriptor->getPhysicalSegment(0,&contiguous,kIOMemoryMapperNone);
    // Exact MiCode/K80 resource identity;never permission inferred from it.
    if(physical!=0x17a20000ULL || bytes!=0x10000ULL || contiguous<bytes)return kIOReturnBadArgument;
    r.descriptorObserved=true;
    s.map=descriptor->createMappingInTask(kernel_task,0,kIOMapAnywhere|kIOMapReadOnly|kIOMapInhibitCache,0,bytes);
    r.mappingReturned=true;if(!s.map)return kIOReturnNoMemory;
    if(!s.usable())return kIOReturnNotOpen;
    const auto options=s.map->getMapOptions();const auto va=s.map->getVirtualAddress();
    if(!(options&kIOMapReadOnly) || (options&kIOMapCacheMask)!=kIOMapInhibitCache ||
       !va || (va&3u) || bytes-1>UINTPTR_MAX-va || s.map->getLength()!=bytes || s.map->getPhysicalAddress()!=physical)
        return kIOReturnNotReady;
    r.mappingAccepted=true;
    const auto *base=reinterpret_cast<const volatile void *>(va);
    const auto read=[&](size_t offset,uint32_t &out)->bool{
        if(!s.usable() || (offset&3u) || offset>bytes-4)return false;
        out=OSReadLittleInt32(base,offset);return true;
    };
    if(!read(0,r.revision))return kIOReturnNotReady;r.revisionRead=true;
    if(!read(12,r.configuration))return kIOReturnNotReady;r.configurationRead=true;
    if(!read(4,r.solver))return kIOReturnNotReady;r.solverRead=true;
    r.maximumTcs=(r.configuration>>(6u*r.drvId))&63u;r.commandsPerTcs=(r.configuration>>27u)&31u;
    if(!r.commandsPerTcs || r.commandsPerTcs>16)return kIOReturnUnsupported;
    // Parse the actual native channel cells with the same source type/order.
    auto *iterator=s.drv->getChildIterator(gIODTPlane);if(!iterator)return kIOReturnNoMemory;
    IOReturn parsed=kIOReturnSuccess;
    while(auto *object=iterator->getNextObject()){
        auto *node=OSDynamicCast(IORegistryEntry,object);if(!node)continue;
        const char *name=node->getName(gIODTPlane);
        if(!name || strncmp(name,"channel",7) || (name[7] && name[7]!='@'))continue;
        if(r.channelCount>=2){parsed=kIOReturnUnsupported;break;}
        uint32_t config[10]{};if(!words(*node,"qcom,tcs-config",config,10)){parsed=kIOReturnBadArgument;break;}
        bool seen[5]{};uint32_t local=0;
        for(unsigned i=0;i<5;++i){
            const auto type=config[2*i],n=config[2*i+1];
            if(type>=5 || n>3 || seen[type]){parsed=kIOReturnBadArgument;break;}
            seen[type]=true;if(!n || type==3)continue;
            if(local+n>r.maximumTcs || local+n>=32 || r.tcsCount+local+n>32){parsed=kIOReturnBadArgument;break;}
            if(type==2)r.activeMask|=((uint32_t(1)<<n)-1u)<<(r.tcsCount+local);
            local+=n;
        }
        if(parsed!=kIOReturnSuccess)break;
        r.tcsCount+=local;++r.channelCount;
    }
    iterator->release();if(parsed!=kIOReturnSuccess)return parsed;
    if(!r.channelCount || !r.tcsCount)return kIOReturnUnsupported;
    if(!read(r.tcsOffset,r.irqEnable))return kIOReturnNotReady;r.irqEnableRead=true;
    if(!read(r.tcsOffset+4,r.irqStatus))return kIOReturnNotReady;r.irqStatusRead=true;
    const bool source3=((r.revision>>16u)&255u)>=3;
    // Both source2.7 and source3.0 use stride672. The hardware-channel layout
    // is not selected for this apps controller merely from a solver value.
    for(uint32_t i=0;i<r.tcsCount;++i){
        const size_t tcs=size_t(r.tcsOffset)+size_t(672)*i;const uint32_t bit=uint32_t(1)<<i;
        if(!read(tcs+(source3?0x28u:0x18u),r.tcsStatus[i]))return kIOReturnNotReady;r.statusReadMask|=bit;
        if(!read(tcs+(source3?0x24u:0x14u),r.tcsControl[i]))return kIOReturnNotReady;r.controlReadMask|=bit;
        if(!read(tcs+(source3?0x2cu:0x1cu),r.tcsCommandEnable[i]))return kIOReturnNotReady;r.commandEnableReadMask|=bit;
        if(!r.tcsStatus[i])r.busyObservedMask|=bit; // Source-defined observation only.
    }
    return kIOReturnSuccess; // Read completion only;not cold/idle ownership or IRQ readiness.
}
IOReturn ZornGen7RscControllerOwner26::acquireCpuPowerHold()
{
    if(!storage_ || !storage_->usable())return kIOReturnNotReady;
    auto &s=*storage_;auto *root=IOService::getPMRootDomain();if(!root)return kIOReturnNotReady;
    root->retain();s.powerRoot=root;
    OSSharedPtr<const OSSymbol> name(OSSymbol::withCString("ZornGen7RscRetainCpuPower26"),OSNoRetain);
    if(!name)return kIOReturnNoMemory;
    return root->callPlatformFunction(name.get(),true,s.platform,this,nullptr,nullptr);
}
bool ZornGen7RscControllerOwner26::cpuPowerHoldActive()
{
    if(!storage_ || !storage_->usable() || !storage_->powerRoot ||
       !storage_->runtime.cpuPowerReturned || storage_->runtime.cpuPowerRaw!=kIOReturnSuccess)return false;
    auto &s=*storage_;OSSharedPtr<const OSSymbol> name(OSSymbol::withCString("ZornGen7RscCheckCpuPower26"),OSNoRetain);
    return name && s.powerRoot->callPlatformFunction(name.get(),true,s.platform,this,nullptr,nullptr)==kIOReturnSuccess;
}
IOReturn ZornGen7RscControllerOwner26::prepareManagedRuntime(ZornGen7InactiveOwner26 &parent,IOWorkLoop &loop,
    ZornGen7RscProvider26 *&provider,ZornGen7RscProbe26 *&probe)
{
    if(provider || probe || !storage_ || !storage_->usable() || storage_->parent!=&parent ||
       !__atomic_load_n(&storage_->returned,__ATOMIC_ACQUIRE) || storage_->result.operationRaw!=kIOReturnSuccess)
        return kIOReturnNotReady;
    unsigned selected=0;
    if(!PE_parse_boot_argn("zorn26_rsc_managed",&selected,sizeof(selected)) || selected!=1)return kIOReturnNotPermitted;
    auto &s=*storage_;uint32_t empty=0;
    if(!__atomic_compare_exchange_n(&s.runtimeAttempted,&empty,1u,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return kIOReturnExclusiveAccess;
    auto &r=s.runtime;
    zorn26_rsc_stage_screen(0x01);
    r.cpuPowerRaw=acquireCpuPowerHold();r.cpuPowerReturned=true;zorn26_rsc_stage_screen(0x02);
    IOReturn raw=r.cpuPowerRaw;
    if(raw==kIOReturnSuccess){zorn26_rsc_stage_screen(0x03);raw=reserveMaskedNativeInterrupt();zorn26_rsc_stage_screen(0x04);}
    unsigned reserveBoundary=0;
    if(raw==kIOReturnSuccess &&
       PE_parse_boot_argn("zorn26_rsc_reserve_boundary",&reserveBoundary,sizeof(reserveBoundary)) && reserveBoundary==1){
        // Explicit source-isolation boundary,not a failed hardware operation.
        // Keep the actual masked GIC registration and CPU hold. No Probe,
        // writable RSC mapping,IRQ-mask write,event-source install or enable.
        raw=kIOReturnNotReady;
    }
    if(raw==kIOReturnSuccess){
        zorn26_rsc_stage_screen(0x05);
        r.probeRaw=ZornGen7RscProbe26::createManaged(*s.platform,*s.provider,*s.drv,loop,*this,*s.claimant,s.probe);
        r.probeReturned=true;raw=r.probeRaw;zorn26_rsc_stage_screen(0x06);
        if(raw==kIOReturnSuccess && s.probe){
            unsigned factoryBoundary=0;
            if(PE_parse_boot_argn("zorn26_rsc_factory_boundary",&factoryBoundary,sizeof(factoryBoundary)) && factoryBoundary==1)
                raw=kIOReturnNotReady; // Explicit software boundary after genuine factory return.
            else raw=s.probe->probeAndPrepare(parent);
        }
    }
    provider=s.provider;probe=s.probe;r.operationRaw=raw;r.operationReturned=true;
    __atomic_store_n(&s.runtimeReturned,1u,__ATOMIC_RELEASE);zorn26_rsc_stage_screen(0x15);return raw;
}
bool ZornGen7RscControllerOwner26::copyCompletedManagedStatus(ZornGen7RscManagedStatus26 &out)
{
    if(!normal() || !storage_ || !__atomic_load_n(&storage_->runtimeReturned,__ATOMIC_ACQUIRE))return false;
    const auto &r=storage_->runtime;ZornGen7RscManagedStatus26 actual;
    actual.operationReturned=r.operationReturned;actual.operationRaw=r.operationRaw;
    actual.cpuPowerReturned=r.cpuPowerReturned;actual.cpuPowerRaw=r.cpuPowerRaw;
    actual.probeReturned=r.probeReturned;actual.probeRaw=r.probeRaw;
    actual.maskedAttachReturned=storage_->reservation.nativeAttachReturned;
    actual.maskedAttachRaw=storage_->reservation.nativeAttachRaw;actual.gic=storage_->reservation.gic;
    if(storage_->probe){
        const auto p=storage_->probe->readResult();actual.mapped=p.mapped;actual.freshIdle=p.freshIdleChecked;
        actual.irqMaskReadBack=p.irqMaskWrittenAndReadBack;actual.runtimeInputs=p.runtimeInputsPrepared;
        actual.runtimeReturned=p.runtimeReturned;actual.runtimeRaw=p.runtimeReturn;
        actual.channelsInitialized=p.channelsInitialized;
    }
    if(storage_->parent)(void)storage_->parent->copyRscRuntimeInstallStatus(actual.install);
    out=actual;return true;
}
bool ZornGen7RscControllerOwner26::copyCompletedRuntimePreparationStatus(ZornGen7RscRuntimePreparationStatus26 &out)
{
    if(!normal() || !storage_ || !__atomic_load_n(&storage_->runtimeReturned,__ATOMIC_ACQUIRE))return false;
    out=storage_->runtime;return true;
}
bool ZornGen7RscControllerOwner26::canReserveNativeInterrupt(ZornGen7RscProvider26 &provider,uint32_t id)
{
    if(!storage_)return false;auto &s=*storage_;
    return s.usable() && s.provider==&provider && s.result.drvId==id &&
        __atomic_load_n(&s.returned,__ATOMIC_ACQUIRE) && s.result.operationReturned &&
        s.result.operationRaw==kIOReturnSuccess &&
        __atomic_load_n(&s.reservationAttempt,__ATOMIC_ACQUIRE)==1u &&
        !__atomic_load_n(&s.reservationReturned,__ATOMIC_ACQUIRE);
}
IOReturn ZornGen7RscControllerOwner26::reserveMaskedNativeInterrupt()
{
    if(!storage_ || !storage_->usable() || !__atomic_load_n(&storage_->returned,__ATOMIC_ACQUIRE) ||
       !storage_->result.operationReturned || storage_->result.operationRaw!=kIOReturnSuccess)
        return kIOReturnNotReady;
    unsigned selected=0;
    unsigned managed=0;
    if(!(PE_parse_boot_argn("zorn26_rsc_irq_reserve",&selected,sizeof(selected)) && selected==1) &&
       !(PE_parse_boot_argn("zorn26_rsc_managed",&managed,sizeof(managed)) && managed==1))
        return kIOReturnNotPermitted;
    auto &s=*storage_;uint32_t empty=0;
    if(!__atomic_compare_exchange_n(&s.reservationAttempt,&empty,1u,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))
        return kIOReturnExclusiveAccess;
    auto &r=s.reservation;
    r.operationRaw=s.provider->reserveNativeMaskedInterrupt(*this,s.result.drvId,
        r.nativeAttachReturned,r.nativeAttachRaw,r.gic);
    r.operationReturned=true;
    __atomic_store_n(&s.reservationReturned,1u,__ATOMIC_RELEASE);
    return r.operationRaw;
}
bool ZornGen7RscControllerOwner26::copyCompletedMaskedInterruptStatus(ZornGen7RscMaskedInterruptStatus26 &out)
{
    if(!normal() || !storage_ || !__atomic_load_n(&storage_->reservationReturned,__ATOMIC_ACQUIRE))return false;
    out=storage_->reservation;return true;
}
bool ZornGen7RscControllerOwner26::copyCompletedStatus(ZornGen7RscControllerStatus26 &out)
{
    if(!normal() || !storage_ || !__atomic_load_n(&storage_->returned,__ATOMIC_ACQUIRE))return false;
    out=storage_->result;return true;
}
void ZornGen7RscControllerOwner26::free(){if(pinned_)return;OSObject::free();}
