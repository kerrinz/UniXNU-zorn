// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornGen7CommandDbSnapshot26.h"
#include "ZornGen7DarwinBoardOwner.h"
#include <IOKit/IOLib.h>
#include <kern/sched_prim.h>
#include <machine/machine_routines.h>

OSDefineMetaClassAndStructors(ZornGen7CommandDbSnapshot26,OSObject);
namespace {
bool normalContext(){return preemption_enabled() && !ml_at_interrupt_context();}
uint32_t le32(const uint8_t *p){return uint32_t(p[0])|(uint32_t(p[1])<<8u)|(uint32_t(p[2])<<16u)|(uint32_t(p[3])<<24u);}
}
struct ZornGen7CommandDbSnapshot26::Storage {
    IOService *platform=nullptr;
    IOMemoryDescriptor *descriptor=nullptr;
    OSObject *sourceOwner=nullptr;
    uint8_t *bytes=nullptr;
    ZornCommandDbFileEntry *entries=nullptr;
    const uint32_t expectedVersion;
    ZornCommandDbFileSummary summary{};
    ZornGen7Rpmh::ActualXoCommandDbSnapshot snapshot{};
    Result result;
    explicit Storage(uint32_t version):expectedVersion(version){}
    static void *operator new(size_t,void *p) noexcept{return p;}
};
IOReturn ZornGen7CommandDbSnapshot26::create(IOService &platform,IOMemoryDescriptor &descriptor,
    uint32_t expectedVersion,OSObject &sourceOwner,ZornGen7CommandDbSnapshot26 *&output)
{
    if(output || !normalContext())return kIOReturnBadArgument;
    auto *owner=new ZornGen7CommandDbSnapshot26;if(!owner)return kIOReturnNoMemory;
    if(!owner->init()){owner->release();return kIOReturnError;}
    owner->retain();owner->pinned_=true;output=owner;
    platform.retain();descriptor.retain();sourceOwner.retain();
    void *memory=IOMallocZero(sizeof(Storage));if(!memory)return kIOReturnNoMemory;
    owner->storage_=new(memory) Storage(expectedVersion);auto &s=*owner->storage_;
    s.platform=&platform;s.descriptor=&descriptor;s.sourceOwner=&sourceOwner;
    owner->gate_=IOLockAlloc();if(!owner->gate_)return kIOReturnNoMemory;
    const auto length=descriptor.getLength();s.result.lengthReturned=true;s.result.sourceBytes=length;
    // These are the existing decoder's software review budgets, never a
    // selected K80 SMEM aperture, physical geometry or a hardware capacity.
    if(length<ZCDF_HEADER_BYTES || length>ZCDF_MAX_FILE_BYTES || length>SIZE_MAX)
        return kIOReturnBadArgument;
    s.bytes=static_cast<uint8_t *>(IOMallocZero(static_cast<size_t>(length)));
    s.entries=static_cast<ZornCommandDbFileEntry *>(IOMallocZero(ZCDF_MAX_ENTRIES*sizeof(*s.entries)));
    s.result.allocationReturned=true;
    if(!s.bytes || !s.entries)return kIOReturnNoMemory;
    const auto copied=descriptor.readBytes(0,s.bytes,length);
    s.result.bytesRead=copied;s.result.readReturned=true;
    if(copied!=length)return kIOReturnUnderrun;
    s.result.decoderStatus=ZornCommandDbDecodeFile(s.bytes,static_cast<size_t>(length),
        s.entries,ZCDF_MAX_ENTRIES,&s.summary);
    s.result.decoderReturned=true;
    if(s.result.decoderStatus!=ZCDF_OK)return kIOReturnBadArgument;
    // Never derive the expected version from the untrusted header itself.
    if(le32(s.summary.header_raw)!=s.expectedVersion)return kIOReturnBadArgument;
    s.result.versionMatched=true;
    // Exact Linux cmd_db_is_standalone(): bit0 of the final header word.
    // RSC probe returns without constructing a controller in that mode. This
    // native candidate cannot provide an RSC/cache/IRQ backend for it, so do
    // not publish readiness or invent a successful standalone controller.
    s.result.modeObserved=true;
    s.result.standaloneDeclared=(le32(s.summary.header_raw+ZCDF_HEADER_BYTES-4u)&1u)!=0;
    if(s.result.standaloneDeclared)return kIOReturnUnsupported;
    s.snapshot={s.bytes,static_cast<size_t>(length),s.expectedVersion,s.entries,ZCDF_MAX_ENTRIES};
    s.result.ready=true;
    return kIOReturnSuccess;
}
IOReturn ZornGen7CommandDbSnapshot26::bindToClockOwner(ZornGen7DarwinBoardOwner &clocks)
{
    if(!storage_ || !gate_ || !normalContext())return kIOReturnNotReady;
    auto &s=*storage_;IOLockLock(gate_);
    if(!s.result.ready || s.result.bindAttempted){IOLockUnlock(gate_);return kIOReturnNotReady;}
    s.result.bindAttempted=true;IOLockUnlock(gate_);
    const IOReturn raw=clocks.bindActualCommandDbSnapshot(*s.platform,*this,s.snapshot);
    IOLockLock(gate_);s.result.bindStatus=raw;s.result.bindReturned=true;IOLockUnlock(gate_);
    return raw;
}
ZornGen7CommandDbSnapshot26::Result ZornGen7CommandDbSnapshot26::readResult()
{
    if(!storage_ || !gate_ || !normalContext())return {};
    IOLockLock(gate_);const auto result=storage_->result;IOLockUnlock(gate_);return result;
}
void ZornGen7CommandDbSnapshot26::free()
{
    if(pinned_)return;
    if(storage_){IOFree(storage_,sizeof(Storage));storage_=nullptr;}
    OSObject::free();
}
