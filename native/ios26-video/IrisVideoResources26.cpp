// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "IrisVideoResources26.h"
#include "ZornGen7NativeDtEntry26.h"
#include "../video/board/ZornIrisResources.h"
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IOKitKeys.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOLib.h>
#include <libkern/c++/OSArray.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSSymbol.h>
#include <kern/sched_prim.h>
#include <machine/machine_routines.h>
#include "IrisVideoDtProperties26.inc"
static_assert(sizeof(IrisVideoDt26::nodes)/sizeof(IrisVideoDt26::nodes[0])==4);

OSDefineMetaClassAndStructors(IrisVideoResources26,OSObject);
namespace {
bool irisResourceContext26()
{return preemption_enabled() && !ml_at_interrupt_context() && ml_get_interrupts_enabled();}
bool irisResourceProperties26(IORegistryEntry &entry,const IrisVideoDt26::Node &expected)
{
    for(size_t i=0;i<expected.count;++i) {
        const auto &p=expected.properties[i];
        OSSharedPtr<OSObject> object(entry.copyProperty(p.key),OSNoRetain);
        auto *data=OSDynamicCast(OSData,object.get());
        if(!data || data->getLength()!=p.count || (p.count && !data->getBytesNoCopy()))return false;
        const auto *bytes=static_cast<const uint8_t *>(data->getBytesNoCopy());
        for(size_t j=0;j<p.count;++j)if(bytes[j]!=p.bytes[j])return false;
    }
    return true;
}
bool irisMappedInterrupt26(IORegistryEntry &vidc)
{
    OSSharedPtr<OSObject> namesObject(vidc.copyProperty(gIOInterruptControllersKey),OSNoRetain);
    OSSharedPtr<OSObject> specsObject(vidc.copyProperty(gIOInterruptSpecifiersKey),OSNoRetain);
    auto *names=OSDynamicCast(OSArray,namesObject.get());
    auto *specs=OSDynamicCast(OSArray,specsObject.get());
    if(!names || names->getCount()!=1 || !specs || specs->getCount()!=1)return false;
    auto *name=OSDynamicCast(OSSymbol,names->getObject(0));
    auto *spec=OSDynamicCast(OSData,specs->getObject(0));
    constexpr uint32_t expected[]={0,ZORN_IRIS_GIC_SPI,4}; // SPI, relative number, level high
    return name && name->isEqualTo(IrisVideoDt26::interruptControllerName) &&
           spec && spec->getLength()==sizeof(expected) && spec->getBytesNoCopy() &&
           !memcmp(spec->getBytesNoCopy(),expected,sizeof(expected));
}

}
struct IrisVideoResources26::Storage {
    IOService *platform=nullptr,*claimant=nullptr;
    IORegistryEntry *root=nullptr,*nodes[4]{};
    OSObject *tree_owner=nullptr;
    IOPlatformDevice *providers[4]{};
    bool attached[4]{},claimed[4]{},attempted=false,ready=false,borrowed=false,retired=false,retained=false;
    struct Window {
        OSObject *memoryProperty=nullptr;
        IOMemoryDescriptor *descriptor=nullptr;
        IOMemoryMap *map=nullptr;
        IOReturn prepare(IOPlatformDevice &device, uint64_t base, uint64_t bytes);
        IOReturn releaseUnused() {
            if(map) {
                const auto status=map->unmap();
                if(status)return status;
                map->release();map=nullptr;
            }
            if(descriptor){descriptor->release();descriptor=nullptr;}
            if(memoryProperty){memoryProperty->release();memoryProperty=nullptr;}
            return kIOReturnSuccess;
        }
    } clock, vidc;
    static void *operator new(size_t,void *p) noexcept{return p;}
};
IOReturn IrisVideoResources26::Storage::Window::prepare(IOPlatformDevice &device, uint64_t base, uint64_t bytes)
{
    const IOReturn raw=device.getResources();
    if(raw)return raw;
    memoryProperty=device.copyProperty(gIODeviceMemoryKey);
    auto *array=OSDynamicCast(OSArray,memoryProperty);
    if(!array)return kIOReturnNotReady;
    IOMemoryDescriptor *found=nullptr;
    for(unsigned j=0;j<array->getCount();++j) {
        auto *md=OSDynamicCast(IOMemoryDescriptor,array->getObject(j));
        if(!md || md->getLength()!=bytes)continue;
        IOByteCount contiguous=0;
        if(md->getPhysicalSegment(0,&contiguous,kIOMemoryMapperNone)!=base ||
           contiguous<bytes)continue;
        if(found)return kIOReturnBadArgument;
        found=md;
    }
    if(!found)return kIOReturnNotFound;
    found->retain();descriptor=found;
    map=found->createMappingInTask(kernel_task,0,kIOMapAnywhere|kIOMapInhibitCache,0,bytes);
    if(!map)return kIOReturnNoMemory;
    const auto va=map->getVirtualAddress();
    if(!va || (va&7u) || bytes-1u>UINTPTR_MAX-va ||
       map->getLength()!=bytes || map->getPhysicalAddress()!=base ||
       map->getMemoryDescriptor()!=found || (map->getMapOptions()&kIOMapCacheMask)!=kIOMapInhibitCache)
        return kIOReturnNotReady;
    return kIOReturnSuccess;
}
IOReturn IrisVideoResources26::create(IOService &platform,IORegistryEntry &root,
    OSObject &treeOwner,IrisVideoResources26 *&output)
{
    if(output || !irisResourceContext26() || IOService::getPlatform()!=&platform ||
       !OSDynamicCast(IODTPlatformExpert,&platform))return kIOReturnBadArgument;
    auto *owner=new IrisVideoResources26;
    if(!owner)return kIOReturnNoMemory;
    if(!owner->init()){owner->release();return kIOReturnNoMemory;}
    void *memory=IOMallocZero(sizeof(Storage));
    if(!memory){owner->release();return kIOReturnNoMemory;}
    owner->storage_=new(memory) Storage;auto &s=*owner->storage_;
    owner->gate_=IOLockAlloc();
    if(!owner->gate_){owner->release();return kIOReturnNoMemory;}
    // CPU-only failures above release their storage. Pin before the first
    // registry mutation; the board then receives even a partial native owner.
    owner->retain();owner->pinned_=true;output=owner;
    platform.retain();root.retain();treeOwner.retain();
    s.platform=&platform;s.root=&root;s.tree_owner=&treeOwner;
    return kIOReturnSuccess;
}
IOReturn IrisVideoResources26::prepare(int32_t *stepOut)
{
    auto setStep=[&](int32_t step){if(stepOut)*stepOut=step;};
    if(!storage_ || !gate_ || !irisResourceContext26()){setStep(101);return kIOReturnNotReady;}
    auto &s=*storage_;IOLockLock(gate_);
    if(s.attempted){IOLockUnlock(gate_);setStep(102);return kIOReturnNotReady;}
    s.attempted=true;IOLockUnlock(gate_);
    auto fail=[&](IOReturn r,int32_t step){setStep(step);IOLockLock(gate_);s.retained=true;IOLockUnlock(gate_);return r;};
    auto *expert=OSDynamicCast(IODTPlatformExpert,s.platform);
    if(!expert || IOService::getPlatform()!=s.platform)return fail(kIOReturnNotReady,103);
    IORegistryEntry *expectedParent=s.root;
    OSSharedPtr<IORegistryEntry> bus(IORegistryEntry::fromPath(
        IrisVideoDt26::irqAncestors[0].path,gIODTPlane,nullptr,nullptr,s.root),OSNoRetain);
    OSSharedPtr<IORegistryEntry> gic(IORegistryEntry::fromPath(
        IrisVideoDt26::irqAncestors[1].path,gIODTPlane,nullptr,nullptr,s.root),OSNoRetain);
    IORegistryEntry *ancestors[]={bus.get(),gic.get()};
    for(unsigned i=0;i<2;++i) {
        auto *entry=ancestors[i];
        if(!entry)return fail(kIOReturnNotFound,104+int32_t(i));
        OSSharedPtr<IORegistryEntry> parent(entry->copyParentEntry(gIODTPlane),OSNoRetain);
        if(parent.get()!=expectedParent || !irisResourceProperties26(*entry,IrisVideoDt26::irqAncestors[i]))
            return fail(kIOReturnNotReady,106+int32_t(i));
        expectedParent=entry;
    }
    // Check the complete generated native properties before moving any node.
    for(unsigned i=0;i<4;++i) {
        s.nodes[i]=IORegistryEntry::fromPath(IrisVideoDt26::nodes[i].path,gIODTPlane,nullptr,nullptr,s.root);
        if(!s.nodes[i])return fail(kIOReturnNotFound,110+int32_t(i));
        OSSharedPtr<IORegistryEntry> parent(s.nodes[i]->copyParentEntry(gIODTPlane),OSNoRetain);
        if(parent.get()!=s.root)return fail(kIOReturnNotReady,114+int32_t(i));
#ifndef KERNEL
        if(!ZornGen7NativeDtEntry26::canPromote(*s.nodes[i]))return fail(kIOReturnNotReady,140+int32_t(i));
#endif
        if(!irisResourceProperties26(*s.nodes[i],IrisVideoDt26::nodes[i]))return fail(kIOReturnNotReady,150+int32_t(i));
    }
    if(!irisMappedInterrupt26(*s.nodes[3]))return fail(kIOReturnNotReady,118);
    s.claimant=new IOService;
    if(!s.claimant)return fail(kIOReturnNoMemory,119);
    if(!s.claimant->init())return fail(kIOReturnError,120);
    if(!s.claimant->attach(s.platform))return fail(kIOReturnNotAttached,121);
    for(unsigned i=0;i<4;++i) {
        // Only fresh, unmatched base nubs, or an unopened IOPlatformDevice
        // already created by AppleARMPE under expert.
        IOPlatformDevice *device=nullptr;
        if(ZornGen7NativeDtEntry26::canPromote(*s.nodes[i])) {
            device=new IOPlatformDevice;s.providers[i]=device;
            if(!device)return fail(kIOReturnNoMemory,123);
            if(!device->init(s.nodes[i],gIODTPlane))return fail(kIOReturnError,124);
            if(!device->attach(expert))return fail(kIOReturnNotAttached,125);
            s.attached[i]=true;
            if(device->getMetaClass()!=IOPlatformDevice::metaClass || device->getState()!=0 || device->pm_vars ||
               !irisResourceProperties26(*device,IrisVideoDt26::nodes[i]))return fail(kIOReturnNotReady,126+int32_t(i));
        } else {
#ifndef KERNEL
            return fail(kIOReturnNotReady,140+int32_t(i));
#else
            device=OSDynamicCast(IOPlatformDevice,s.nodes[i]);
            if(!device || device->getMetaClass()!=IOPlatformDevice::metaClass || device->getProvider()!=expert ||
               device->pm_vars || !irisResourceProperties26(*device,IrisVideoDt26::nodes[i]))
                return fail(kIOReturnNotReady,140+int32_t(i));
            device->retain();s.providers[i]=device;
#endif
        }
        if(!device->open(s.claimant,0,nullptr))return fail(kIOReturnExclusiveAccess,130);
        s.claimed[i]=true;
        if(!device->isOpen(s.claimant))return fail(kIOReturnNotOpen,131);
    }
    static_assert(ZORN_IRIS_REG_BASE+ZORN_IRIS_REG_BYTES==ZORN_IRIS_VIDEOCC_BASE);
    auto status=s.clock.prepare(*s.providers[0],ZORN_IRIS_VIDEOCC_BASE,ZORN_IRIS_VIDEOCC_BYTES);
    if(status)return fail(status,132);
    status=s.vidc.prepare(*s.providers[3],ZORN_IRIS_REG_BASE,ZORN_IRIS_REG_BYTES);
    if(!status) {
        const auto clock=s.clock.map->getVirtualAddress(), vidc=s.vidc.map->getVirtualAddress();
        if(clock<=vidc ? vidc-clock<ZORN_IRIS_VIDEOCC_BYTES : clock-vidc<ZORN_IRIS_REG_BYTES)
            status=kIOReturnBadArgument;
    }
    if(status) {
        // No windows have escaped. Stop at the first failed unmap.
        auto released=s.vidc.releaseUnused();
        if(!released)released=s.clock.releaseUnused();
        return fail(released ? released : status,133);
    }
    for(auto *device:s.providers)
        if(!device->isOpen(s.claimant) || device->pm_vars)return fail(kIOReturnNotReady,134);
    IOLockLock(gate_);s.ready=true;IOLockUnlock(gate_);return kIOReturnSuccess;
}
bool IrisVideoResources26::borrow(IOService &platform,IOService *(&providers)[4],IOMemoryMap *&map,IOMemoryMap *&vidcMap)
{
    if(!storage_ || !gate_ || !irisResourceContext26() || map || vidcMap || &map==&vidcMap)return false;
    for(auto *p:providers)if(p)return false;
    auto &s=*storage_;IOLockLock(gate_);
    bool ok=s.ready && !s.borrowed && !s.retained && !s.retired && s.platform==&platform && s.clock.map && s.vidc.map;
    if(ok)for(auto *p:s.providers)
        if(!p || !p->isOpen(s.claimant) || p->pm_vars)ok=false;
    if(ok) {
        s.borrowed=true;
        for(unsigned i=0;i<4;++i)providers[i]=s.providers[i];
        map=s.clock.map;vidcMap=s.vidc.map;
    }
    IOLockUnlock(gate_);return ok;
}
IOReturn IrisVideoResources26::retireUnused()
{
    if(!storage_ || !gate_ || !irisResourceContext26())return kIOReturnNotReady;
    auto &s=*storage_;IOLockLock(gate_);
    if(!s.ready || s.borrowed || s.retired || s.retained){IOLockUnlock(gate_);return kIOReturnNotReady;}
    for(auto *p:s.providers)if(!p->isOpen(s.claimant) || p->pm_vars) {
        s.retained=true;IOLockUnlock(gate_);return kIOReturnNotReady;
    }
    s.ready=false;IOLockUnlock(gate_);
    // No borrow has escaped and this class has issued no MMIO/DMA. Use the
    // actual unmap result; if it fails, retain the map and exclusive claims.
    Storage::Window *windows[]={&s.vidc,&s.clock};
    for(auto *window:windows) {
        const auto status=window->releaseUnused();
        if(status){IOLockLock(gate_);s.retained=true;IOLockUnlock(gate_);return status;}
    }
    for(unsigned i=4;i--;) {
        s.providers[i]->close(s.claimant,0);
        if(s.providers[i]->isOpen(s.claimant)) {
            IOLockLock(gate_);s.retained=true;IOLockUnlock(gate_);return kIOReturnNotReady;
        }
        s.claimed[i]=false;
    }
    IOLockLock(gate_);s.retired=true;IOLockUnlock(gate_);
    // Registry-promoted CPU nubs remain in their real tree; no depromotion,
    // provider unregister or powered-resource teardown is claimed here.
    return kIOReturnSuccess;
}
void IrisVideoResources26::free()
{
    if(pinned_)return;
    if(gate_){IOLockFree(gate_);gate_=nullptr;}
    if(storage_){IOFree(storage_,sizeof(Storage));storage_=nullptr;}
    OSObject::free();
}
