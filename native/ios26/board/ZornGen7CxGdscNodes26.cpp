/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7CxGdscNodes26.h"
#include "ZornGen7NativeDtEntry26.h"
#include "ZornGen7DarwinBoardOwner.h"
#include "ZornGen7CxNativeInput26.inc"
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOLib.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSDictionary.h>
#include <libkern/c++/OSSharedPtr.h>
#include <libkern/c++/OSSymbol.h>
#include <kern/sched_prim.h>
#include <machine/machine_routines.h>
namespace {
bool normal()
{return preemption_enabled() && !ml_at_interrupt_context() &&
 !(__builtin_arm_rsr64("DAIF")&((uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8)));}
bool propertiesMatch(IORegistryEntry &node,const ZornGen7CxNativeInput26::Node &expected)
{
    OSSharedPtr<OSDictionary> props(node.dictionaryWithProperties(),OSNoRetain);
    if(!props)return false;
    size_t retainedCount=expected.count;
    for(size_t i=0;i<expected.count;++i) {
        const auto &p=expected.properties[i];
        // XNU MakeReferenceTable consumes this exact ADT property into the
        // registry location and removes it from the property dictionary.
        if(!strcmp(p.key,"AAPL,unit-string")) {
            --retainedCount;const char *location=node.getLocation(gIODTPlane);
            if(!location || strlen(location)+1u!=p.count || memcmp(location,p.bytes,p.count))return false;
            continue;
        }
        auto *d=OSDynamicCast(OSData,props->getObject(p.key));
        if(!d || d->getLength()!=p.count || (p.count && !d->getBytesNoCopy()))return false;
        const auto *bytes=static_cast<const uint8_t *>(d->getBytesNoCopy());
        for(size_t j=0;j<p.count;++j)if(bytes[j]!=p.bytes[j])return false;
    }
    return props->getCount()==retainedCount;
}
bool u32(IORegistryEntry &node,const char *key,uint32_t expected)
{
    OSSharedPtr<OSObject> object(node.copyProperty(key),OSNoRetain);
    auto *d=OSDynamicCast(OSData,object.get());if(!d || d->getLength()!=4 || !d->getBytesNoCopy())return false;
    const auto *p=static_cast<const uint8_t *>(d->getBytesNoCopy());
    return (uint32_t(p[0])|(uint32_t(p[1])<<8)|(uint32_t(p[2])<<16)|(uint32_t(p[3])<<24))==expected;
}
}
struct ZornGen7CxGdscNodes26::Storage {
    IOService *platform=nullptr,*gmu=nullptr,*provider=nullptr;
    IORegistryEntry *root=nullptr,*soc=nullptr,*raw[2]{};
    OSObject *tree_owner=nullptr;OSSharedPtr<const OSSymbol> name;
    IOLock *gate=nullptr;bool attempted=false;
    static void *operator new(size_t,void *p) noexcept{return p;}
};
OSDefineMetaClassAndStructors(ZornGen7CxGdscNodes26,OSObject)
IOReturn ZornGen7CxGdscNodes26::create(IOService &platform,IORegistryEntry &root,IOService &gmu,
    OSObject &treeOwner,ZornGen7CxGdscNodes26 *&out)
{
    if(out || !normal())return kIOReturnBadArgument;
    auto *owner=new ZornGen7CxGdscNodes26;if(!owner)return kIOReturnNoMemory;
    if(!owner->init()){owner->release();return kIOReturnNoMemory;}
    owner->retain();owner->pinned_=true;out=owner;
    void *memory=IOMallocZero(sizeof(Storage));if(!memory)return kIOReturnNoMemory;
    owner->storage_=new(memory) Storage;auto &s=*owner->storage_;
    platform.retain();root.retain();gmu.retain();treeOwner.retain();
    s.platform=&platform;s.root=&root;s.gmu=&gmu;s.tree_owner=&treeOwner;s.gate=IOLockAlloc();
    return s.gate?kIOReturnSuccess:kIOReturnNoMemory;
}
IOReturn ZornGen7CxGdscNodes26::prepareAndBind(ZornGen7DarwinBoardOwner &board)
{
    if(!normal() || !storage_ || !storage_->gate)return kIOReturnNotReady;
    auto &s=*storage_;IOLockLock(s.gate);
    if(s.attempted){IOLockUnlock(s.gate);return kIOReturnNotReady;}
    s.attempted=true;IOLockUnlock(s.gate);
    if(!board.cxCoreNodeInputsAdmitted(*s.platform))return kIOReturnNotReady;
    OSSharedPtr<IORegistryEntry> gmu(IORegistryEntry::fromPath(ZornGen7CxNativeInput26::gmu_path+1,
        gIODTPlane,nullptr,nullptr,s.root),OSNoRetain);
    if(gmu.get()!=s.gmu || !u32(*gmu,"vddcx-supply",ZornGen7CxNativeInput26::cx_phandle))return kIOReturnBadArgument;
    s.soc=IORegistryEntry::fromPath("soc",gIODTPlane,nullptr,nullptr,s.root);if(!s.soc)return kIOReturnNotFound;
    for(size_t i=0;i<2;++i) {
        const auto &expected=ZornGen7CxNativeInput26::nodes[i];
        s.raw[i]=IORegistryEntry::fromPath(expected.path+1,gIODTPlane,nullptr,nullptr,s.root);
        if(!s.raw[i] || !propertiesMatch(*s.raw[i],expected))return kIOReturnBadArgument;
        OSSharedPtr<IORegistryEntry> parent(s.raw[i]->copyParentEntry(gIODTPlane),OSNoRetain);
        if(parent.get()!=s.soc)return kIOReturnNotReady;
    }
    // Preserve the actual fresh imported object. No active provider, PM
    // service or subclass is rebound. No hardware or regulator API is called.
    if(!ZornGen7NativeDtEntry26::canPromote(*s.raw[1]))return kIOReturnNotReady;
    s.provider=OSDynamicCast(IOService,s.raw[1]);
    if(!s.provider) {
        s.provider=new IOService;if(!s.provider)return kIOReturnNoMemory;
        if(!s.provider->init(s.raw[1],gIODTPlane))return kIOReturnError;
    }
    if(!s.provider->attach(s.platform))return kIOReturnNotAttached;
    OSSharedPtr<IORegistryEntry> parent(s.provider->copyParentEntry(gIOServicePlane),OSNoRetain);
    if(parent.get()!=s.platform)return kIOReturnNotAttached;
    s.name=OSSharedPtr<const OSSymbol>(s.provider->copyName(gIOServicePlane),OSNoRetain);
    if(!s.name)return kIOReturnNoMemory;
    const ZornGen7Clock::NativeClockRegistrationName actualName{
        s.name->getCStringNoCopy(),size_t(s.name->getLength())+1u};
    return board.constructOwnedCxGdscCore(*s.provider,*s.gmu,ZornGen7CxNativeInput26::parent_phandle,actualName,*this);
}
void ZornGen7CxGdscNodes26::free()
{if(pinned_)return;OSObject::free();}
