/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7RscStageScreen26.h"
#include "ZornGen7RscProbe26.h"
#include "ZornGen7InactiveOwner26.h"
#include "ZornGen7RscProvider26.h"
#include "ZornGen7RscControllerOwner26.h"
#include <IOKit/IOService.h>
#include <pexpert/pexpert.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <libkern/c++/OSSharedPtr.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/IOLib.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSIterator.h>
#include <libkern/OSByteOrder.h>
#include <libkern/OSAtomic.h>
#include <kern/sched_prim.h>
#include <machine/machine_routines.h>
#include <string.h>
OSDefineMetaClassAndStructors(ZornGen7RscProbe26,OSObject)
namespace {
bool normal(){return preemption_enabled() && !ml_at_interrupt_context();}
bool words(IORegistryEntry &node,const char *name,uint32_t *out,size_t count)
{
    OSSharedPtr<OSObject> property(node.copyProperty(name),OSNoRetain);
    auto *data=OSDynamicCast(OSData,property.get());
    if(!data || data->getLength()!=count*sizeof(uint32_t) || !data->getBytesNoCopy())return false;
    memcpy(out,data->getBytesNoCopy(),count*sizeof(uint32_t));return true;
}
bool present(IORegistryEntry &node,const char *name){OSSharedPtr<OSObject> p(node.copyProperty(name),OSNoRetain);return bool(p);}
}
struct ZornGen7RscProbe26::Storage {
    IOService *platform=nullptr,*provider=nullptr;
    // Real software-arbitration claim on our final native RSC provider.
    // This owns no power/security/cold-controller permission by itself.
    IOService *claimant=nullptr;bool nativeProvider=false,providerOpened=false;
    bool providerUsable() const {
        if(!nativeProvider)return true; // Legacy path keeps its independent authority.
        return normal() && ml_get_interrupts_enabled() && platform && provider && claimant &&
            providerOpened && !platform->isInactive() && !provider->isInactive() &&
            !claimant->isInactive() && provider->getProvider()==platform &&
            claimant->getProvider()==platform && provider->isOpen(claimant);
    }
    IORegistryEntry *node=nullptr;
    IOWorkLoop *workloop=nullptr;OSObject *authorityOwner=nullptr;
    ZornGen7RscColdAuthority26 authority;
    ZornGen7RscControllerOwner26 *managedOwner=nullptr;
    IOMemoryDescriptor *descriptor=nullptr;IOMemoryMap *map=nullptr;
    IOLock *gate=nullptr,*senderGate=nullptr;
    IOSimpleLock *tcsGuard=nullptr,*cacheGuard=nullptr;
    volatile uint64_t inUse=0;
    volatile uint32_t used=0,flags=0;
    volatile bool dirty=false,cacheSolver=false,rscSolver=false;
    ZornGen7Rpmh::NativeCacheEntry cache[250]{};
    uint32_t offsets[2][5]{},counts[2][5]{},ncpt=0,channels=0,total=0,activeMasks[2]{};
    bool initialized[2]{};
    ZornGen7Rpmh::ActualRscChannel actualChannels[2]{};
    Result result;
    static void *operator new(size_t,void *p) noexcept{return p;}
};
IOReturn ZornGen7RscProbe26::create(IOService &platform,IOService &provider,IORegistryEntry &node,
    IOWorkLoop &loop,OSObject &authorityOwner,const ZornGen7RscColdAuthority26 &authority,
    ZornGen7RscProbe26 *&output)
{
    return createImpl(platform,provider,node,loop,authorityOwner,&authority,nullptr,nullptr,output);
}
IOReturn ZornGen7RscProbe26::createManaged(IOService &platform,ZornGen7RscProvider26 &provider,
    IORegistryEntry &node,IOWorkLoop &loop,ZornGen7RscControllerOwner26 &manager,IOService &claimant,
    ZornGen7RscProbe26 *&output)
{
    if(!manager.cpuPowerHoldActive() || !provider.isOpen(&claimant))return kIOReturnNotReady;
    return createImpl(platform,provider,node,loop,manager,nullptr,&manager,&claimant,output);
}
IOReturn ZornGen7RscProbe26::createImpl(IOService &platform,IOService &provider,IORegistryEntry &node,
    IOWorkLoop &loop,OSObject &authorityOwner,const ZornGen7RscColdAuthority26 *authority,
    ZornGen7RscControllerOwner26 *managed,IOService *claimant,ZornGen7RscProbe26 *&output)
{
    if(output || !normal() || (!managed && (!authority || !authority->authorizeRetainedColdController)) ||
        node.getParentEntry(gIODTPlane)!=&provider)return kIOReturnBadArgument;
    auto *owner=new ZornGen7RscProbe26;if(!owner)return kIOReturnNoMemory;
    if(!owner->init()){owner->release();return kIOReturnError;}
    owner->retain();owner->pinned_=true;output=owner;
    platform.retain();provider.retain();node.retain();loop.retain();authorityOwner.retain();
    void *memory=IOMallocZero(sizeof(Storage));if(!memory)return kIOReturnNoMemory;
    owner->storage_=new(memory) Storage;auto &s=*owner->storage_;
    s.platform=&platform;s.provider=&provider;s.node=&node;s.workloop=&loop;
    if(authority)s.authority=*authority;
    s.managedOwner=managed;s.result.nativeManaged=managed!=nullptr;
    s.authorityOwner=&authorityOwner;s.gate=IOLockAlloc();
    if(!s.gate)return kIOReturnNoMemory;
    if(OSDynamicCast(ZornGen7RscProvider26,&provider)){
        // This final native class retains the inspected single-owner
        // IOService handleOpen;unknown legacy subclasses are not relabeled.
        s.nativeProvider=true;
        if(!ml_get_interrupts_enabled() || provider.isInactive() || platform.isInactive() ||
           provider.getProvider()!=&platform)return kIOReturnNotAttached;
        if(managed){
            if(!claimant || !provider.isOpen(claimant))return kIOReturnNotOpen;
            claimant->retain();s.claimant=claimant;s.providerOpened=true;
        }else{
            s.claimant=new IOService;if(!s.claimant)return kIOReturnNoMemory;
            if(!s.claimant->init())return kIOReturnError;
            if(!s.claimant->attach(&platform))return kIOReturnNotAttached;
            s.providerOpened=provider.open(s.claimant,0,nullptr);
            if(!s.providerOpened)return kIOReturnExclusiveAccess;
        }
        if(!s.providerUsable())return kIOReturnNotOpen;
    }
    // The pinned probe retains the claimant and any partial open through
    // its boot-lifetime RSC/IRQ/runtime borrows. No seize/PM/close-on-error.
    return kIOReturnSuccess;
}
IOReturn ZornGen7RscProbe26::probeAndPrepare(ZornGen7InactiveOwner26 &parent)
{
    zorn26_rsc_stage_screen(0x07);
    if(!storage_ || !storage_->gate || !normal())return kIOReturnNotReady;
    auto &s=*storage_;IOLockLock(s.gate);
    if(s.result.attempted){IOLockUnlock(s.gate);return kIOReturnNotReady;}
    s.result.attempted=true;IOLockUnlock(s.gate);
    if(!s.providerUsable())return kIOReturnNotOpen;
    if(!parent.rscPlatformAdmitted(*s.platform))return kIOReturnNotReady;
    uint32_t id=0,offset=0;
    if(!words(*s.node,"qcom,drv-id",&id,1) || id>4 ||
        !words(*s.node,"qcom,tcs-offset",&offset,1) || (offset&3u))return kIOReturnBadArgument;
    auto *descriptor=s.provider->getDeviceMemoryWithIndex(id);
    if(!descriptor)return kIOReturnNotFound;
    descriptor->retain();s.descriptor=descriptor;
    const auto length=descriptor->getLength();IOByteCount contiguous=0;
    const auto physical=descriptor->getPhysicalSegment(0,&contiguous,kIOMemoryMapperNone);
    if(length<16 || length>SIZE_MAX || contiguous<length || offset>length-12 ||
        physical>UINT64_MAX-(length-1))return kIOReturnBadArgument;
    if(s.managedOwner){
        if(!s.managedOwner->cpuPowerHoldActive())return kIOReturnNotReady;
    }else{
        s.result.authorityReturn=s.authority.authorizeRetainedColdController(s.authority.cookie,
            *s.provider,*descriptor,id,physical,static_cast<size_t>(length));s.result.authorityReturned=true;
        if(s.result.authorityReturn)return kIOReturnNotPermitted;
        if(!s.providerUsable())return kIOReturnNotOpen;
        if(auto *native=OSDynamicCast(ZornGen7RscProvider26,s.provider)) {
            const auto held=native->holdNativeRegistrationAfterCold(*this,id);
            if(held!=kIOReturnSuccess)return held;
        }
    }
    zorn26_rsc_stage_screen(0x08);
    s.map=descriptor->createMappingInTask(kernel_task,0,kIOMapAnywhere|kIOMapInhibitCache,0,length);
    if(!s.map)return kIOReturnNoMemory;
    if(!s.providerUsable())return kIOReturnNotOpen;
    const uintptr_t va=s.map->getVirtualAddress();
    if(!va || (va&3u) || length-1>UINTPTR_MAX-va || s.map->getLength()!=length ||
        s.map->getPhysicalAddress()!=physical)return kIOReturnNotReady;
    if(s.managedOwner && ((s.map->getMapOptions()&kIOMapReadOnly) ||
       (s.map->getMapOptions()&kIOMapCacheMask)!=kIOMapInhibitCache))return kIOReturnNotReady;
    zorn26_rsc_stage_screen(0x09);
    s.result.mapped=true;auto *base=reinterpret_cast<volatile void *>(va);
    // Exact pinned Linux register offsets. Actual values choose the layout;
    // no Gen7/GPU revision or DT node substitutes for these observations.
    s.result.revision=OSReadLittleInt32(base,0);s.result.revisionRead=true;
    auto layout=((s.result.revision>>16u)&255u)>=3?
        ZornGen7Rpmh::ActualLayout::Source3_0:ZornGen7Rpmh::ActualLayout::Source2_7;
    s.result.configuration=OSReadLittleInt32(base,12);s.result.configurationRead=true;
    const uint32_t maxTcs=(s.result.configuration>>(6u*id))&63u;
    s.ncpt=(s.result.configuration>>27u)&31u;
    if(!s.ncpt || s.ncpt>16)return kIOReturnUnsupported; // Existing software command budget.
    auto *iterator=s.node->getChildIterator(gIODTPlane);if(!iterator)return kIOReturnNoMemory;
    IOReturn parsed=kIOReturnSuccess;
    while(auto *object=iterator->getNextObject()) {
        auto *node=OSDynamicCast(IORegistryEntry,object);if(!node)continue;
        const char *name=node->getName(gIODTPlane);
        if(!name || strncmp(name,"channel",7) || (name[7] && name[7]!='@'))continue;
        if(s.channels>=2){parsed=kIOReturnUnsupported;break;}
        uint32_t config[10]{};if(!words(*node,"qcom,tcs-config",config,10)){parsed=kIOReturnBadArgument;break;}
        bool seen[5]{};uint32_t local=0,activeMask=0;const auto ch=s.channels;
        for(unsigned i=0;i<5;++i) {
            const uint32_t type=config[2*i],n=config[2*i+1];
            if(type>=5 || n>3 || seen[type]){parsed=kIOReturnBadArgument;break;}
            seen[type]=true;s.counts[ch][type]=n;
            if(!n || type==3)continue; // Exact binding CONTROL_TCS=3.
            if(local+n>maxTcs || local+n>=32 || s.total+local+n>32){parsed=kIOReturnBadArgument;break;}
            s.offsets[ch][type]=s.total+local;
            if(type==2)activeMask=((uint32_t(1)<<n)-1u)<<(s.total+local); // ACTIVE_TCS=2.
            local+=n;
        }
        if(parsed!=kIOReturnSuccess)break;
        if(!s.providerUsable()){parsed=kIOReturnNotOpen;break;}
        s.activeMasks[ch]=activeMask;
        if(!s.managedOwner){
            const auto prior=OSReadLittleInt32(base,offset);
            OSWriteLittleInt32(base,offset,prior|activeMask);
            s.initialized[ch]=true;
        }
        s.total+=local;++s.channels;
        if(!s.managedOwner)s.result.channelsInitialized=s.channels;
    }
    iterator->release();if(parsed!=kIOReturnSuccess)return parsed;
    if(!s.channels || !s.total)return kIOReturnUnsupported;
    if(s.managedOwner){
        if(!s.managedOwner->cpuPowerHoldActive() || !s.providerUsable())return kIOReturnNotReady;
        // Fresh pending/busy observations precede the first RSC write. Never
        // clear a foreign completion or assume an old readonly sample is current.
        if(OSReadLittleInt32(base,offset+4u))return kIOReturnBusy;
        const uint32_t statusOffset=layout==ZornGen7Rpmh::ActualLayout::Source3_0?0x28u:0x18u;
        for(uint32_t tcs=0;tcs<s.total;++tcs){
            const size_t at=size_t(offset)+size_t(672)*tcs+statusOffset;
            if(at>length-4u)return kIOReturnBadArgument;
            if(!OSReadLittleInt32(base,at))return kIOReturnBusy;
        }
        s.result.freshIdleChecked=true;zorn26_rsc_stage_screen(0x0a);
        unsigned prewriteBoundary=0;
        if(PE_parse_boot_argn("zorn26_rsc_prewrite_boundary",&prewriteBoundary,sizeof(prewriteBoundary)) && prewriteBoundary==1)
            return kIOReturnNotReady; // Intentional source boundary before the first RSC write.

        for(uint32_t ch=0;ch<s.channels;++ch){
            const auto prior=OSReadLittleInt32(base,offset),desired=prior|s.activeMasks[ch];
            OSWriteLittleInt32(base,offset,desired);
            OSMemoryBarrier();
            if(OSReadLittleInt32(base,offset)!=desired)return kIOReturnNotReady;
            s.initialized[ch]=true;s.result.channelsInitialized=ch+1;
        }
        s.result.irqMaskWrittenAndReadBack=true;zorn26_rsc_stage_screen(0x0b);
    }
    s.result.solver=OSReadLittleInt32(base,4);s.result.solverRead=true;
    // The native owner prevents CPU-cluster powerdown and system sleep for
    // its active lifetime,so Linux genpd's pre-off flush is not faked here.
    if(!s.managedOwner && !present(*s.provider,"power-domains")) {
        if((s.result.solver>>24u)&1u)s.flags=1;
        else if(present(*s.provider,"qcom,hw-channel")) {
            s.flags=3;s.cacheSolver=true;s.rscSolver=true;
            layout=ZornGen7Rpmh::ActualLayout::Source3_0HardwareChannel;
        }
        // Without a domain, solver or HW channel the Linux source requires a
        // CPU-PM notifier. That real native PM connection is not supplied here.
        else return kIOReturnUnsupported;
    }
    // Fresh cold-owner CPU bookkeeping matches the actual source allocation;
    // it is never advertised as a read of hardware-idle or a PM completion.
    s.tcsGuard=IOSimpleLockAlloc();s.cacheGuard=IOSimpleLockAlloc();s.senderGate=IOLockAlloc();
    if(!s.tcsGuard || !s.cacheGuard || !s.senderGate)return kIOReturnNoMemory;
    for(unsigned ch=0;ch<s.channels;++ch) {
        s.actualChannels[ch]={{&s.offsets[ch][2],&s.counts[ch][2],&s.ncpt},
            {&s.offsets[ch][1],&s.counts[ch][1],&s.ncpt},&s.initialized[ch]};
    }
    const ZornGen7RscInputs26 actual{*this,*s.provider,*s.workloop,static_cast<int>(id),
        {reinterpret_cast<volatile void *>(va+offset),static_cast<size_t>(length-offset),0},layout,
        s.tcsGuard,s.senderGate,&s.inUse,{s.cacheGuard,s.cache,250,&s.used,&s.dirty,&s.cacheSolver,&s.flags},
        {{base,static_cast<size_t>(length),0},s.actualChannels,2,&s.channels,&s.total,&s.rscSolver}};
    if(!s.providerUsable())return kIOReturnNotOpen;
    s.result.runtimeInputsPrepared=true;
    if(s.managedOwner){
        auto *native=OSDynamicCast(ZornGen7RscProvider26,s.provider);
        if(!native)return kIOReturnNotReady;
        const auto admitted=native->holdNativeRuntimeAfterPrepare(*s.managedOwner,*this,id);
        if(admitted!=kIOReturnSuccess)return admitted;
    }
    zorn26_rsc_stage_screen(0x0c);
    s.result.runtimeReturn=parent.prepareRscRuntime(actual);s.result.runtimeReturned=true;
    return s.result.runtimeReturn;
}
ZornGen7RscProbe26::Result ZornGen7RscProbe26::readResult() const
{return storage_?storage_->result:Result{};} // Same serialized startup caller only.
void ZornGen7RscProbe26::free(){if(pinned_)return;OSObject::free();}
IOReturn ZornGen7PrepareRscFromProvider26(ZornGen7InactiveOwner26 &parent,IOService &platform,
    IOService &provider,IORegistryEntry &node,IOWorkLoop &loop,OSObject &authorityOwner,
    const ZornGen7RscColdAuthority26 &authority,ZornGen7RscProbe26 *&output)
{
    const auto raw=ZornGen7RscProbe26::create(platform,provider,node,loop,authorityOwner,authority,output);
    if(raw!=kIOReturnSuccess)return raw;
    return output?output->probeAndPrepare(parent):kIOReturnNotReady;
}
