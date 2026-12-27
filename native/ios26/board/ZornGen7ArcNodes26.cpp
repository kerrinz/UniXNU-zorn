/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7ArcNodes26.h"
#include "ZornGen7NativeDtEntry26.h"
#include "ZornGen7DarwinBoardOwner.h"
#include "ZornGen7CoreSourceMetadata.inc"
#include "ZornGen7ArcNativeInputMetadata26.inc"
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOLib.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSDictionary.h>
#include <libkern/c++/OSSharedPtr.h>

namespace {
bool normalContext()
{return !(__builtin_arm_rsr64("DAIF")&((uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8)));}
bool equal(const char *a,const char *b)
{if(!a||!b)return false;for(size_t i=0;;++i){if(a[i]!=b[i])return false;if(!a[i])return true;}}
using FirmwareNode=ZornGen7Clock::NativeClockFirmwareNode;
struct Node {
    IORegistryEntry *raw=nullptr;IOService *service=nullptr;
    FirmwareNode firmware{};char path[512]{};
    IORegistryEntry *entry() const {return service?service:raw;}
};
bool sameParent(IORegistryEntry &entry,IORegistryEntry &parent,const IORegistryPlane *plane)
{OSSharedPtr<IORegistryEntry> p(entry.copyParentEntry(plane),OSNoRetain);return p.get()==&parent;}
bool exactProperties(IORegistryEntry &node,const ZornGen7ArcNativeInput26::Node &expected)
{
    OSSharedPtr<OSDictionary> properties(node.dictionaryWithProperties(),OSNoRetain);
    if(!properties || properties->getCount()!=expected.count)return false;
    for(unsigned i=0;i<expected.count;++i) {
        const auto &p=expected.properties[i];auto *data=OSDynamicCast(OSData,properties->getObject(p.key));
        if(!data || data->getLength()!=p.count)return false;
        const auto *bytes=static_cast<const unsigned char *>(data->getBytesNoCopy());
        if(p.count && !bytes)return false;
        for(size_t j=0;j<p.count;++j)if(bytes[j]!=p.bytes[j])return false;
    }
    return true;
}
bool project(Node &node,Node *parent)
{
    auto &f=node.firmware;auto &entry=*node.entry();
    // These ARC nodes and ancestors have no clock specifiers. An unexpected
    // clock property is refused rather than replaced by an empty projection.
    const char *const absent[]={"clocks","clock-names","#clock-cells"};
    for(const char *key:absent) {
        OSSharedPtr<OSObject> p(entry.copyProperty(key),OSNoRetain);if(p)return false;
    }
    OSSharedPtr<OSObject> ranges(entry.copyProperty("clock-ranges"),OSNoRetain);
    f.clocks_state=ZornGen7Clock::ClockPropertyState::Absent;
    f.ranges_state=ranges?ZornGen7Clock::ClockPropertyState::Present:ZornGen7Clock::ClockPropertyState::Absent;
    f.parent=parent?&parent->firmware:nullptr;
    if(parent) {
        char component[256];int length=sizeof(component);
        if(!entry.getPathComponent(component,&length,gIODTPlane) || length<=0)return false;
        size_t prefix=0;while(prefix<sizeof(node.path) && parent->path[prefix])++prefix;
        if(prefix>=sizeof(node.path) || size_t(length)+2u>sizeof(node.path)-prefix)return false;
        for(size_t i=0;i<prefix;++i)node.path[i]=parent->path[i];node.path[prefix++]='/';
        for(int i=0;i<length;++i)node.path[prefix++]=component[i];node.path[prefix]=0;
    }
    size_t length=0;while(length<sizeof(node.path) && node.path[length])++length;
    if(length==sizeof(node.path))return false;
    f.full_name=node.path;f.full_name_extent=length+1u;return true;
}
}
struct ZornGen7ArcNodes26::Storage {
    IOService *platform=nullptr,*rsc=nullptr;IORegistryEntry *root=nullptr;OSObject *tree_owner=nullptr;
    IOLock *gate=nullptr;bool attempted=false;Node records[22]{};unsigned count=0;
    const FirmwareNode *nodes[5][4]{};IOService *devices[5][4]{},*groups[5]{};
    ZornGen7Rpmh::OwnedArcStartupResult startup{};
    static void *operator new(size_t,void *p) noexcept {return p;}
};
OSDefineMetaClassAndStructors(ZornGen7ArcNodes26,OSObject)
IOReturn ZornGen7ArcNodes26::create(IOService &platform,IORegistryEntry &root,
    IOService &rsc,OSObject &treeOwner,ZornGen7ArcNodes26 *&out)
{
    if(out || !normalContext() || !sameParent(rsc,platform,gIOServicePlane))return kIOReturnBadArgument;
    auto *owner=new ZornGen7ArcNodes26;if(!owner)return kIOReturnNoMemory;
    if(!owner->init()){owner->release();return kIOReturnNoMemory;}
    owner->retain();owner->pinned_=true;out=owner;
    void *memory=IOMallocZero(sizeof(Storage));if(!memory)return kIOReturnNoMemory;
    owner->storage_=new(memory) Storage;auto &s=*owner->storage_;
    platform.retain();root.retain();rsc.retain();treeOwner.retain();
    s.platform=&platform;s.root=&root;s.rsc=&rsc;s.tree_owner=&treeOwner;s.gate=IOLockAlloc();
    return s.gate?kIOReturnSuccess:kIOReturnNoMemory;
}
IOReturn ZornGen7ArcNodes26::prepareAndInitialize(ZornGen7DarwinBoardOwner &clocks,const uint8_t (&digest)[32])
{
    if(!storage_ || !storage_->gate || !normalContext())return kIOReturnNotReady;
    auto &s=*storage_;IOLockLock(s.gate);
    if(s.attempted){IOLockUnlock(s.gate);return kIOReturnNotReady;}
    s.attempted=true;IOLockUnlock(s.gate);
    for(size_t i=0;i<32;++i)if(digest[i]!=ZornGen7ArcNativeInput26::source_digest[i])return kIOReturnUnsupported;
    if(!clocks.arcNativeInputsAdmitted(*s.platform,digest))return kIOReturnNotReady;
    auto add=[&](const char *path,Node *parent,bool makeService,IOService *required,
                 const ZornGen7ArcNativeInput26::Node *properties)->Node * {
        if(s.count>=22)return nullptr;
        Node &n=s.records[s.count++];
        n.raw=parent?IORegistryEntry::fromPath(path+1,gIODTPlane,nullptr,nullptr,s.root):s.root;
        if(!parent)n.raw->retain();if(!n.raw)return nullptr;
        if(parent && !sameParent(*n.raw,*parent->entry(),gIODTPlane))return nullptr;
        if(properties && !exactProperties(*n.raw,*properties))return nullptr;
        auto *existing=OSDynamicCast(IOService,n.raw);
        if(required) {if(existing!=required)return nullptr;n.service=existing;}
        else if(makeService) {
            // XNU MakeReferenceTable creates plain, unattached IOService DT
            // entries. Reuse precisely that fresh object. An attached, active,
            // published or subclassed service is never relabelled or rebound.
            if(!parent || !parent->service)return nullptr;
            if(existing) {
                if(!ZornGen7NativeDtEntry26::canPromote(*existing))return nullptr;
                n.service=existing;
            } else {
                n.service=new IOService;if(!n.service || !n.service->init(n.raw,gIODTPlane))return nullptr;
            }
            if(!n.service->attach(parent->service))return nullptr;
            if(!sameParent(*n.service,*parent->service,gIOServicePlane))return nullptr;
        }
        if(parent && !sameParent(*n.entry(),*parent->entry(),gIODTPlane))return nullptr;
        n.firmware.lifetime=this;if(!project(n,parent) || !equal(n.path,path))return nullptr;
        return &n;
    };
    Node *root=add("",nullptr,false,nullptr,nullptr);if(!root)return kIOReturnNotReady;
    Node *soc=add("/soc",root,false,nullptr,nullptr);if(!soc)return kIOReturnNotReady;
    Node *rsc=add("/soc/rsc@17a00000",soc,false,s.rsc,nullptr);if(!rsc)return kIOReturnNotReady;
    Node *drv=add("/soc/rsc@17a00000/drv@2",rsc,true,nullptr,nullptr);if(!drv)return kIOReturnNotReady;
    size_t index=0;
    for(size_t g=0;g<5;++g) {
        if(index>=ZornGen7ArcNativeInput26::node_count)return kIOReturnBadArgument;
        const auto &expected=ZornGen7ArcNativeInput26::nodes[index++];
        Node *group=add(expected.path,drv,true,nullptr,&expected);if(!group)return kIOReturnNotReady;
        s.groups[g]=group->service;
        for(size_t v=0;v<ZornGen7CoreSourceMetadata::counts[g];++v) {
            if(index>=ZornGen7ArcNativeInput26::node_count)return kIOReturnBadArgument;
            const auto &leaf=ZornGen7ArcNativeInput26::nodes[index++];
            if(!equal(leaf.path,ZornGen7CoreSourceMetadata::groups[g][v].path))return kIOReturnBadArgument;
            Node *node=add(leaf.path,group,true,nullptr,&leaf);if(!node)return kIOReturnNotReady;
            s.nodes[g][v]=&node->firmware;s.devices[g][v]=node->service;
        }
    }
    if(index!=ZornGen7ArcNativeInput26::node_count || s.count!=22)return kIOReturnBadArgument;
    const IOReturn bound=clocks.bindActualArcNodeOwner(*s.platform,*this,s.groups);
    if(bound!=kIOReturnSuccess)return bound;
    s.startup=clocks.initializeArcRegulatorsFromOwnedSnapshot(digest,s.nodes,s.devices);
    if(!s.startup.source_forward_returned)return kIOReturnNotReady;
    const IOReturn rails=clocks.constructOwnedClockRails(digest);
    if(rails!=kIOReturnSuccess)return rails;
    return clocks.constructOwnedPhysicalClockFields();
}
void ZornGen7ArcNodes26::free()
{
    // This candidate has no uncertain-state teardown or outside release path.
    // Private topology and all partial startup objects stay with the owner.
    if(pinned_)return;
    OSObject::free();
}
