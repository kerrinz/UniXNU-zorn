/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "ZornGen7CommandDbRegion26.h"
#include "ZornGen7CommandDbResources26.h"
#include "ZornGen7CommandDbReadIntent26.h"
#include "ZornGen7CommandDbStatus26.h"
#include "ZornGen7NativeDtEntry26.h"
#include "ZornGen7InactiveOwner26.h"
#include "ZornGen7OwnedRamRange26.h"
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSSharedPtr.h>
#include <kern/sched_prim.h>
#include <machine/machine_routines.h>
#include <string.h>
OSDefineMetaClassAndStructors(ZornGen7CommandDbRegion26,OSObject)
namespace {
bool normal(){return preemption_enabled() && !ml_at_interrupt_context();}
bool compatible(IORegistryEntry &node)
{
    OSSharedPtr<OSObject> p(node.copyProperty("compatible"),OSNoRetain);
    auto *data=OSDynamicCast(OSData,p.get());constexpr char expected[]="qcom,cmd-db";
    return data && data->getLength()==sizeof(expected) && data->getBytesNoCopy() &&
        !memcmp(data->getBytesNoCopy(),expected,sizeof(expected));
}
}
struct ZornGen7CommandDbRegion26::Storage {
    IOService *platform=nullptr,*provider=nullptr;
    IORegistryEntry *root=nullptr,*node=nullptr;
    IOPlatformDevice *nub=nullptr;
    OSObject *authorityOwner=nullptr;
    ZornGen7CommandDbReadAuthority26 authority;
    uint32_t expectedVersion=0; // Used only by the explicit strict route.
    bool resourceRoute=false;
    ZornGen7CommandDbReadIntent26 *readIntent=nullptr;
    bool capturedResources=false;ZornGen7CommandDbResources26 *capturedReader=nullptr;
    ZornCommandDbFileEntry *observationScratch=nullptr;
    ZornCommandDbFileSummary observationSummary{};
    Observation observation;
    IOMemoryDescriptor *descriptor=nullptr;
    IOMemoryMap *map=nullptr;
    IOBufferMemoryDescriptor *buffer=nullptr;
    IOLock *gate=nullptr;
    Result result;
    static void *operator new(size_t,void *p) noexcept{return p;}
};
IOReturn ZornGen7CommandDbRegion26::create(IOService &platform,IORegistryEntry &root,OSObject &owner,
    const ZornGen7CommandDbReadAuthority26 &authority,uint32_t expectedVersion,
    ZornGen7CommandDbRegion26 *&output)
{return createImpl(platform,root,owner,authority,expectedVersion,false,output);}
IOReturn ZornGen7CommandDbRegion26::createForResources(IOService &platform,IORegistryEntry &root,OSObject &owner,
    const ZornGen7CommandDbReadAuthority26 &authority,ZornGen7CommandDbRegion26 *&output)
{return createImpl(platform,root,owner,authority,0,true,output);}
IOReturn ZornGen7CommandDbRegion26::createForObservation(IOService &platform,IORegistryEntry &root,
    OSObject &owner,ZornGen7CommandDbReadIntent26 &intent,ZornGen7CommandDbRegion26 *&out)
{
    if(!ml_get_interrupts_enabled() || intent.isCapturedResourceIntent())return kIOReturnBadArgument;
    return createImpl(platform,root,owner,{},0,true,out,&intent);
}
IOReturn ZornGen7CommandDbRegion26::createForCapturedResources(IOService &platform,IORegistryEntry &root,
    OSObject &owner,ZornGen7CommandDbReadIntent26 &intent,ZornGen7CommandDbRegion26 *&out)
{
    if(!ml_get_interrupts_enabled() || !intent.isCapturedResourceIntent())return kIOReturnBadArgument;
    return createImpl(platform,root,owner,{},0,true,out,&intent,true);
}
IOReturn ZornGen7CommandDbRegion26::createImpl(IOService &platform,IORegistryEntry &root,OSObject &owner,
    const ZornGen7CommandDbReadAuthority26 &authority,uint32_t expectedVersion,bool resourceRoute,
    ZornGen7CommandDbRegion26 *&output,ZornGen7CommandDbReadIntent26 *intent,bool capturedResources)
{
    if(output || !normal() || (capturedResources && (!intent || !intent->isCapturedResourceIntent())) ||
        (!intent && !authority.authorizeStableWritebackRead) ||
        !OSDynamicCast(IODTPlatformExpert,&platform))return kIOReturnBadArgument;
    auto *object=new ZornGen7CommandDbRegion26;if(!object)return kIOReturnNoMemory;
    if(!object->init()){object->release();return kIOReturnError;}
    object->retain();object->pinned_=true;output=object;
    platform.retain();root.retain();owner.retain();
    void *memory=IOMallocZero(sizeof(Storage));if(!memory)return kIOReturnNoMemory;
    object->storage_=new(memory) Storage;auto &s=*object->storage_;
    s.platform=&platform;s.root=&root;s.authorityOwner=&owner;s.authority=authority;
    s.expectedVersion=expectedVersion;s.resourceRoute=resourceRoute;s.capturedResources=capturedResources;
    if(intent){intent->retain();s.readIntent=intent;}
    s.gate=IOLockAlloc();
    return s.gate?kIOReturnSuccess:kIOReturnNoMemory;
}
IOReturn ZornGen7CommandDbRegion26::captureBufferOnce(ZornGen7InactiveOwner26 &parent)
{
    if(!storage_ || !storage_->gate || !normal())return kIOReturnNotReady;
    auto &s=*storage_;IOLockLock(s.gate);
    if(s.result.attempted){IOLockUnlock(s.gate);return kIOReturnNotReady;}
    s.result.attempted=true;IOLockUnlock(s.gate);
    if(!parent.commandDbPlatformAdmitted(*s.platform))return kIOReturnNotReady;
    s.node=IORegistryEntry::fromPath("command-db",gIODTPlane,nullptr,nullptr,s.root);
    s.result.nodeFound=s.node!=nullptr;
    if(!s.node || !compatible(*s.node))return kIOReturnNotFound;
    s.provider=OSDynamicCast(IOService,s.node);
    if(ZornGen7NativeDtEntry26::canPromote(*s.node))s.provider=nullptr;
    s.result.providerReused=s.provider!=nullptr;
    if(s.provider) {
        OSSharedPtr<IORegistryEntry> providerParent(s.provider->copyParentEntry(gIOServicePlane),OSNoRetain);
        if(!providerParent || (OSDynamicCast(IOPlatformDevice,s.provider) && providerParent.get()!=s.platform))
            return kIOReturnNotAttached;
    }
    if(!s.provider) {
        if(!ZornGen7NativeDtEntry26::canPromote(*s.node))return kIOReturnNotAttached;
        s.nub=new IOPlatformDevice;if(!s.nub)return kIOReturnNoMemory;
        if(!s.nub->init(s.node,gIODTPlane))return kIOReturnError;
        if(!s.nub->attach(s.platform))return kIOReturnNotAttached;
        s.provider=s.nub;
    }
    s.provider->retain();s.result.resourcesReturn=s.provider->getResources();s.result.resourcesReturned=true;
    if(s.result.resourcesReturn!=kIOReturnSuccess)return s.result.resourcesReturn;
    if(s.provider->getDeviceMemoryCount()!=1)return kIOReturnBadArgument;
    auto *descriptor=s.provider->getDeviceMemoryWithIndex(0);
    if(!descriptor)return kIOReturnNotFound;
    descriptor->retain();s.descriptor=descriptor;s.result.descriptorFound=true;
    IOByteCount contiguous=0;const auto bytes=descriptor->getLength();
    const auto physical=descriptor->getPhysicalSegment(0,&contiguous,kIOMemoryMapperNone);
    s.result.declaredPhysical=physical;s.result.declaredBytes=bytes;
    // Exact cached K80 FDT plus MiCode pineapple.dtsi declaration. This is
    // resource identity/extent admission only, never access or snapshot proof.
    if(physical!=0x81c60000ULL || bytes!=0x20000ULL || contiguous<bytes)return kIOReturnBadArgument;
    // Use the real initialized XNU globals, not a promised loader address,
    // a source FDT memory range, or caller-supplied ownership scalars. The
    // actual loader gives XNU only its allocated contiguous window; ARM VM's
    // managed/free physical ranges are bounded by these kernel globals.
    const uint64_t ownedBase=gPhysBase,ownedBytes=gPhysSize;
    s.result.actualOwnedVmBase=ownedBase;s.result.actualOwnedVmBytes=ownedBytes;
    const auto relation=ZornGen7OwnedRam26::assess(physical,static_cast<uint64_t>(bytes),ownedBase,ownedBytes);
    if(relation==ZornGen7OwnedRam26::Assessment::Unavailable)return kIOReturnNotReady;
    s.result.ownedVmBoundsObserved=true;
    if(relation!=ZornGen7OwnedRam26::Assessment::OutsideOwned)return kIOReturnNotPermitted;
    s.result.outsideOwnedVm=true;
    // Disjointness proves this allocator exclusion only. The original strict
    // route still requires its independent stable/WB grant. Captured CPU-data
    // routes retain their explicit provenance and never assert that grant.
    if(s.readIntent){
        // Separate explicit CPU-read purpose. Intent is not a stable firmware
        // grant:never set authorityReturned/authorityReturn from this result.
        s.result.readIntentReturn=s.readIntent->claimOneCpuRead(*s.provider,*descriptor,physical,static_cast<size_t>(bytes));
        s.result.readIntentReturned=true;
        if(s.result.readIntentReturn!=kIOReturnSuccess)return s.result.readIntentReturn;
    } else {
    const int grant=s.authority.authorizeStableWritebackRead(s.authority.cookie,
        *s.provider,*descriptor,physical,static_cast<size_t>(bytes));
    s.result.authorityReturn=grant;s.result.authorityReturned=true;
    if(grant)return kIOReturnNotPermitted;
    }
    // Exact source memremap(...,MEMREMAP_WB) semantics with CPU write access
    // removed. This is ordinary reserved DRAM, not an uncached MMIO guess.
    s.map=descriptor->createMappingInTask(kernel_task,0,
        kIOMapAnywhere|kIOMapReadOnly|kIOMapCopybackCache,0,bytes);
    s.result.mappingReturned=true;if(!s.map)return kIOReturnNoMemory;
    const auto options=s.map->getMapOptions();
    if(!(options&kIOMapReadOnly) || (options&kIOMapCacheMask)!=kIOMapCopybackCache)return kIOReturnNotReady;
    const auto va=s.map->getVirtualAddress();
    if(!va || bytes-1>UINTPTR_MAX-va || s.map->getLength()!=bytes ||
        s.map->getPhysicalAddress()!=physical)return kIOReturnNotReady;
    s.result.mappingAccepted=true;
    // Private real wired kernel buffer. No user mapping, physical address
    // export, GPU backing or device/queue ownership is created by this copy.
    s.buffer=IOBufferMemoryDescriptor::withOptions(kIODirectionOut,static_cast<size_t>(bytes));
    s.result.bufferReturned=true;if(!s.buffer)return kIOReturnNoMemory;
    auto *destination=static_cast<uint8_t *>(s.buffer->getBytesNoCopy());
    if(!destination || s.buffer->getLength()!=bytes)return kIOReturnNotReady;
    const auto *source=reinterpret_cast<const volatile uint8_t *>(va);
    for(size_t i=0;i<static_cast<size_t>(bytes);++i)destination[i]=source[i];
    s.result.copiedBytes=static_cast<size_t>(bytes);s.result.copyReturned=true;
    return kIOReturnSuccess;
}
IOReturn ZornGen7CommandDbRegion26::captureObservation(ZornGen7InactiveOwner26 &parent,Observation &out)
{
    if(!storage_ || !storage_->readIntent || storage_->capturedResources || !normal() || !ml_get_interrupts_enabled())return kIOReturnBadArgument;
    const auto raw=captureBufferOnce(parent);if(raw!=kIOReturnSuccess)return raw;
    auto &s=*storage_;
    s.observationScratch=static_cast<ZornCommandDbFileEntry *>(IOMallocZero(ZCDF_MAX_ENTRIES*sizeof(ZornCommandDbFileEntry)));
    if(!s.observationScratch)return kIOReturnNoMemory;
    const auto *bytes=static_cast<const uint8_t *>(s.buffer->getBytesNoCopy());
    if(!bytes || s.buffer->getLength()!=s.result.copiedBytes)return kIOReturnNotReady;
    s.observation.copiedBytes=s.result.copiedBytes;
    s.observation.status=ZornCommandDbDecodeFile(bytes,s.observation.copiedBytes,
        s.observationScratch,ZCDF_MAX_ENTRIES,&s.observationSummary);
    s.observation.decoderReturned=true;
    if(s.observation.status==ZCDF_OK){
        const auto *h=s.observationSummary.header_raw;
        s.observation.observedVersion=uint32_t(h[0])|(uint32_t(h[1])<<8)|(uint32_t(h[2])<<16)|(uint32_t(h[3])<<24);
        s.observation.headerObserved=true;s.observation.entryCount=s.observationSummary.entry_count;
    }
    out=s.observation;
    return s.observation.status==ZCDF_OK?kIOReturnSuccess:kIOReturnBadArgument;
}
IOReturn ZornGen7CommandDbRegion26::captureAndBindPrivateResources(ZornGen7InactiveOwner26 &parent,
    ZornGen7CommandDbCapturedStatus26 &out)
{
    if(!storage_ || !storage_->capturedResources || !storage_->readIntent ||
       !storage_->readIntent->isCapturedResourceIntent() || !normal() || !ml_get_interrupts_enabled())return kIOReturnBadArgument;
    auto &s=*storage_;const auto copied=captureBufferOnce(parent);
    auto &a=out.source;a.readIntentReturned=s.result.readIntentReturned;a.readIntentRaw=s.result.readIntentReturn;
    a.mappingReturned=s.result.mappingReturned;a.mappingAccepted=s.result.mappingAccepted;a.copyReturned=s.result.copyReturned;
    if(copied!=kIOReturnSuccess){a.captureReturned=true;a.captureRaw=copied;return copied;}
    out.readerRaw=ZornGen7CommandDbResources26::createFromPrivateCapture(*s.platform,*s.buffer,*this,s.capturedReader);
    out.readerReturned=true;a.captureReturned=true;a.captureRaw=out.readerRaw;
    if(s.capturedReader){
        const auto actual=s.capturedReader->readResult();
        a.decoderReturned=actual.decoderReturned;a.decoderRaw=static_cast<uint32_t>(actual.decoderStatus);
        a.headerObserved=actual.headerObserved;a.observedVersion=actual.observedGlobalVersion;
        a.copiedBytes=actual.bytesRead;a.entryCount=actual.entryCount;
        out.privateCaptureOrigin=actual.privateCaptureOrigin;out.dataReady=actual.dataReady;
        out.standaloneDeclared=actual.standaloneDeclared;
    }
    if(out.readerRaw!=kIOReturnSuccess || !s.capturedReader)return out.readerRaw;
    // CPU metadata dependency only. This original binder retains the real
    // reader;it neither sends votes nor supplies hardware access authority.
    out.bindingRaw=parent.bindCommandDbResources(*s.capturedReader);out.bindingReturned=true;return out.bindingRaw;
}
IOReturn ZornGen7CommandDbRegion26::prepareAndBindResources(ZornGen7InactiveOwner26 &parent)
{
    ZornGen7CommandDbResources26 *reader=nullptr;
    const auto copied=prepareResourceReader(parent,reader);if(copied!=kIOReturnSuccess)return copied;
    return parent.bindCommandDbResources(*reader);
}
IOReturn ZornGen7CommandDbRegion26::prepareAndBind(ZornGen7InactiveOwner26 &parent)
{
    if(!storage_ || storage_->resourceRoute)return kIOReturnBadArgument;
    const auto capture=captureBufferOnce(parent);if(capture)return capture;
    auto &s=*storage_;
    // Header, row entries, auxiliary bytes, expected version and all output
    // gates remain the existing decoder's responsibility. Full bytes only.
    s.result.snapshotReturn=parent.prepareCommandDbSnapshot(*s.buffer,s.expectedVersion,*this);
    s.result.snapshotReturned=true;return s.result.snapshotReturn;
}
IOReturn ZornGen7CommandDbRegion26::prepareResourceReader(ZornGen7InactiveOwner26 &parent,
    ZornGen7CommandDbResources26 *&output)
{
    if(output || !storage_ || !storage_->resourceRoute || storage_->readIntent)return kIOReturnBadArgument;
    const auto capture=captureBufferOnce(parent);if(capture)return capture;
    // Same real provider,VM exclusion,independent read/alias grant and WB
    // mapping above. No global version is guessed or strict snapshot forged.
    return ZornGen7CommandDbResources26::create(*storage_->platform,*storage_->buffer,*this,output);
}
ZornGen7CommandDbRegion26::Result ZornGen7CommandDbRegion26::readResult()
{return storage_?storage_->result:Result{};} // Same serialized startup caller only.
void ZornGen7CommandDbRegion26::free(){if(pinned_)return;OSObject::free();}
