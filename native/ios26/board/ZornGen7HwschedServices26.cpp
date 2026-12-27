/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7HwschedServices26.h"
#include "ZornGen7HwschedHfi26.h"
#include "ZornGen7HwschedBuffers26.h"
#include <IOKit/IOLib.h>
#include <kern/sched_prim.h>
#include <machine/machine_routines.h>
OSDefineMetaClassAndStructors(ZornGen7HwschedServices26,OSObject)
namespace {bool normal(){return preemption_enabled() && !ml_at_interrupt_context();}}
struct ZornGen7HwschedServices26::Storage {
    ZornGen7HwschedHfi26 &receiver;ZornGen7HwschedBuffers26 &buffers;IORecursiveLock &domainGate;
    uint32_t actualEvent[4]{};bool bound=false,stopped=false;
    Storage(ZornGen7HwschedHfi26 &r,ZornGen7HwschedBuffers26 &b,IORecursiveLock &g):receiver(r),buffers(b),domainGate(g){}
    static void *operator new(size_t,void *p)noexcept{return p;}
};
IOReturn ZornGen7HwschedServices26::createAndBind(ZornGen7HwschedHfi26 &receiver,
    ZornGen7HwschedBuffers26 &buffers,IORecursiveLock &gate,ZornGen7HwschedServices26 *&out)
{
    if(out || !normal() || !IORecursiveLockHaveLock(&gate) || receiver.halted())return kIOReturnNotReady;
    uint32_t actualCount=0;if(!buffers.copyActualLogEventCount(actualCount) || !actualCount)return kIOReturnNotReady;
    auto *p=new ZornGen7HwschedServices26;if(!p)return kIOReturnNoMemory;
    if(!p->init()){p->release();return kIOReturnNoMemory;}
    p->retain();p->pinned_=true;out=p;receiver.retain();buffers.retain();
    void *memory=IOMallocZero(sizeof(Storage));if(!memory)return kIOReturnNoMemory;
    p->storage_=new(memory)Storage(receiver,buffers,gate);auto &s=*p->storage_;
    ZornGen7HwschedHfi26::Services actual;actual.actualOwner=p;actual.debug=actualDebug;
    const auto raw=receiver.bindActualServices(actual);s.bound=raw==kIOReturnSuccess;return raw;
}
int ZornGen7HwschedServices26::actualDebug(OSObject &object,const uint32_t *frame,size_t words)
{
    auto *p=OSDynamicCast(ZornGen7HwschedServices26,&object);return p?p->processActualDebug(frame,words):-1;
}
int ZornGen7HwschedServices26::processActualDebug(const uint32_t *frame,size_t words)
{
    if(!storage_ || !normal() || !frame || words<1 || words>255 || ((frame[0]>>8)&255u)!=words)return -1;
    auto &s=*storage_;if(!s.bound || s.stopped || s.receiver.halted())return -1;
    const uint32_t id=frame[0]&255u;
    if(id==100u){
        // Same source bounded16-byte detail;short ERR remains an error class,
        // without fabricated codes or padded received bytes.
        if(words>=2){const size_t bytes=(words-2u)*4u;const int limit=int(bytes<16u?bytes:16u);
            IOLog("HFI Error Received: %u %u %.*s\n",frame[1]>>16,frame[1]&0xffffu,limit,reinterpret_cast<const char *>(frame+2));}
        s.stopped=true;return -1; // Existing retained-failure receiver masks further IRQ work.
    }
    if(id==101u && words>=4u)IOLog("HFI Debug Received: %u %u %u\n",frame[1],frame[2],frame[3]);
    if(id==102u && words>=4u){
        const uint32_t start=frame[2],end=frame[3];
        if(start>=end)return 0; // Reviewed source empty/reversed-range no-op.
        IORecursiveLockLock(&s.domainGate);uint32_t count=0;
        const bool bound=s.buffers.copyActualLogEventCount(count);IORecursiveLockUnlock(&s.domainGate);
        if(!bound){s.stopped=true;return -1;}
        if(end>count)return 0; // Existing declared-budget rejection;no log cursor constructed.
        for(uint32_t i=start;i<end;++i){
            IORecursiveLockLock(&s.domainGate);const bool read=s.buffers.readActualLogEvent(i,s.actualEvent);IORecursiveLockUnlock(&s.domainGate);
            if(!read){s.stopped=true;return -1;}
            IOLog("GMU event: %08x %08x %08x %08x\n",s.actualEvent[0],s.actualEvent[1],s.actualEvent[2],s.actualEvent[3]);
        }
    }
    return 0; // Actual source unknown/short-detail no-op,not an ACK or startup success.
}
void ZornGen7HwschedServices26::free(){if(pinned_)return;OSObject::free();}
