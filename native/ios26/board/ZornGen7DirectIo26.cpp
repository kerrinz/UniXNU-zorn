// SPDX-License-Identifier: MIT
#include "ZornGen7DirectIo26.h"
#include "ZornGen7HostRing26.h"
#include "ZornGen7TaskAdmission26.h"
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IOLib.h>
#include <kern/task.h>
#include <kern/task_ref.h>
#include <os/cpp_util.h>
#include <string.h>
OSDefineMetaClassAndStructors(ZornGen7DirectIoService26,IOService)
OSDefineMetaClassAndStructors(ZornGen7DirectIoClient26,IOUserClient)
static_assert(__is_same(decltype(((IOUserClient*)nullptr)->removeMappingForDescriptor(nullptr)),IOMemoryMap*));
IOReturn ZornGen7DirectIoService26::createAndPublish(ZornGen7HostRing26 &owner,IOService *&out)
{
    if(out)return kIOReturnBadArgument;auto *platform=IOService::getPlatform();if(!platform)return kIOReturnNotReady;
    auto *p=new ZornGen7DirectIoService26;if(!p)return kIOReturnNoMemory;
    if(!p->init()){p->release();return kIOReturnNoMemory;}owner.retain();p->owner_=&owner;
    // Retain every partial after attachment has been attempted.
    out=p;if(!p->attach(platform) || !p->start(platform))return kIOReturnNotReady;
    p->setName("ZornGen7DirectKernelIo");p->registerService();return kIOReturnSuccess;
}
void ZornGen7DirectIoService26::free(){if(owner_)owner_->release();owner_=nullptr;IOService::free();}
IOReturn ZornGen7DirectIoService26::newUserClient(task_t task,void *security,UInt32 type,OSDictionary *properties,IOUserClient **out)
{
    if(out)*out=nullptr;if(!out || !owner_)return kIOReturnBadArgument;
    // Normal OS open/filter path stays intact. This is a kernel qualification
    // endpoint;the boot VM is never advertised as an isolated app context.
    if(task!=kernel_task || type!=0x4147)return kIOReturnNotPermitted;
    const auto serviceAdmission=ZornGen7AdmitTaskService26(*this,task,type);
    if(serviceAdmission)return serviceAdmission; // no GPU attempt and no consumed session
    uint32_t expected=0;if(!__atomic_compare_exchange_n(&attempted_,&expected,1u,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return kIOReturnExclusiveAccess;
    auto *p=new ZornGen7DirectIoClient26;if(!p)return kIOReturnNoMemory;
    if(!p->initWithTask(task,security,type,properties)){p->release();return kIOReturnNoMemory;}
    task_reference(task);p->openingTask_=task;
    p->serial_=IOLockAlloc();p->views_=IONewZero(ZornGen7DirectIoClient26::View,ZornGen7DirectIoClient26::ViewCount);
    if(!p->serial_ || !p->views_){p->release();return kIOReturnNoMemory;}
    owner_->retain();p->owner_=owner_;p->retain();p->pinned_=true;
    if(!p->attach(this) || !p->start(this))return kIOReturnNotReady;
    const auto clientAdmission=ZornGen7AdmitTaskClient26(*p,p->openingTask_,type);
    if(clientAdmission){
        // No GPU session/table/BO has been created. This unpublished client
        // has only normal IOKit metadata/task/filter references to unwind.
        p->stop(this);p->detach(this);p->pinned_=false;p->release();p->release();
        return clientAdmission;
    }
    const auto raw=owner_->beginKernelIo(*p,p->openingTask_);if(raw)return raw;p->live_=true;*out=p;return kIOReturnSuccess;
}
IOReturn ZornGen7DirectIoClient26::dropViews(uint32_t token)
{
    if(viewError_)return viewError_;if(token>ViewCount)return kIOReturnBadArgument;
    for(size_t i=0;i<ViewCount;++i){auto &v=views_[i];if(!v.descriptor || (token && token!=i+1))continue;
        while(auto *mapping=removeMappingForDescriptor(v.descriptor)){
            const auto raw=mapping->unmap();if(raw){v.quarantine=mapping;viewError_=raw;return raw;}mapping->release();
        }
        v.descriptor->release();v.descriptor=nullptr;
    }
    return kIOReturnSuccess;
}
IOReturn ZornGen7DirectIoClient26::run(uint32_t method,const void *input,size_t inputBytes,void *output,size_t outputBytes)
{
    if(!serial_)return kIOReturnNotReady;IOLockLock(serial_);auto done=[&](IOReturn raw){IOLockUnlock(serial_);return raw;};
    if(!live_ || closing_ || viewError_ || !owner_ || !openingTask_)return done(kIOReturnNotReady);
    if(current_task()!=openingTask_)return done(kIOReturnNotPermitted);
    if(method==NativeAdrenoMethodBoCpuUnmap && input && inputBytes==sizeof(NativeAdrenoAbiBoCpuUnmap)){
        NativeAdrenoAbiBoCpuUnmap request{};memcpy(&request,input,sizeof(request));uint32_t leases=0;
        auto raw=owner_->kernelIoLeases(*this,request,leases);if(raw)return done(raw);
        if(leases<=1){raw=dropViews(request.token);if(raw)return done(raw);}
    }
    return done(owner_->dispatchKernelIo(*this,method,input,inputBytes,output,outputBytes));
}
IOReturn ZornGen7DirectIoClient26::action(OSObject *object,void *,IOExternalMethodArguments *args)
{
    auto *p=OSDynamicCast(ZornGen7DirectIoClient26,object);if(!p || !args)return kIOReturnBadArgument;
    return p->run(args->selector,args->structureInput,args->structureInputSize,args->structureOutput,args->structureOutputSize);
}
IOReturn ZornGen7DirectIoClient26::externalMethod(uint32_t selector,IOExternalMethodArguments *args,IOExternalMethodDispatch *,OSObject *,void *)
{
    static const IOExternalMethodDispatch table[]={
        {action,0,0,0,sizeof(NativeAdrenoAbiParams)},
        {action,0,sizeof(NativeAdrenoAbiBoAlloc),0,sizeof(NativeAdrenoAbiBoAllocReply)},
        {action,0,sizeof(NativeAdrenoAbiBoMap),0,sizeof(NativeAdrenoAbiBoMapReply)},
        {action,0,sizeof(NativeAdrenoAbiBoFree),0,0},
        {action,0,sizeof(NativeAdrenoAbiSubmit),0,sizeof(NativeAdrenoAbiSubmitReply)},
        {action,0,sizeof(NativeAdrenoAbiWaitFence),0,0},
        {action,0,0,0,sizeof(NativeAdrenoAbiTimestamp)},
        {action,0,0,0,sizeof(NativeAdrenoAbiStatus)},
        {action,0,sizeof(NativeAdrenoAbiMetadata),0,0},
        {action,0,sizeof(NativeAdrenoAbiMetadata),0,sizeof(NativeAdrenoAbiMetadata)},
        {action,0,sizeof(NativeAdrenoAbiQueue),0,sizeof(NativeAdrenoAbiQueueReply)},
        {action,0,sizeof(NativeAdrenoAbiQueue),0,0},
        {action,0,sizeof(NativeAdrenoAbiBoCpuMap),0,sizeof(NativeAdrenoAbiBoCpuMapReply)},
        {action,0,sizeof(NativeAdrenoAbiBoCpuUnmap),0,0},
        {action,0,0,0,sizeof(NativeAdrenoAbiDeviceInfo)},
        {action,0,sizeof(NativeAdrenoAbiBoImport),0,sizeof(NativeAdrenoAbiBoAllocReply)},
        {action,0,sizeof(NativeAdrenoAbiSubmitBatch),0,sizeof(NativeAdrenoAbiSubmitReply)}};
    if(selector<1 || selector>sizeof(table)/sizeof(table[0]))return kIOReturnUnsupported;
    return IOUserClient::externalMethod(selector,args,const_cast<IOExternalMethodDispatch *>(&table[selector-1]),this,nullptr);
}
IOReturn ZornGen7DirectIoClient26::clientMemoryForType(UInt32 token,IOOptionBits *options,IOMemoryDescriptor **out)
{
    if(out)*out=nullptr;if(!out || !options || !serial_ || !token || token>ViewCount)return kIOReturnBadArgument;
    IOLockLock(serial_);auto done=[&](IOReturn raw){IOLockUnlock(serial_);return raw;};
    if(!live_ || closing_ || viewError_)return done(kIOReturnNotReady);
    // Recheck a cached view too;quarantined or retired backing cannot grant a
    // new CPU lease. The descriptor identity is retained across XNU unmap.
    IOMemoryDescriptor *actual=nullptr;auto raw=owner_->copyKernelIoView(*this,token,actual);if(raw)return done(raw);
    auto &view=views_[token-1];if(view.descriptor)actual->release();else view.descriptor=actual;
    view.descriptor->retain();*out=view.descriptor;*options=kIOMapAnywhere|kIOMapWriteCombineCache;return done(kIOReturnSuccess);
}
IOReturn ZornGen7DirectIoClient26::clientClose()
{
    if(!serial_)return kIOReturnNotReady;IOLockLock(serial_);
    if(!live_ || closing_ || viewError_){IOLockUnlock(serial_);return kIOReturnNotReady;}
    closing_=true;auto raw=dropViews(0);if(!raw)raw=owner_->closeKernelIo(*this);
    task_t task=TASK_NULL;if(!raw){live_=false;task=openingTask_;openingTask_=TASK_NULL;}
    IOLockUnlock(serial_);
    if(!raw){if(task)task_deallocate(task);terminate();if(pinned_){pinned_=false;release();}}return raw;
}
void ZornGen7DirectIoClient26::free()
{
    // A live/failed object has an explicit pin and must not reach free(). Do
    // not silently release descriptors/backing still possibly visible to VM.
    if(views_ && !live_ && !viewError_){IODelete(views_,View,ViewCount);views_=nullptr;}
    if(serial_)IOLockFree(serial_);serial_=nullptr;
    if(openingTask_){task_deallocate(openingTask_);openingTask_=TASK_NULL;}
    if(owner_)owner_->release();owner_=nullptr;IOUserClient::free();
}
