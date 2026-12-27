/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7HwschedBuffers26.h"
#include "ZornGen7GmuIrq26.h"
#include "vendor/Ace5Gmu/giulia_gpu_memory.h"
#include <IOKit/IOLib.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <libkern/OSByteOrder.h>
#include <libkern/OSAtomic.h>
#include <kern/sched_prim.h>
#include <machine/machine_routines.h>
OSDefineMetaClassAndStructors(ZornGen7HwschedBuffers26,OSObject)
namespace {
bool normal(){return preemption_enabled() && !ml_at_interrupt_context();}
struct VmaState {uint32_t actual_start,actual_bytes,actual_next_va;};
struct GmuVaInterval {uint32_t actual_start,actual_bytes;};
struct GmuDynamicReservations {
    struct Position {uint32_t start;size_t insert_at;};
    GmuVaInterval *actual_intervals;size_t actual_count,actual_capacity;
    bool valid(const VmaState &) const;
    Position firstHole(const VmaState &,uint32_t,uint32_t) const;
    size_t fixedInsertion(uint32_t,uint32_t) const;
    void insert(Position,uint32_t);
};
#include "ZornGen7BootBufferReservations26.inc"
// Exact actual Gen7.9.1 registered warmboot feature/LSR absence determines
// source cold allocations. This creates no warm resume or selected speed bin.
constexpr uint32_t requests[7]={65536,4096,4096,4096,16384,24000,70488};
constexpr bool cache_vma[7]={false,true,true,false,false,false,false};
constexpr size_t HFI=6,VRB=3,TRACE=4;
uint32_t logicalBytes(size_t i){return (requests[i]+4095u)&~4095u;}
// _map_gmu_static updates next_va on each actual newly mapped prealloc in
// firmware order. Do not guess max(end) from sorted/coalesced reservations.
bool actualCacheCursor(const gg_fw_block *blocks,size_t count,uint32_t &next)
{
    if(!blocks || !count || count>GG_FW_MAX_BLOCKS)return false;
    struct Seen {uint32_t start,bytes;};Seen seen[GG_FW_MAX_BLOCKS]{};size_t used=0;next=0x4000;
    for(size_t i=0;i<count;++i) {
        const auto &b=blocks[i];
        if(b.size || b.region!=GG_ICACHE || (b.type!=GG_PREALLOC && b.type!=GG_PREALLOC_PERSIST))continue;
        if(!b.value || (b.address&4095u) || b.value>UINT32_MAX-4095u)return false;
        const uint32_t bytes=(b.value+4095u)&~4095u;
        if(b.address<0x4000 || uint64_t(b.address)+bytes>0x1000000)return false;
        bool existing=false;
        for(size_t j=0;j<used;++j)if(b.address>=seen[j].start && b.value<=seen[j].bytes && b.address-seen[j].start<=seen[j].bytes-b.value)existing=true;
        if(existing)continue;
        for(size_t j=0;j<used;++j)if(b.address<uint64_t(seen[j].start)+seen[j].bytes && seen[j].start<uint64_t(b.address)+bytes)return false;
        seen[used++]={b.address,bytes};next=b.address+bytes;
    }
    return next>=0x4000 && next<=0x1000000;
}
}
struct ZornGen7HwschedBuffers26::Storage {
    IORecursiveLock &gate;const unsigned backingBits;
    VmaState kernel{0x60000000,0x20000000,0x60000000};
    GmuVaInterval intervals[GG_FW_MAX_BLOCKS+7]{};
    GmuDynamicReservations ledger{intervals,0,GG_FW_MAX_BLOCKS+7};
    uint32_t cacheNext=0;NativeAdrenoMemory buffers[7];uint32_t vas[7]{};
    bool allocated[7]{},wc[7]{},held[7]{},published[7]{};
    IOReturn nativeRaw[7]{kIOReturnNotReady,kIOReturnNotReady,kIOReturnNotReady,kIOReturnNotReady,kIOReturnNotReady,kIOReturnNotReady,kIOReturnNotReady};
    ZornGen7Hwsched26::Queues *queues=nullptr;ZornGen7Hwsched26::Receive *receive=nullptr;
    ZornGen7Hwsched26::QueueResult queueInit{},queueReset{};
    OSObject *quiescenceOwner=nullptr;int (*quiescence)(OSObject &,OSObject &)=nullptr;
    bool resetAttempted=false,quiescenceReturned=false;int quiescenceRaw=0;
    bool ready=false,stopped=false,configAttempted=false,configured=false;
    uint32_t retainedLogWptr=0;ZornGen7RegisterConfig::CheckedResult config{};
    Storage(IORecursiveLock &g,unsigned bits):gate(g),backingBits(bits){}
    static void *operator new(size_t,void *p)noexcept{return p;}
};
IOReturn ZornGen7HwschedBuffers26::createAndPrepare(IORecursiveLock &gate,OSObject &domain,unsigned bits,
    const gg_reservation *firmware,size_t count,const gg_fw_block *blocks,size_t blockCount,ZornGen7HwschedBuffers26 *&out)
{
    using namespace ZornGen7Hwsched26;
    if(out || !normal() || !IORecursiveLockHaveLock(&gate) || !firmware || count!=5 ||
       !blocks || !blockCount || blockCount>GG_FW_MAX_BLOCKS)return kIOReturnBadArgument;
    auto *owner=new ZornGen7HwschedBuffers26;if(!owner)return kIOReturnNoMemory;
    if(!owner->init()){owner->release();return kIOReturnNoMemory;}
    owner->retain();owner->pinned_=true;out=owner;domain.retain();
    void *memory=IOMallocZero(sizeof(Storage));if(!memory)return kIOReturnNoMemory;
    owner->storage_=new(memory)Storage(gate,bits);auto &s=*owner->storage_;
    auto refuse=[&](IOReturn raw){s.stopped=true;return raw;};
    if(!actualCacheCursor(blocks,blockCount,s.cacheNext))return refuse(kIOReturnBadArgument);
    for(size_t i=0;i<count;++i) {
        const auto &r=firmware[i];
        if(r.region!=GG_KERNEL && r.region!=GG_ICACHE)continue;
        const uint64_t end=uint64_t(r.iova)+r.bytes;
        if(!r.bytes || ((r.iova|r.bytes)&4095u))return refuse(kIOReturnBadArgument);
        if(r.region==GG_ICACHE) {
            // If the actual source cursor would overlap any retained firmware
            // backing,the candidate refuses;never silently choose another VA.
            if(r.iova<0x4000 || end>s.cacheNext)return refuse(kIOReturnBadArgument);
            continue;
        }
        if(r.iova<s.kernel.actual_start || end>uint64_t(s.kernel.actual_start)+s.kernel.actual_bytes)return refuse(kIOReturnBadArgument);
        const size_t at=s.ledger.fixedInsertion(r.iova,r.bytes);
        if(at==SIZE_MAX || s.ledger.actual_count==s.ledger.actual_capacity)return refuse(kIOReturnBadArgument);
        s.ledger.insert({r.iova,at},r.bytes);
    }
    if(!s.ledger.valid(s.kernel))return refuse(kIOReturnBadArgument);
    for(size_t i=0;i<7;++i) {
        const uint32_t bytes=logicalBytes(i);const size_t budget=NativeAdrenoMemory::backingBudget(bytes);
        if(!budget)return refuse(kIOReturnUnsupported);auto &m=s.buffers[i];
        s.nativeRaw[i]=m.allocate(bytes,bits,true,budget,false);
        if(s.nativeRaw[i]!=kIOReturnSuccess)return refuse(s.nativeRaw[i]);s.allocated[i]=true;
        if(!m.backed() || m.imported() || m.pooled() || m.readOnly() || m.quarantined() || m.deviceReferences() ||
           m.writeCombined() || !m.mapping() || !m.descriptor() || m.bytes()!=bytes || m.ownedBytes()!=budget ||
           m.descriptor()->getLength()!=budget || (m.cpuPageBytes()!=4096 && m.cpuPageBytes()!=16384) ||
           m.spanCount()!=1 || m.ownedSpanCount()!=1 || !m.spans() || !m.ownedSpans() ||
           m.spans()[0].offset || m.ownedSpans()[0].offset || m.spans()[0].bytes!=bytes || m.ownedSpans()[0].bytes!=budget ||
           m.spans()[0].physical!=m.ownedSpans()[0].physical)return refuse(kIOReturnBadArgument);
        if(cache_vma[i]) {
            if(s.cacheNext>0x1000000u-bytes)return refuse(kIOReturnNoResources);
            s.vas[i]=s.cacheNext;s.cacheNext+=bytes;
        }else{
            const auto hole=s.ledger.firstHole(s.kernel,bytes,4096);
            if(!hole.start || s.ledger.actual_count==s.ledger.actual_capacity)return refuse(kIOReturnNoResources);
            s.ledger.insert(hole,bytes);s.vas[i]=hole.start;
        }
        s.nativeRaw[i]=m.makeWriteCombined();if(s.nativeRaw[i]!=kIOReturnSuccess)return refuse(s.nativeRaw[i]);s.wc[i]=true;
        const auto *cpu=static_cast<const volatile uint8_t *>(m.mapping());
        for(size_t at=0;at<m.ownedBytes();++at)if(cpu[at])return refuse(kIOReturnBadArgument);
        if(i==VRB) {
            OSWriteLittleInt32(m.mapping(),0,uint32_t(m.bytes()/4));OSSynchronizeIO();
        }
        if(i==TRACE) {
            void *trace=m.mapping();OSWriteLittleInt32(trace,4,0x40000001u);
            OSWriteLittleInt32(trace,8,80u);OSWriteLittleInt32(trace,12,uint32_t(m.bytes()));
            OSWriteLittleInt64(trace,32,s.vas[i]);OSWriteLittleInt32(trace,40,5u);OSWriteLittleInt32(trace,44,1u);
            OSWriteLittleInt32(s.buffers[VRB].mapping(),8,s.vas[i]);OSSynchronizeIO();
            s.nativeRaw[VRB]=s.buffers[VRB].publishForDevice(0,s.buffers[VRB].bytes(),true,true);
            if(s.nativeRaw[VRB]!=kIOReturnSuccess)return refuse(s.nativeRaw[VRB]);
        }
        // Every real object is held before publication;accounting alone does
        // not permit GMU access. Actual caller still owns blocked cold epoch.
        s.nativeRaw[i]=m.holdForDevice();if(s.nativeRaw[i]!=kIOReturnSuccess)return refuse(s.nativeRaw[i]);s.held[i]=true;
        if(i==HFI) {
            void *q=IOMallocZero(sizeof(Queues));if(!q)return refuse(kIOReturnNoMemory);
            s.queues=::new(q)Queues({&m,s.vas[i],QueueSource::PinnedHwsched17});
            s.queueInit=s.queues->initializeBeforeGmuAccess();
            if(s.queueInit.assessment!=QueueAssessment::SourceTablePrepared)return refuse(s.queueInit.native_status_available?s.queueInit.native_status:kIOReturnNotReady);
            void *r=IOMallocZero(sizeof(Receive));if(!r)return refuse(kIOReturnNoMemory);
            s.receive=::new(r)Receive(&m,QueueSource::PinnedHwsched17);
        }
        s.nativeRaw[i]=m.publishForDevice(0,m.bytes(),true,true);
        if(s.nativeRaw[i]!=kIOReturnSuccess)return refuse(s.nativeRaw[i]);s.published[i]=true;
    }
    if(!s.ledger.valid(s.kernel))return refuse(kIOReturnBadArgument);
    s.ready=true;return kIOReturnSuccess;
}
bool ZornGen7HwschedBuffers26::copyPreparedRanges(ZornSmmuSparse4KRange (&out)[7]) const
{
    if(!storage_ || !normal() || !IORecursiveLockHaveLock(&storage_->gate))return false;
    const auto &s=*storage_;if(!s.ready || s.stopped || !s.ledger.valid(s.kernel))return false;
    for(size_t i=0;i<7;++i) {
        const auto &m=s.buffers[i];
        if(!s.allocated[i] || !s.wc[i] || !s.held[i] || !s.published[i] || !m.deviceReferences() ||
           m.quarantined() || !m.writeCombined() || m.bytes()!=logicalBytes(i))return false;
        out[i]={s.vas[i],m.spans()[0].physical,m.bytes(),
            ZornSmmuSparse4KRead|ZornSmmuSparse4KWrite|ZornSmmuSparse4KPrivileged|ZornSmmuSparse4KExecute,0,2};
    }
    return true;
}
ZornGen7Hwsched26::QueueResult ZornGen7HwschedBuffers26::resetBeforeHfiControl(OSObject &owner,
    int (*acquire)(OSObject &,OSObject &))
{
    using namespace ZornGen7Hwsched26;QueueResult unavailable{};
    if(!storage_ || !normal() || !IORecursiveLockHaveLock(&storage_->gate) || !acquire)return unavailable;
    auto &s=*storage_;if(!s.ready || s.stopped || s.resetAttempted || !s.queues)return unavailable;
    s.resetAttempted=true;owner.retain();s.quiescenceOwner=&owner;s.quiescence=acquire;
    s.quiescenceRaw=s.quiescence(owner,*this);s.quiescenceReturned=true;
    if(s.quiescenceRaw){s.stopped=true;return unavailable;}
    s.queueReset=s.queues->resetBeforeHfiControl();
    if(s.queueReset.assessment!=QueueAssessment::SourceIndicesReset)s.stopped=true;
    return s.queueReset;
}
ZornGen7Hwsched26::ReadResult ZornGen7HwschedBuffers26::readActualFrame(ZornGen7Hwsched26::F2HQueue queue,uint32_t *out,size_t bytes)
{
    using namespace ZornGen7Hwsched26;
    if(!storage_ || !normal() || !IORecursiveLockHaveLock(&storage_->gate) || !storage_->ready || storage_->stopped || !storage_->receive)
        return {ReadAssessment::InputUnavailable,0};
    return storage_->receive->read(queue,out,bytes);
}
ZornGen7Hwsched26::CommandWriteAssessment ZornGen7HwschedBuffers26::writeActualCommand(const uint32_t *command,size_t bytes)
{
    using namespace ZornGen7Hwsched26;
    if(!storage_ || !normal() || !IORecursiveLockHaveLock(&storage_->gate) || !storage_->ready || storage_->stopped || !storage_->queues)
        return CommandWriteAssessment::InputUnavailable;
    const auto result=storage_->queues->writeCommandRaw(command,bytes);
    if(result!=CommandWriteAssessment::WriteIndexPublished)storage_->stopped=true;
    return result;
}
void ZornGen7HwschedBuffers26::free(){if(pinned_)return;OSObject::free();}

IOReturn ZornGen7HwschedBuffers26::configureCold(ZornGen7GmuIrq26 &irq,uint32_t revision,
    ZornGen7RegisterConfig::KnownState bcl)
{
    using namespace ZornGen7RegisterConfig;
    if(!storage_ || !normal() || !IORecursiveLockHaveLock(&storage_->gate))return kIOReturnNotReady;
    auto &s=*storage_;ZornSmmuSparse4KRange ranges[7]{};
    if(!copyPreparedRanges(ranges) || s.configAttempted || irq.halted() || !revision ||
       (bcl!=KnownState::Yes && bcl!=KnownState::No))return kIOReturnNotReady;
    s.configAttempted=true;auto refuse=[&](IOReturn raw){s.stopped=true;return raw;};
    for(size_t i=0;i<7;++i) {
        const auto &m=s.buffers[i];
        if(!m.backed() || m.imported() || m.pooled() || m.readOnly() || !m.mapping() || !m.descriptor() ||
           !m.spans() || !m.ownedSpans() || m.bytes()!=logicalBytes(i) ||
           m.ownedBytes()!=NativeAdrenoMemory::backingBudget(m.bytes()) ||
           m.descriptor()->getLength()!=m.ownedBytes() || m.spanCount()!=1 || m.ownedSpanCount()!=1 ||
           m.spans()[0].offset || m.ownedSpans()[0].offset || m.spans()[0].bytes!=m.bytes() ||
           m.ownedSpans()[0].bytes!=m.ownedBytes() || m.spans()[0].physical!=m.ownedSpans()[0].physical)
            return refuse(kIOReturnNotReady);
    }
    // Actual source-created VRB is mandatory for this registered cold variant;
    // its address and trace pointer come from THIS retained native owner.
    const Parameters parameters{s.vas[HFI],s.vas[VRB],s.vas[0],s.retainedLogWptr,revision,
        uint64_t(s.buffers[0].bytes()),KnownState::Yes,bcl,SourceLayout::Gen7Log64KiB};
    s.config=irq.configure(parameters);
    if(s.config.source.assessment!=Assessment::StoresReturned || !s.config.source.shared_fault_cleared ||
       irq.halted())return refuse(kIOReturnNotReady);
    s.configured=true;return kIOReturnSuccess; // Source stores only,not firmware/HFI readiness.
}

bool ZornGen7HwschedBuffers26::copyActualLogEventCount(uint32_t &out) const
{
    if(!storage_ || !normal() || !IORecursiveLockHaveLock(&storage_->gate))return false;
    auto &s=*storage_;auto &m=s.buffers[0];
    if(!s.ready || s.stopped || !s.configured || !s.held[0] || !s.published[0] ||
       !m.backed() || m.quarantined() || m.imported() || m.readOnly() || !m.deviceReferences() ||
       !m.mapping() || !m.writeCombined() || m.bytes()!=logicalBytes(0) ||
       m.bytes()>UINT32_MAX || !ZornGen7Hwsched26::actualCpuBackingUncached(m))return false;
    out=uint32_t(m.bytes()/16u);return true; // Actual same-epoch declared log extent only.
}
bool ZornGen7HwschedBuffers26::readActualLogEvent(uint32_t index,uint32_t (&out)[4])
{
    uint32_t count=0;if(!copyActualLogEventCount(count) || index>=count)return false;
    auto &m=storage_->buffers[0];const uintptr_t base=reinterpret_cast<uintptr_t>(m.mapping());
    const size_t at=size_t(index)*16u;
    if(!base || (base&3u) || at>m.bytes() || 16u>m.bytes()-at ||
       base>UINTPTR_MAX-at || base+at>UINTPTR_MAX-15u)return false;
    OSSynchronizeIO();
    for(unsigned i=0;i<4;++i)out[i]=OSReadLittleInt32(m.mapping(),at+i*4u);
    OSSynchronizeIO();return true; // Actual WC bytes;no cache setter or synthetic event.
}
