// SPDX-License-Identifier: GPL-2.0-only
#include "ZornGen7QtbFence26.h"
#include "ZornGen7SmmuRuntimePm26.h"
#include "ZornGen7IccInputs26.h"
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IOKitKeys.h>
#include <IOKit/IOLib.h>
#include <libkern/c++/OSSharedPtr.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSArray.h>
#include <kern/task.h>
#include <kern/sched_prim.h>
#include <machine/machine_routines.h>
OSDefineMetaClassAndStructors(ZornGen7QtbFence26,OSObject);
namespace {
bool hasString(IOService &provider,const char *wanted,size_t length){
    OSSharedPtr<OSObject> value(provider.copyProperty("compatible"),OSNoRetain);
    auto *data=OSDynamicCast(OSData,value.get());if(!data || !data->getBytesNoCopy())return false;
    const auto *p=static_cast<const uint8_t *>(data->getBytesNoCopy());const size_t n=data->getLength();
    for(size_t at=0;at<n;){size_t end=at;while(end<n && p[end])++end;if(end==n)return false;
        if(end-at==length){bool equal=true;for(size_t i=0;i<length;++i)if(p[at+i]!=uint8_t(wanted[i]))equal=false;if(equal)return true;}at=end+1;}
    return false;
}
void ordered(){__asm__ volatile("dsb sy" ::: "memory");}
}
IOReturn ZornGen7QtbFence26::createAndHalt(IOService &controller,IOService &provider,
    IOMemoryDescriptor &descriptor,ZornGen7SmmuRuntimePm26 &pm,ZornGen7IccInputs26 &power,IORecursiveLock &gate,
    OSObject &owner,unsigned budget,ZornGen7QtbFence26 *&out,ZornGen7QtbFenceResult26 &result)
{
    if(out || result.attempted || !budget || budget>1048576 || !preemption_enabled() ||
       ml_at_interrupt_context() || !ml_get_interrupts_enabled() || !IORecursiveLockHaveLock(&gate) ||
       !pm.nativeHeldFor(controller,gate))return kIOReturnBadArgument;
    result.attempted=true;
    if(provider.getMetaClass()!=IOPlatformDevice::metaClass || provider.getProvider()!=&controller ||
       provider.isInactive() || !hasString(provider,"qcom,qtb500",sizeof("qcom,qtb500")-1) ||
       !hasString(provider,"qcom,qsmmuv500-tbu",sizeof("qcom,qsmmuv500-tbu")-1))return kIOReturnUnsupported;
    const char *const refused[]={"qcom,no-qtb-atos-halt","qcom,opt-out-tbu-halting"};
    for(const char *key:refused){
        OSSharedPtr<OSObject> property(provider.copyProperty(key),OSNoRetain);if(property)return kIOReturnUnsupported;
    }
    // Real native descriptor only. This exact K80 source aperture supplies no
    // permission or fallback physical allocation;caller must publish its nub.
    if(descriptor.getLength()!=0x1000u)return kIOReturnBadArgument;
    IOByteCount contiguous=0;
    if(descriptor.getPhysicalSegment(0,&contiguous,kIOMemoryMapperNone)!=0x3de8000u || contiguous<0x1000u)return kIOReturnBadArgument;
    OSSharedPtr<OSObject> property(provider.copyProperty(gIODeviceMemoryKey),OSNoRetain);
    auto *array=OSDynamicCast(OSArray,property.get());unsigned matches=0;
    if(array)for(unsigned i=0;i<array->getCount();++i)if(array->getObject(i)==&descriptor)++matches;
    if(matches!=1)return kIOReturnBadArgument;
    auto *created=new ZornGen7QtbFence26;if(!created)return kIOReturnNoMemory;
    if(!created->init()){created->release();return kIOReturnNoMemory;}
    created->retain();created->pinned_=true;out=created;
    controller.retain();provider.retain();descriptor.retain();pm.retain();owner.retain();
    created->controller_=&controller;created->provider_=&provider;created->descriptor_=&descriptor;
    power.retain();created->power_=&power;
    created->pm_=&pm;created->owner_=&owner;created->gate_=&gate;
    created->client_=new IOService;if(!created->client_)return kIOReturnNoMemory;
    if(!created->client_->init() || !created->client_->attach(&controller))return kIOReturnNotAttached;
    result.opened=provider.open(created->client_,0,nullptr);
    if(!result.opened || !provider.isOpen(created->client_))return kIOReturnExclusiveAccess;
    result.power_raw=power.acquireTbuPower(provider,controller);result.power_returned=true;
    if(result.power_raw!=kIOReturnSuccess || !power.tbuPowerHeldFor(provider))return result.power_raw==kIOReturnSuccess?kIOReturnNotReady:result.power_raw;
    created->map_=descriptor.createMappingInTask(kernel_task,0,kIOMapAnywhere|kIOMapInhibitCache,0,0x1000u);
    if(!created->map_ || created->map_->getLength()!=0x1000u || !created->map_->getVirtualAddress())return kIOReturnNoResources;
    result.mapped=true;const uintptr_t base=created->map_->getVirtualAddress();
    auto *request=reinterpret_cast<volatile uint64_t *>(base+0x410u);
    auto *ack=reinterpret_cast<volatile uint64_t *>(base+0x418u);
    ordered();result.req_before=*request;ordered();result.req_before_returned=true;
    result.ack_before=*ack;ordered();result.ack_before_returned=true;
    if((result.req_before|result.ack_before)&1u)return kIOReturnNotReady; // Not our prior halt.
    *request=result.req_before|UINT64_C(1);ordered();result.request_returned=true;
    for(unsigned i=0;i<budget;++i){result.ack=*ack;ordered();result.ack_returned=true;++result.reads;
        if(result.ack&1u){
            if(!provider.isOpen(created->client_) || provider.isInactive() || !pm.nativeHeldFor(controller,gate))return kIOReturnNotReady;
            if(!power.tbuPowerHeldFor(provider))return kIOReturnNotReady;
            created->halted_=true;result.held=true;return kIOReturnSuccess;
        }
    }
    // Source qtb500 halt request/poll,not ordinary TBU 32bit SID/debug ACK.
    // Deliberate existing failure-retain policy:do not clear request on timeout,
    // auto-resume/reset or terminate a stalled transaction. Keep actual owner/map.
    // Budget counts reads;does not claim Linux100us wall-clock equivalence.
    return kIOReturnTimeout;
}
// Reuse the already-open K80 GPU QTB after a completed controller fence; this second fence
// remains subordinate to the distinct producer-stop authority held by the SMMU domain.
IOReturn ZornGen7QtbFence26::rearmAfterQuiescedSmmuOperation(OSObject &owner,ZornGen7IccInputs26 &power,
    unsigned budget,ZornGen7QtbFenceResult26 &result)
{
    if(result.attempted || !budget || budget>1048576 || !preemption_enabled() || ml_at_interrupt_context() ||
       !ml_get_interrupts_enabled() || !gate_ || !IORecursiveLockHaveLock(gate_) || halted_ || !resumeAttempted_ ||
       !provider_ || !client_ || !map_ || !controller_ || !pm_ || power_!=&power ||
       !pm_->nativeHeldFor(*controller_,*gate_) || !provider_->isOpen(client_) || provider_->isInactive() ||
       power_->tbuPowerHeldFor(*provider_))return kIOReturnNotReady;
    result.attempted=true;owner.retain();rearm_owner_=&owner;
    result.power_raw=power_->acquireTbuPower(*provider_,*controller_);result.power_returned=true;
    if(result.power_raw!=kIOReturnSuccess || !power_->tbuPowerHeldFor(*provider_))
        return result.power_raw==kIOReturnSuccess?kIOReturnNotReady:result.power_raw;
    const uintptr_t base=map_->getVirtualAddress();if(!base)return kIOReturnNotReady;
    auto *request=reinterpret_cast<volatile uint64_t *>(base+0x410u);
    auto *ack=reinterpret_cast<volatile uint64_t *>(base+0x418u);
    ordered();result.req_before=*request;ordered();result.req_before_returned=true;
    result.ack_before=*ack;ordered();result.ack_before_returned=true;
    if((result.req_before|result.ack_before)&1u)return kIOReturnNotReady;
    *request=result.req_before|UINT64_C(1);ordered();result.request_returned=true;
    for(unsigned i=0;i<budget;++i){
        result.ack=*ack;ordered();result.ack_returned=true;++result.reads;
        if(result.ack&1u){
            if(!provider_->isOpen(client_) || provider_->isInactive() || !pm_->nativeHeldFor(*controller_,*gate_) ||
               !power_->tbuPowerHeldFor(*provider_))return kIOReturnNotReady;
            halted_=true;resumeAttempted_=false;result.held=true;return kIOReturnSuccess;
        }
    }
    // Leave the request asserted and retain power/mappings/owners on uncertainty.
    return kIOReturnTimeout;
}
IOReturn ZornGen7QtbFence26::resumeAfterQuiescedSmmuOperation(ZornGen7QtbFenceResult26 &result)
{
    if(!preemption_enabled() || ml_at_interrupt_context() || !ml_get_interrupts_enabled() || !gate_ ||
       !IORecursiveLockHaveLock(gate_) || !halted_ || resumeAttempted_ || !provider_ || !client_ || !map_ ||
       !power_ || !power_->tbuPowerHeldFor(*provider_) || !pm_ || !controller_ || !pm_->nativeHeldFor(*controller_,*gate_) ||
       !provider_->isOpen(client_))return kIOReturnNotReady;
    resumeAttempted_=true;result.resume_attempted=true;
    const uintptr_t base=map_->getVirtualAddress();auto *request=reinterpret_cast<volatile uint64_t *>(base+0x410u);
    ordered();const uint64_t before=*request;ordered();if(!(before&1u))return kIOReturnNotReady;
    *request=before&~UINT64_C(1);ordered();result.resume_write_returned=true;
    // Exact qtb500 write_sync:read SWID_LOW after clearing FENCEREQ.
    const uint32_t sync=*reinterpret_cast<volatile uint32_t *>(base);(void)sync;ordered();result.resume_sync_returned=true;
    result.resume_request=*request;ordered();result.resume_readback_returned=true;
    if(result.resume_request&1u || !provider_->isOpen(client_) || !power_->tbuPowerHeldFor(*provider_))return kIOReturnNotReady;
    halted_=false;result.held=false;result.resume_complete=true;return kIOReturnSuccess;
}
IOReturn ZornGen7QtbFence26::lowerPowerAfterWriteSync(ZornGen7QtbFenceResult26 &result)
{
    if(!result.resume_complete || halted_ || !power_ || !provider_ || result.power_release_returned)return kIOReturnNotReady;
    result.power_release_raw=power_->releaseTbuPower(*provider_);result.power_release_returned=true;return result.power_release_raw;
}
void ZornGen7QtbFence26::free(){if(pinned_)return;OSObject::free();}
