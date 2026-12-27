// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornGen7StockResources26.h"
#include "ZornGen7StockIdentitySource26.inc"
#include "ZornGen7NativeDtEntry26.h"
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IOKitKeys.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOLib.h>
#include <libkern/c++/OSArray.h>
#include <kern/sched_prim.h>
#include <machine/machine_routines.h>
OSDefineMetaClassAndStructors(ZornGen7StockResources26,OSObject)
namespace {
constexpr const char *paths[]={"qfprom","smem","tcsr-mutex-regs"};
bool normal(){return preemption_enabled() && !ml_at_interrupt_context() && ml_get_interrupts_enabled();}
}
struct ZornGen7StockResources26::Storage {
    IOService *platform=nullptr;IORegistryEntry *root=nullptr;OSObject *owner=nullptr;
    IORegistryEntry *nodes[3]{},*parents[3]{};IOService *providers[3]{};IOPlatformDevice *nubs[3]{};
    OSObject *properties[3]{},*existingProperties[3]{};IOMemoryDescriptor *descriptors[3]{};
    bool ready=false,readAttempted=false;IOReturn readRaw=kIOReturnNotReady;bool readReturned=false;
    ZornGen7StockIdentity26 *identity=nullptr;
    static void *operator new(size_t,void *p)noexcept{return p;}
};
IOReturn ZornGen7StockResources26::create(IOService &platform,IORegistryEntry &root,OSObject &owner,ZornGen7StockResources26 *&out)
{
    if(out || !normal())return kIOReturnBadArgument;
    auto *p=new ZornGen7StockResources26;if(!p)return kIOReturnNoMemory;
    if(!p->init()){p->release();return kIOReturnNoMemory;}
    p->retain();p->pinned_=true;out=p;platform.retain();root.retain();owner.retain();
    void *memory=IOMallocZero(sizeof(Storage));if(!memory)return kIOReturnNoMemory;
    p->storage_=new(memory)Storage;auto &s=*p->storage_;s.platform=&platform;s.root=&root;s.owner=&owner;
    p->gate_=IORecursiveLockAlloc();if(!p->gate_)return kIOReturnNoMemory;
    return p->resolve();
}
IOReturn ZornGen7StockResources26::resolve()
{
    using namespace ZornGen7StockSource26;auto &s=*storage_;
    auto *expert=OSDynamicCast(IODTPlatformExpert,s.platform);
    for(unsigned i=0;i<3;++i){
        s.nodes[i]=IORegistryEntry::fromPath(paths[i],gIODTPlane,nullptr,nullptr,s.root);
        if(!s.nodes[i])return kIOReturnNotFound;
        s.parents[i]=s.nodes[i]->copyParentEntry(gIODTPlane);if(!s.parents[i] || s.parents[i]!=s.root)return kIOReturnNotReady;
        auto *existing=OSDynamicCast(IOService,s.nodes[i]);if(ZornGen7NativeDtEntry26::canPromote(*s.nodes[i]))existing=nullptr;
        if(existing){
            auto *provider=existing->getProvider();if(!provider)return kIOReturnNotReady;
            if(auto *native=OSDynamicCast(IOPlatformDevice,existing)){
                if(expert && provider==expert){
                    s.existingProperties[i]=existing->copyProperty(gIODeviceMemoryKey);
                    if(s.existingProperties[i] && !OSDynamicCast(OSArray,s.existingProperties[i]))return kIOReturnNotReady;
                    if(!s.existingProperties[i]){const auto raw=native->IOPlatformDevice::getResources();if(raw)return raw;}
                }
            }
            existing->retain();s.providers[i]=existing;
        }else{
            if(!expert || !ZornGen7NativeDtEntry26::canPromote(*s.nodes[i]))return kIOReturnNotReady;
            s.nubs[i]=new IOPlatformDevice;if(!s.nubs[i])return kIOReturnNoMemory;
            if(!s.nubs[i]->init(s.nodes[i],gIODTPlane) || !s.nubs[i]->attach(expert))return kIOReturnNotReady;
            const auto raw=s.nubs[i]->getResources();if(raw)return raw;s.providers[i]=s.nubs[i];
        }
        s.properties[i]=s.providers[i]->copyProperty(gIODeviceMemoryKey);auto *array=OSDynamicCast(OSArray,s.properties[i]);
        if(!array || array->getCount()!=1)return kIOReturnNotReady;
        auto *d=OSDynamicCast(IOMemoryDescriptor,array->getObject(0));if(!d)return kIOReturnNotReady;
        IOByteCount contiguous=0;const auto physical=d->getPhysicalSegment(0,&contiguous,kIOMemoryMapperNone);
        if(physical!=regions[i].physical || d->getLength()!=regions[i].bytes || contiguous<regions[i].bytes)return kIOReturnNotReady;
        d->retain();s.descriptors[i]=d;
    }
    s.ready=true;return kIOReturnSuccess; // Resource identity only,no mapping or hardware grant.
}
IOReturn ZornGen7StockResources26::readIdentity(const ZornGen7OperationGuard26 &map,const ZornGen7StockAtomicAccess26 &atomic,
    unsigned budget,ZornGen7StockIdentity26 *&out)
{
    if(out || !storage_ || !gate_ || !normal())return kIOReturnNotReady;
    auto &s=*storage_;IORecursiveLockLock(gate_);
    if(!s.ready || s.readAttempted){IORecursiveLockUnlock(gate_);return kIOReturnNotReady;}
    s.readAttempted=true;IORecursiveLockUnlock(gate_);
    // Retaining this resources owner keeps the actual tree,authority cookie,
    // nubs and descriptors alive. No recursive lock spans real atomic IO.
    const auto raw=ZornGen7StockIdentity26::createAndRead(*s.providers[0],*s.providers[1],*s.providers[2],*this,map,atomic,budget,s.identity);
    IORecursiveLockLock(gate_);s.readRaw=raw;s.readReturned=true;out=s.identity;IORecursiveLockUnlock(gate_);return raw;
}
void ZornGen7StockResources26::free(){if(pinned_)return;OSObject::free();}
