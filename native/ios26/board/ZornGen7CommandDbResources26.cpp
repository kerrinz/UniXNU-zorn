// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornGen7CommandDbResources26.h"
#include "ZornGen7DarwinBoardOwner.h"
#include "ZornGen7HostTables26.h"
#include "ZornGen7IccInputs26.h"
#include <IOKit/IOLib.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <kern/sched_prim.h>
#include <machine/machine_routines.h>
#include <string.h>
OSDefineMetaClassAndStructors(ZornGen7CommandDbResources26,OSObject);
namespace {
bool normal(){return preemption_enabled() && !ml_at_interrupt_context() && ml_get_interrupts_enabled();}
uint16_t le16(const uint8_t *p){return static_cast<uint16_t>(uint32_t(p[0])|(uint32_t(p[1])<<8));}
uint32_t le32(const uint8_t *p){return uint32_t(le16(p))|uint32_t(le16(p+2))<<16;}
bool span(const void *p,size_t n){return p && n && n-1<=UINTPTR_MAX-reinterpret_cast<uintptr_t>(p);}
bool overlap(const void *p,size_t n,const void *q,size_t m){
    if(!n || !m)return false;
    const auto a=reinterpret_cast<uintptr_t>(p),b=reinterpret_cast<uintptr_t>(q);
    return a<=b ? b-a<n : a-b<m;
}
}
struct ZornGen7CommandDbResources26::Storage {
    IOService *platform=nullptr;IOMemoryDescriptor *descriptor=nullptr;OSObject *sourceOwner=nullptr;
    uint8_t *bytes=nullptr;ZornCommandDbFileEntry *entries=nullptr;
    ZornCommandDbFileSummary summary{};Result result;
    static void *operator new(size_t,void *p)noexcept{return p;}
};
IOReturn ZornGen7CommandDbResources26::create(IOService &platform,IOMemoryDescriptor &descriptor,
    OSObject &sourceOwner,ZornGen7CommandDbResources26 *&out)
{return createImpl(platform,descriptor,sourceOwner,out,false);}
IOReturn ZornGen7CommandDbResources26::createFromPrivateCapture(IOService &platform,IOBufferMemoryDescriptor &descriptor,
    OSObject &sourceOwner,ZornGen7CommandDbResources26 *&out)
{return createImpl(platform,descriptor,sourceOwner,out,true);}
IOReturn ZornGen7CommandDbResources26::createImpl(IOService &platform,IOMemoryDescriptor &descriptor,
    OSObject &sourceOwner,ZornGen7CommandDbResources26 *&out,bool captured)
{
    if(out || !normal())return kIOReturnBadArgument;
    auto *object=new ZornGen7CommandDbResources26;if(!object)return kIOReturnNoMemory;
    if(!object->init()){object->release();return kIOReturnNoMemory;}
    object->retain();object->pinned_=true;out=object;
    auto finish=[&](IOReturn raw){
        // Failed partial construction stays retained. Successful storage is
        // CPU-only and copied out;its normal final reference may free it.
        __atomic_store_n(&object->constructionReturned_,1u,__ATOMIC_RELEASE);
        if(raw==kIOReturnSuccess){object->pinned_=false;object->release();}
        return raw;
    };
    platform.retain();descriptor.retain();sourceOwner.retain();
    void *memory=IOMallocZero(sizeof(Storage));if(!memory)return finish(kIOReturnNoMemory);
    object->storage_=new(memory)Storage;auto &s=*object->storage_;
    s.platform=&platform;s.descriptor=&descriptor;s.sourceOwner=&sourceOwner;s.result.privateCaptureOrigin=captured;
    object->gate_=IOLockAlloc();if(!object->gate_)return finish(kIOReturnNoMemory);
    const auto length=descriptor.getLength();s.result.lengthReturned=true;s.result.sourceBytes=length;
    if(length<ZCDF_HEADER_BYTES || length>ZCDF_MAX_FILE_BYTES || length>SIZE_MAX)return finish(kIOReturnBadArgument);
    s.bytes=static_cast<uint8_t *>(IOMallocZero(size_t(length)));
    s.entries=static_cast<ZornCommandDbFileEntry *>(IOMallocZero(ZCDF_MAX_ENTRIES*sizeof(*s.entries)));
    if(!s.bytes || !s.entries)return finish(kIOReturnNoMemory);
    const auto copied=descriptor.readBytes(0,s.bytes,length);s.result.readReturned=true;s.result.bytesRead=copied;
    if(copied!=length)return finish(kIOReturnUnderrun);
    s.result.decoderStatus=ZornCommandDbDecodeFile(s.bytes,size_t(length),s.entries,ZCDF_MAX_ENTRIES,&s.summary);
    s.result.decoderReturned=true;if(s.result.decoderStatus!=ZCDF_OK)return finish(kIOReturnBadArgument);
    s.result.headerObserved=true;s.result.observedGlobalVersion=le32(s.summary.header_raw);s.result.entryCount=s.summary.entry_count;
    s.result.standaloneDeclared=(le32(s.summary.header_raw+ZCDF_HEADER_BYTES-4)&1u)!=0;
    // Observed metadata only. No independent-version match is asserted.
    s.result.dataReady=true;return finish(kIOReturnSuccess);
}
IOReturn ZornGen7CommandDbResources26::copyAddress(const uint8_t (&id)[8],Resource &out)
{return copy(id,out,nullptr,0,false);}
IOReturn ZornGen7CommandDbResources26::copyResource(const uint8_t (&id)[8],Resource &out,void *aux,size_t capacity)
{return copy(id,out,aux,capacity,true);}
IOReturn ZornGen7CommandDbResources26::copy(const uint8_t (&id)[8],Resource &out,void *aux,size_t capacity,bool withAux,size_t prefixLimit)
{
    if(!normal() || !__atomic_load_n(&constructionReturned_,__ATOMIC_ACQUIRE) || !storage_ || !gate_)return kIOReturnNotReady;
    auto &s=*storage_;IOLockLock(gate_);auto done=[&](IOReturn raw){IOLockUnlock(gate_);return raw;};
    if(!s.result.dataReady)return done(kIOReturnNotReady);
    const ZornCommandDbFileEntry *entry=nullptr;
    uint32_t matches=0;
    for(size_t i=0;i<s.summary.entry_count;++i)if(!memcmp(id,s.entries[i].raw,8)){
        if(!entry)entry=&s.entries[i];++matches;
    }
    if(!entry)return done(kIOReturnNotFound);
    Resource built;built.matchingEntries=matches;memcpy(built.id,entry->raw,8);built.address=le32(entry->raw+16);
    if(!withAux && !built.address)return done(kIOReturnNotFound);
    if(entry->row_index>=s.summary.searched_rows || entry->row_index>=8)return done(kIOReturnBadArgument);
    const auto *row=s.summary.header_raw+8+16*entry->row_index;
    built.directorySlaveId=le16(row);built.slaveVersion=le16(row+8);
    built.addressSlaveId=(built.address>>16)&7u;built.auxBytes=le16(entry->raw+20);
    if(entry->aux_bytes!=built.auxBytes || entry->aux_file_offset>s.result.sourceBytes ||
       built.auxBytes>s.result.sourceBytes-entry->aux_file_offset)return done(kIOReturnBadArgument);
    const size_t bytes=withAux?(built.auxBytes<prefixLimit?built.auxBytes:prefixLimit):0;
    if(withAux && bytes>capacity)return done(kIOReturnNoSpace);
    if(bytes && !span(aux,bytes))return done(kIOReturnBadArgument);
    const auto aliases=[&](const void *at,size_t n){return overlap(at,n,this,sizeof(*this)) ||
        overlap(at,n,&s,sizeof(s)) || overlap(at,n,s.bytes,size_t(s.result.sourceBytes)) ||
        overlap(at,n,s.entries,ZCDF_MAX_ENTRIES*sizeof(*s.entries));};
    if(aliases(&out,sizeof(out)) || (bytes && (aliases(aux,bytes) || overlap(aux,bytes,&out,sizeof(out)))))
        return done(kIOReturnBadArgument);
    // All failure conditions precede publication;returned bytes are copied
    // from this owner's real immutable storage,never a constructed resource.
    if(bytes)memcpy(aux,s.bytes+entry->aux_file_offset,bytes);
    out=built;return done(kIOReturnSuccess);
}
ZornGen7Rpmh::CommandDbReadStatus ZornGen7CommandDbResources26::copyActualStandalone(bool &out)
{
    using R=ZornGen7Rpmh::CommandDbReadStatus;
    if(overlap(&out,sizeof(out),this,sizeof(*this)))return R::Rejected;
    const auto actual=readResult();if(!actual.dataReady)return R::Unavailable;
    out=actual.standaloneDeclared;return R::Available;
}
IOReturn ZornGen7CommandDbResources26::prepareIccVoter(ZornGen7IccInputs26 &inputs,
    ZornGen7RscRuntime26 &rsc,ZornGen7Rpmh::NativeCommandCache &cache,ZornGen7Rpmh::NativeReservation &reservation)
{
    if(!readResult().dataReady)return kIOReturnNotReady;
    return inputs.bindVoterFromResources(rsc,cache,reservation,*this,*this);
}
ZornGen7Rpmh::CommandDbReadStatus ZornGen7CommandDbResources26::copyActualAddress(
    const uint8_t (&id)[8],ZornGen7Rpmh::CommandDbResource &out)
{
    using R=ZornGen7Rpmh::CommandDbReadStatus;
    if(overlap(&out,sizeof(out),this,sizeof(*this)))return R::Rejected;
    Resource actual;const auto raw=copyAddress(id,actual);
    if(raw==kIOReturnNotFound)return R::Missing;
    if(raw==kIOReturnNotReady)return R::Unavailable;
    if(raw!=kIOReturnSuccess)return R::Rejected;
    out.address=actual.address;out.auxBytes=actual.auxBytes;out.matchingEntries=actual.matchingEntries;return R::Available;
}
ZornGen7Rpmh::CommandDbReadStatus ZornGen7CommandDbResources26::copyActualAuxPrefix(
    const uint8_t (&id)[8],ZornGen7Rpmh::CommandDbResource &out,void *aux,size_t capacity,size_t consumed)
{
    using R=ZornGen7Rpmh::CommandDbReadStatus;
    if(overlap(&out,sizeof(out),this,sizeof(*this)) || (capacity && overlap(&out,sizeof(out),aux,capacity)))return R::Rejected;
    Resource actual;const auto raw=copy(id,actual,aux,capacity,true,consumed);
    if(raw==kIOReturnNotFound)return R::Missing;
    if(raw==kIOReturnNoSpace)return R::Capacity;
    if(raw==kIOReturnNotReady)return R::Unavailable;
    if(raw!=kIOReturnSuccess)return R::Rejected;
    out.address=actual.address;out.auxBytes=actual.auxBytes;out.matchingEntries=actual.matchingEntries;return R::Available;
}
IOReturn ZornGen7CommandDbResources26::prepareHostTables(IORecursiveLock &gate,
    ZornGen7DarwinBoardOwner &board,const ZornGen7HostTableSelection26 &selection,ZornGen7HostTables26 *&out)
{
    const auto *gates=board.borrowCpuGates();
    if(!gates || gates->startup!=&gate || !readResult().dataReady)return kIOReturnNotReady;
    return ZornGen7HostTables26::createAndPrepareResources(gate,board,*this,*this,selection,out);
}
ZornGen7Rpmh::CommandDbReadStatus ZornGen7CommandDbResources26::copyActualResource(
    const uint8_t (&id)[8],ZornGen7Rpmh::CommandDbResource &out,void *aux,size_t capacity)
{
    using R=ZornGen7Rpmh::CommandDbReadStatus;
    // Preserve the same output non-alias contract before the underlying copy.
    if(overlap(&out,sizeof(out),this,sizeof(*this)) || (capacity && overlap(&out,sizeof(out),aux,capacity)))return R::Rejected;
    Resource actual;const auto raw=copyResource(id,actual,aux,capacity);
    if(raw==kIOReturnNotFound)return R::Missing;
    if(raw==kIOReturnNoSpace)return R::Capacity;
    if(raw==kIOReturnNotReady)return R::Unavailable;
    if(raw!=kIOReturnSuccess)return R::Rejected;
    out.address=actual.address;out.auxBytes=actual.auxBytes;out.matchingEntries=actual.matchingEntries;return R::Available;
}
ZornGen7Rpmh::OwnedArcSourcesResult ZornGen7CommandDbResources26::constructArcSources(
    ZornGen7DarwinBoardOwner &board,const uint8_t (&digest)[32])
{
    if(!readResult().dataReady)return {};
    return board.constructArcSourcesFromResourceReader(digest,*this,*this);
}
IOReturn ZornGen7CommandDbResources26::bindToClockOwner(ZornGen7DarwinBoardOwner &board)
{
    if(!readResult().dataReady)return kIOReturnNotReady;
    return board.bindActualCommandDbResources(*storage_->platform,*this);
}
ZornGen7CommandDbResources26::Result ZornGen7CommandDbResources26::readResult()
{
    if(!normal() || !__atomic_load_n(&constructionReturned_,__ATOMIC_ACQUIRE) || !storage_ || !gate_)return {};
    IOLockLock(gate_);const auto actual=storage_->result;IOLockUnlock(gate_);return actual;
}
void ZornGen7CommandDbResources26::free()
{
    if(pinned_)return;
    if(storage_){auto &s=*storage_;
        if(s.bytes)IOFree(s.bytes,size_t(s.result.sourceBytes));
        if(s.entries)IOFree(s.entries,ZCDF_MAX_ENTRIES*sizeof(*s.entries));
        if(s.descriptor)s.descriptor->release();
        if(s.sourceOwner)s.sourceOwner->release();
        if(s.platform)s.platform->release();
        IOFree(storage_,sizeof(Storage));storage_=nullptr;
    }
    if(gate_){IOLockFree(gate_);gate_=nullptr;}
    OSObject::free();
}
