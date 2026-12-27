// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornGen7CommandDbReadIntent26.h"
#include <IOKit/IOLib.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IOLocks.h>
#include <kern/thread.h>
#include <kern/sched_prim.h>
#include <machine/machine_routines.h>
#include <pexpert/pexpert.h>
OSDefineMetaClassAndStructors(ZornGen7CommandDbReadIntent26,OSObject);
namespace {
uint32_t factoryAttempted=0;
bool normal(){return preemption_enabled() && !ml_at_interrupt_context() && ml_get_interrupts_enabled();}
}
struct ZornGen7CommandDbReadIntent26::Storage {
    IOService *platform=nullptr,*provider=nullptr;OSObject *codeOwner=nullptr;
    IOMemoryDescriptor *descriptor=nullptr;thread_t thread=THREAD_NULL;
    IOLock *gate=nullptr;bool attempted=false,capturedResources=false;
    static void *operator new(size_t,void *p)noexcept{return p;}
};
IOReturn ZornGen7CommandDbReadIntent26::createForExplicitTrial(IOService &platform,OSObject &codeOwner,
    ZornGen7CommandDbReadIntent26 *&out)
{return createImpl(platform,codeOwner,false,out);}
IOReturn ZornGen7CommandDbReadIntent26::createForCapturedResources(IOService &platform,OSObject &codeOwner,
    ZornGen7CommandDbReadIntent26 *&out)
{return createImpl(platform,codeOwner,true,out);}
bool ZornGen7CommandDbReadIntent26::isCapturedResourceIntent() const
{return storage_ && storage_->capturedResources;}
IOReturn ZornGen7CommandDbReadIntent26::createImpl(IOService &platform,OSObject &codeOwner,bool capturedResources,
    ZornGen7CommandDbReadIntent26 *&out)
{
    if(out || !normal() || IOService::getPlatform()!=&platform)return kIOReturnBadArgument;
    unsigned selected=0,other=0;
    // This is an execution selector in a future reviewed exact boot packet,
    // not authentication,firmware permission,or evidence that a CPU read works.
    const char *selector=capturedResources?"zorn26_commanddb_resources":"zorn26_commanddb_source_read";
    const char *excluded=capturedResources?"zorn26_commanddb_source_read":"zorn26_commanddb_resources";
    if(!PE_parse_boot_argn(selector,&selected,sizeof(selected)) || selected!=1 ||
       (PE_parse_boot_argn(excluded,&other,sizeof(other)) && other))
        return kIOReturnNotPermitted;
    uint32_t expected=0;
    if(!__atomic_compare_exchange_n(&factoryAttempted,&expected,1u,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))
        return kIOReturnExclusiveAccess;
    auto *p=new ZornGen7CommandDbReadIntent26;if(!p)return kIOReturnNoMemory;
    if(!p->init()){p->release();return kIOReturnNoMemory;}
    void *memory=IOMallocZero(sizeof(Storage));if(!memory){p->release();return kIOReturnNoMemory;}
    p->storage_=new(memory)Storage;auto &s=*p->storage_;s.capturedResources=capturedResources;
    s.gate=IOLockAlloc();if(!s.gate){p->release();return kIOReturnNoMemory;}
    s.platform=&platform;platform.retain();s.codeOwner=&codeOwner;codeOwner.retain();
    s.thread=current_thread();thread_reference(s.thread);
    out=p;return kIOReturnSuccess; // CPU intent object only;no access was attempted.
}
IOReturn ZornGen7CommandDbReadIntent26::claimOneCpuRead(IOService &provider,IOMemoryDescriptor &descriptor,
    uint64_t physical,size_t bytes)
{
    if(!normal() || !storage_ || !storage_->gate)return kIOReturnNotReady;
    auto &s=*storage_;if(current_thread()!=s.thread || IOService::getPlatform()!=s.platform)return kIOReturnNotPermitted;
    IOLockLock(s.gate);auto done=[&](IOReturn raw){IOLockUnlock(s.gate);return raw;};
    if(s.attempted)return done(kIOReturnExclusiveAccess);s.attempted=true;
    // Source identity/extent admission only. No claim about original firmware
    // writers,cache aliases,actual access or hardware stability follows.
    if(physical!=0x81c60000ULL || bytes!=0x20000ULL || provider.getDeviceMemoryCount()!=1 ||
       provider.getDeviceMemoryWithIndex(0)!=&descriptor || descriptor.getLength()!=bytes)
        return done(kIOReturnBadArgument);
    IOByteCount contiguous=0;
    const auto actual=descriptor.getPhysicalSegment(0,&contiguous,kIOMemoryMapperNone);
    if(actual!=physical || contiguous<bytes)return done(kIOReturnBadArgument);
    provider.retain();descriptor.retain();s.provider=&provider;s.descriptor=&descriptor;
    return done(kIOReturnSuccess); // Intent claimed,not a successful native read.
}
void ZornGen7CommandDbReadIntent26::free()
{
    if(storage_){auto &s=*storage_;
        if(s.descriptor)s.descriptor->release();if(s.provider)s.provider->release();
        if(s.thread!=THREAD_NULL)thread_deallocate(s.thread);
        if(s.codeOwner)s.codeOwner->release();if(s.platform)s.platform->release();
        if(s.gate)IOLockFree(s.gate);IOFree(storage_,sizeof(Storage));storage_=nullptr;
    }
    OSObject::free();
}
