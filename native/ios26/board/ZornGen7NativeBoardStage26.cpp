// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornGen7NativeBoardStage26.h"
#include <IOKit/IOLib.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <libkern/c++/OSSharedPtr.h>
#include <libkern/c++/OSMetaClass.h>
#include <kern/sched_prim.h>
#include <machine/machine_routines.h>
#include <pexpert/pexpert.h>
OSDefineMetaClassAndStructors(ZornGen7NativeBoardStage26,OSObject)
namespace {
uint32_t preparationAttempted=0;
bool normal(){return preemption_enabled() && !ml_at_interrupt_context() && ml_get_interrupts_enabled();}
bool inventory(const HoujiFullHostNativeMemory::Span *p,unsigned n){
    return n<=HoujiFullHostNativeMemory::MaxForeign && (!n || (p &&
        !(reinterpret_cast<uintptr_t>(p)&(alignof(HoujiFullHostNativeMemory::Span)-1u)) &&
        size_t(n)*sizeof(*p)-1u<=UINTPTR_MAX-reinterpret_cast<uintptr_t>(p)));
}
void className(const OSMetaClass *meta,char (&out)[40]){
    if(!meta)return;
    strlcpy(out,meta->getClassName(),sizeof(out));
}
ZornGen7NativeBoardStage26::ProviderObservation observeProvider(
    IORegistryEntry &root,const char *path){
    ZornGen7NativeBoardStage26::ProviderObservation result{};
    OSSharedPtr<IORegistryEntry> entry(IORegistryEntry::fromPath(path,gIODTPlane,nullptr,nullptr,&root),OSNoRetain);
    if(!entry)return result;
    result.entryFound=true;result.entryId=entry->getRegistryEntryID();
    auto *service=OSDynamicCast(IOService,entry.get());
    if(!service)return result;
    result.serviceFound=true;result.isOpen=service->isOpen();result.isInactive=service->isInactive();
    className(service->getMetaClass(),result.className);
    auto *parent=service->getProvider();
    if(!parent)return result;
    result.parentFound=true;result.parentId=parent->getRegistryEntryID();
    result.parentIsOpen=parent->isOpen();result.parentIsInactive=parent->isInactive();
    className(parent->getMetaClass(),result.parentClassName);
    return result;
}
}
struct ZornGen7NativeBoardStage26::Storage {
    IOService &platform;IORegistryEntry &root;OSObject &foreignOwner,&topologyOwner;
    IORecursiveLock &composition;const unsigned count;
    HoujiFullHostNativeMemory::Span foreign[HoujiFullHostNativeMemory::MaxForeign]{};
    ZornGen7InactiveOwner26 *parent=nullptr;ZornGen7ClockBoardInputResult26 prefix;
    Status status;OSObject *borrower=nullptr;
    Storage(IOService &p,IORegistryEntry &r,OSObject &f,OSObject &t,IORecursiveLock &g,unsigned c):
        platform(p),root(r),foreignOwner(f),topologyOwner(t),composition(g),count(c){}
    static void *operator new(size_t,void *p)noexcept{return p;}
};
IOReturn ZornGen7NativeBoardStage26::createAndPrepare(IOService &platform,IORegistryEntry &root,
    const HoujiFullHostNativeMemory::Span *foreign,unsigned count,OSObject &foreignOwner,
    OSObject &topologyOwner,IORecursiveLock &composition,ZornGen7NativeBoardStage26 *&out)
{
    if(out || !normal() || !inventory(foreign,count) || !IORecursiveLockHaveLock(&composition))return kIOReturnBadArgument;
    uint32_t empty=0;
    if(!__atomic_compare_exchange_n(&preparationAttempted,&empty,1u,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return kIOReturnExclusiveAccess;
    auto *p=new ZornGen7NativeBoardStage26;if(!p)return kIOReturnNoMemory;
    if(!p->init()){p->release();return kIOReturnError;}
    p->retain();p->pinned_=true;out=p;
    platform.retain();root.retain();foreignOwner.retain();topologyOwner.retain();
    p->gate_=IOLockAlloc();if(!p->gate_)return kIOReturnNoMemory;
    void *bytes=IOMallocZero(sizeof(Storage));if(!bytes)return kIOReturnNoMemory;
    p->storage_=new(bytes)Storage(platform,root,foreignOwner,topologyOwner,composition,count);auto &s=*p->storage_;
    if(count)memcpy(s.foreign,foreign,size_t(count)*sizeof(*foreign));
    IOLockLock(p->gate_);s.status.phase=Phase::Preparing;IOLockUnlock(p->gate_);
    // Original real backend: memory/zero preparation,native GPU/GMU providers,
    // original native clock CPU mappings and actual fixed-XO registration.
    // Future hardware authority callbacks are neither required nor synthesized.
    s.prefix=ZornGen7PrepareRegistryBoardInputsWithNativeClocks26(platform,root,
        s.foreign,count,foreignOwner,topologyOwner,s.parent);
    // Capture only scalar class/ancestry/open-state observations from the
    // actual GPU and GMU registry services. No IOService::open, resource read,
    // mapping, MMIO, power or GPU startup is issued by this census.
    const auto gpuProvider=observeProvider(root,"arm-io/gpu");
    const auto gmuProvider=observeProvider(root,"arm-io/gmu");
    const bool shareParent=gpuProvider.entryFound && gpuProvider.serviceFound && gpuProvider.parentFound &&
        gmuProvider.entryFound && gmuProvider.serviceFound && gmuProvider.parentFound &&
        gpuProvider.entryId && gmuProvider.entryId && gpuProvider.parentId &&
        gpuProvider.entryId!=gmuProvider.entryId && gpuProvider.parentId==gmuProvider.parentId;
    if(s.parent)s.parent->retain();
    const bool ready=s.parent && s.prefix.board.constructionReturned &&
        s.prefix.board.constructionStatus==kIOReturnSuccess && s.prefix.board.preparationReturned &&
        s.prefix.board.preparation.phase==ZornGen7InactiveOwner26::Phase::ResourcesRetainedCpuOnly &&
        s.prefix.board.preparation.zeroPreparedCpuOnly && s.prefix.clocksReturned &&
        s.prefix.clocksStatus==kIOReturnSuccess && s.prefix.xoReturned && s.prefix.xo.core_initialized;
    unsigned claimSelection=0;
    const bool explicitClaim=PE_parse_boot_argn("zorn26_gpu_provider_claim",&claimSelection,sizeof(claimSelection));
    unsigned guardedMaps=0;
    // The startup owner requires these provider opens before guarded mappings.
    // An explicit claim selection still controls board-only runs and overrides the derived request.
    const bool claimRequested=explicitClaim ? claimSelection==1 :
        PE_parse_boot_argn("zorn26_gpu_guarded_maps",&guardedMaps,sizeof(guardedMaps)) && guardedMaps==1;
    bool claimAttempted=false,claimHeld=false;
    IOReturn claimRaw=kIOReturnNotReady;
    if(claimRequested && ready && shareParent && !gpuProvider.isOpen && !gmuProvider.isOpen &&
       !gpuProvider.isInactive && !gmuProvider.isInactive){
        claimAttempted=true;
        claimRaw=s.parent->prepareGpuProviderClaims();
        claimHeld=claimRaw==kIOReturnSuccess && s.parent->gpuProviderClaimsHeld();
    }
    IOLockLock(p->gate_);s.status.boardConstructionReturned=s.prefix.board.constructionReturned;
    if(s.prefix.board.constructionReturned)s.status.boardConstructionRaw=s.prefix.board.constructionStatus;
    s.status.boardPreparationReturned=s.prefix.board.preparationReturned;
    s.status.clocksReturned=s.prefix.clocksReturned;if(s.prefix.clocksReturned)s.status.clocksRaw=s.prefix.clocksStatus;
    s.status.xoReturned=s.prefix.xoReturned;if(s.prefix.xoReturned)s.status.xoCoreInitialized=s.prefix.xo.core_initialized;
    s.status.gpuProvider=gpuProvider;s.status.gmuProvider=gmuProvider;
    s.status.gpuGmuShareParentObserved=shareParent;
    s.status.providerClaimRequested=claimRequested;s.status.providerClaimAttempted=claimAttempted;
    s.status.providerClaimRaw=claimRaw;s.status.providerClaimHeld=claimHeld;
    s.status.phase=ready?Phase::Prepared:Phase::Rejected;IOLockUnlock(p->gate_);
    if(ready)return kIOReturnSuccess;
    if(s.prefix.board.constructionReturned && s.prefix.board.constructionStatus)return s.prefix.board.constructionStatus;
    if(s.prefix.clocksReturned && s.prefix.clocksStatus)return s.prefix.clocksStatus;
    return kIOReturnNotReady; // No inferred lower error,cleanup,retry or hardware result.
}
bool ZornGen7NativeBoardStage26::matchesHeld(IOService &platform,IORegistryEntry &root,
    const HoujiFullHostNativeMemory::Span *foreign,unsigned count,OSObject &foreignOwner,OSObject &topologyOwner)
{
    auto &s=*storage_;
    if(s.status.phase!=Phase::Prepared || s.borrower || !s.parent || &platform!=&s.platform || &root!=&s.root ||
       &foreignOwner!=&s.foreignOwner || &topologyOwner!=&s.topologyOwner || count!=s.count)return false;
    for(unsigned i=0;i<count;++i)if(foreign[i].va!=s.foreign[i].va || foreign[i].pa!=s.foreign[i].pa || foreign[i].bytes!=s.foreign[i].bytes)return false;
    return true;
}
bool ZornGen7NativeBoardStage26::matchesPreparedInputs(IOService &p,IORegistryEntry &r,
    const HoujiFullHostNativeMemory::Span *f,unsigned n,OSObject &fo,OSObject &to)
{
    if(!normal() || !storage_ || !gate_ || !inventory(f,n))return false;
    IOLockLock(gate_);const bool match=matchesHeld(p,r,f,n,fo,to);IOLockUnlock(gate_);return match;
}
bool ZornGen7NativeBoardStage26::takePreparedPrefixOnce(IOService &p,IORegistryEntry &r,
    const HoujiFullHostNativeMemory::Span *f,unsigned n,OSObject &fo,OSObject &to,OSObject &borrower,
    ZornGen7InactiveOwner26 *&out,ZornGen7ClockBoardInputResult26 &prefix)
{
    if(out || !normal() || !storage_ || !gate_ || !inventory(f,n))return false;
    auto &s=*storage_;IORecursiveLockLock(&s.composition);IOLockLock(gate_);
    const bool match=matchesHeld(p,r,f,n,fo,to);
    if(match){borrower.retain();s.borrower=&borrower;out=s.parent;prefix=s.prefix;s.status.phase=Phase::HandedOff;}
    IOLockUnlock(gate_);IORecursiveLockUnlock(&s.composition);return match;
}
ZornGen7NativeBoardStage26::Status ZornGen7NativeBoardStage26::readStatus()
{
    if(!normal() || !storage_ || !gate_)return {};
    IOLockLock(gate_);const auto result=storage_->status;IOLockUnlock(gate_);return result;
}
bool ZornGen7NativeBoardStage26::gpuProviderClaimsHeld() const
{
    if(!normal() || !storage_ || !gate_)return false;
    IOLockLock(gate_);
    auto *parent=storage_->parent;
    const bool staged=storage_->status.providerClaimRequested &&
        storage_->status.providerClaimAttempted && storage_->status.providerClaimHeld && parent;
    IOLockUnlock(gate_);
    return staged && parent->gpuProviderClaimsHeld();
}
void ZornGen7NativeBoardStage26::free(){if(pinned_)return;OSObject::free();}
