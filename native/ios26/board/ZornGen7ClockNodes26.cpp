/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7ClockNodes26.h"
#include "ZornGen7DarwinBoardOwner.h"
#include "ZornGen7NativeDtEntry26.h"
#include "ZornGen7NativeClockInputMetadata26.inc"
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOLib.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSSharedPtr.h>
#include <libkern/c++/OSSymbol.h>

namespace {
bool normal(){return !(__builtin_arm_rsr64("DAIF")&((uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8)));}
bool equal(const char *a,const char *b)
{if(!a||!b)return false;for(size_t i=0;;++i){if(a[i]!=b[i])return false;if(!a[i])return true;}}
uint32_t little(const uint8_t *p)
{return uint32_t(p[0])|(uint32_t(p[1])<<8)|(uint32_t(p[2])<<16)|(uint32_t(p[3])<<24);}
struct Record {
    IORegistryEntry *entry=nullptr,*original=nullptr;ZornGen7Clock::NativeClockFirmwareNode node{};
    uint32_t identifier=0;bool has_cells=false;char path[512]{};
    const char *names[10]{};size_t extents[10]{};void *name_storage=nullptr;size_t name_bytes=0;
    ZornGen7Clock::NativeClockFirmwareSpecifier specs[10]{};uint32_t arguments[10]{};
};
bool matches(IORegistryEntry &entry,const ZornGen7NativeClockInput26::Node &expected)
{
    for(size_t i=0;i<expected.count;++i) {
        const auto &p=expected.properties[i];OSSharedPtr<OSObject> object(entry.copyProperty(p.key),OSNoRetain);
        auto *data=OSDynamicCast(OSData,object.get());if(!data || data->getLength()!=p.count)return false;
        const auto *bytes=static_cast<const uint8_t *>(data->getBytesNoCopy());if(p.count && !bytes)return false;
        for(size_t k=0;k<p.count;++k)if(bytes[k]!=p.bytes[k])return false;
    }
    for(size_t i=0;i<expected.absent_count;++i) {
        OSSharedPtr<OSObject> object(entry.copyProperty(expected.absent[i]),OSNoRetain);if(object)return false;
    }
    return true;
}
}
struct ZornGen7ClockNodes26::Storage {
    IOService *platform=nullptr;IORegistryEntry *root=nullptr;OSObject *tree_owner=nullptr;
    IOLock *gate=nullptr;bool attempted=false;Record records[19]{};
    IOService *rpmh=nullptr;OSSharedPtr<const OSSymbol> names[4];
    ZornGen7Clock::NativeClockFirmwareConsumer consumers[4]{};
    static void *operator new(size_t,void *p) noexcept{return p;}
};
OSDefineMetaClassAndStructors(ZornGen7ClockNodes26,OSObject)
IOReturn ZornGen7ClockNodes26::create(IOService &platform,IORegistryEntry &root,OSObject &treeOwner,ZornGen7ClockNodes26 *&out)
{
    if(out || !normal())return kIOReturnBadArgument;
    auto *owner=new ZornGen7ClockNodes26;if(!owner)return kIOReturnNoMemory;
    if(!owner->init()){owner->release();return kIOReturnNoMemory;}
    owner->retain();owner->pinned_=true;out=owner;
    void *memory=IOMallocZero(sizeof(Storage));if(!memory)return kIOReturnNoMemory;
    owner->storage_=new(memory) Storage;auto &s=*owner->storage_;
    platform.retain();root.retain();treeOwner.retain();s.platform=&platform;s.root=&root;s.tree_owner=&treeOwner;
    s.gate=IOLockAlloc();return s.gate?kIOReturnSuccess:kIOReturnNoMemory;
}
IOReturn ZornGen7ClockNodes26::prepareAndBind(ZornGen7DarwinBoardOwner &clocks)
{
    if(!normal() || !storage_ || !storage_->gate)return kIOReturnNotReady;
    auto &s=*storage_;IOLockLock(s.gate);
    if(s.attempted){IOLockUnlock(s.gate);return kIOReturnNotReady;}
    s.attempted=true;IOLockUnlock(s.gate);
    if(!clocks.nativeClockNodeInputsAdmitted(*s.platform))return kIOReturnNotReady;
    static_assert(ZornGen7NativeClockInput26::node_count==19,"Exact qualified native clock projection");
    for(size_t i=0;i<19;++i) {
        auto &r=s.records[i];const auto &m=ZornGen7NativeClockInput26::nodes[i];
        if(m.parent>=int32_t(i) || (i && m.parent<0) || (!i && m.parent!=-1))return kIOReturnBadArgument;
        r.entry=i?IORegistryEntry::fromPath(m.path+1,gIODTPlane,nullptr,nullptr,s.root):s.root;
        if(!i)r.entry->retain();if(!r.entry)return kIOReturnNotFound;
        r.original=r.entry;
        if(m.parent>=0) {
            OSSharedPtr<IORegistryEntry> parent(r.entry->copyParentEntry(gIODTPlane),OSNoRetain);
            if(parent.get()!=s.records[m.parent].entry)return kIOReturnNotReady;
        }
        if(!matches(*r.entry,m))return kIOReturnBadArgument;
        if(i==9) {
            // Genuine source clock-controller child under the same actual DRV.
            // No Linux provider/getResources return or clock HW peer is made.
            auto *parent=OSDynamicCast(IOService,s.records[m.parent].entry);
            if(!parent || !ZornGen7NativeDtEntry26::canPromote(*r.entry))return kIOReturnNotAttached;
            auto *service=OSDynamicCast(IOService,r.entry);
            if(!service) {
                s.rpmh=new IOService;if(!s.rpmh)return kIOReturnNoMemory;
                if(!s.rpmh->init(r.entry,gIODTPlane))return kIOReturnError;
                r.entry=s.rpmh;
            } else s.rpmh=service;
            if(!s.rpmh->attach(parent))return kIOReturnNotAttached;
        }
        auto &n=r.node;n.parent=m.parent<0?nullptr:&s.records[m.parent].node;n.lifetime=this;
        if(!i)r.path[0]='/';
        else {
            char component[256];int length=sizeof(component);
            if(!r.entry->getPathComponent(component,&length,gIODTPlane) || length<=0)return kIOReturnBadArgument;
            const auto *prefix=s.records[m.parent].path;size_t at=0;
            while(at<sizeof(r.path) && prefix[at])++at;
            if(at>=sizeof(r.path))return kIOReturnBadArgument;
            if(at==1 && prefix[0]=='/')at=0;
            if(size_t(length)+2u>sizeof(r.path)-at)return kIOReturnBadArgument;
            for(size_t k=0;k<at;++k)r.path[k]=prefix[k];r.path[at++]='/';
            for(int k=0;k<length;++k)r.path[at++]=component[k];r.path[at]=0;
        }
        if(!equal(r.path,m.path))return kIOReturnBadArgument;
        size_t extent=0;while(r.path[extent])++extent;n.full_name=r.path;n.full_name_extent=extent+1u;
        OSSharedPtr<OSObject> id(r.entry->copyProperty("phandle"),OSNoRetain),cells(r.entry->copyProperty("#clock-cells"),OSNoRetain),
            names(r.entry->copyProperty("clock-names"),OSNoRetain),ranges(r.entry->copyProperty("clock-ranges"),OSNoRetain);
        if(id) {auto *d=OSDynamicCast(OSData,id.get());if(!d || d->getLength()!=4 || !d->getBytesNoCopy())return kIOReturnBadArgument;
            r.identifier=little(static_cast<const uint8_t *>(d->getBytesNoCopy()));if(!r.identifier)return kIOReturnBadArgument;}
        if(cells) {auto *d=OSDynamicCast(OSData,cells.get());if(!d || d->getLength()!=4 || !d->getBytesNoCopy())return kIOReturnBadArgument;
            r.has_cells=true;n.clock_cells=little(static_cast<const uint8_t *>(d->getBytesNoCopy()));if(n.clock_cells>1)return kIOReturnBadArgument;}
        n.ranges_state=ranges?ZornGen7Clock::ClockPropertyState::Present:ZornGen7Clock::ClockPropertyState::Absent;
        if(names) {
            auto *d=OSDynamicCast(OSData,names.get());if(!d || !d->getLength() || !d->getBytesNoCopy())return kIOReturnBadArgument;
            const auto bytes=d->getLength();r.name_bytes=bytes;r.name_storage=IOMallocZero(bytes);if(!r.name_storage)return kIOReturnNoMemory;
            auto *copy=static_cast<char *>(r.name_storage);const auto *from=static_cast<const char *>(d->getBytesNoCopy());
            for(size_t k=0;k<bytes;++k)copy[k]=from[k];size_t at=0;
            while(at<bytes) {
                if(n.name_count>=10)return kIOReturnBadArgument;const size_t start=at;
                while(at<bytes && copy[at])++at;if(at==bytes || at==start)return kIOReturnBadArgument;
                r.names[n.name_count]=copy+start;r.extents[n.name_count++]=at-start+1u;++at;
            }
            n.clock_names=r.names;n.name_extents=r.extents;
        }
    }
    for(size_t i=0;i<19;++i)for(size_t j=0;j<i;++j)if(s.records[i].identifier && s.records[i].identifier==s.records[j].identifier)return kIOReturnBadArgument;
    for(auto &r:s.records) {
        auto &n=r.node;OSSharedPtr<OSObject> property(r.entry->copyProperty("clocks"),OSNoRetain);
        n.clocks_state=property?ZornGen7Clock::ClockPropertyState::Present:ZornGen7Clock::ClockPropertyState::Absent;
        if(!property)continue;
        auto *data=OSDynamicCast(OSData,property.get());if(!data || data->getLength()%4 || (data->getLength() && !data->getBytesNoCopy()))return kIOReturnBadArgument;
        const auto *bytes=static_cast<const uint8_t *>(data->getBytesNoCopy());const size_t count=data->getLength()/4u;size_t at=0;
        while(at<count) {
            if(n.clock_count>=10)return kIOReturnBadArgument;
            const uint32_t identifier=little(bytes+4u*at++);Record *provider=nullptr;
            for(auto &p:s.records)if(p.identifier==identifier && identifier){if(provider)return kIOReturnBadArgument;provider=&p;}
            if(!provider || !provider->has_cells || provider->node.clock_cells>count-at)return kIOReturnBadArgument;
            auto &spec=r.specs[n.clock_count];spec.provider=&provider->node;spec.argument_count=provider->node.clock_cells;
            if(spec.argument_count){r.arguments[n.clock_count]=little(bytes+4u*at++);spec.arguments=&r.arguments[n.clock_count];}
            ++n.clock_count;
        }
        if(n.name_count!=n.clock_count)return kIOReturnBadArgument;n.clocks=r.specs;
    }
    constexpr size_t provider_indices[4]={9,3,4,5};IOService *devices[4]{};
    for(size_t i=0;i<4;++i) {
        const auto index=provider_indices[i];devices[i]=OSDynamicCast(IOService,s.records[index].entry);
        if(!devices[i])return kIOReturnNotReady;
        s.names[i]=OSSharedPtr<const OSSymbol>(devices[i]->copyName(gIOServicePlane),OSNoRetain);if(!s.names[i])return kIOReturnNoMemory;
        s.consumers[i]={ZornGen7Clock::ClockPropertyState::Present,&s.records[index].node,
            s.names[i]->getCStringNoCopy(),size_t(s.names[i]->getLength())+1u,this};
    }
    return clocks.bindNativeClockGraphInputs(*s.platform,*devices[0],*devices[1],*devices[2],s.consumers,s.records[18].node,*this);
}
void ZornGen7ClockNodes26::free()
{
    if(pinned_)return;OSObject::free();
}
