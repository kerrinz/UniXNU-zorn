// SPDX-License-Identifier: GPL-2.0-only
#include "IrisGdsc26.h"
#include "../video/board/ZornIrisResources.h"
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <kern/sched_prim.h>
#include <machine/machine_routines.h>
#include <libkern/OSAtomic.h>
#include <libkern/OSByteOrder.h>

IrisGdsc26::IrisGdsc26(IOMemoryMap &map, IORecursiveLock &gate, Domain domain):
    map_(map),gate_(gate),domain_(domain),bus_{*this},sequence_(bus_,domain==Hardware){}

unsigned IrisGdsc26::offset() const
{ return domain_==Controller?ZORN_IRIS_MVS0C_GDSCR:ZORN_IRIS_MVS0_GDSCR; }

bool IrisGdsc26::admitted() const
{
    if (!preemption_enabled() || ml_at_interrupt_context() || !ml_get_interrupts_enabled() ||
        !IORecursiveLockHaveLock(&gate_) || (domain_!=Controller && domain_!=Hardware)) return false;
    const uintptr_t address=map_.getVirtualAddress();
    return address && !(address&3u) && address<=UINTPTR_MAX-ZORN_IRIS_VIDEOCC_BYTES &&
        map_.getPhysicalAddress()==ZORN_IRIS_VIDEOCC_BASE && map_.getLength()==ZORN_IRIS_VIDEOCC_BYTES &&
        (map_.getMapOptions()&kIOMapCacheMask)==kIOMapInhibitCache &&
        offset()<=map_.getLength()-8;
}
uint32_t IrisGdsc26::Bus::read(unsigned at)
{
    const uint32_t value=OSReadLittleInt32(reinterpret_cast<void *>(owner.map_.getVirtualAddress()),owner.offset()+at);
    OSSynchronizeIO(); return value;
}
void IrisGdsc26::Bus::write(unsigned at,uint32_t value)
{
    OSSynchronizeIO();
    OSWriteLittleInt32(reinterpret_cast<void *>(owner.map_.getVirtualAddress()),owner.offset()+at,value);
}
void IrisGdsc26::Bus::delay(unsigned us) { IODelay(us); }
IOReturn IrisGdsc26::status(int value)
{
    switch (value) {
    case IrisGdsc::Ok: return kIOReturnSuccess;
    case IrisGdsc::Busy: return kIOReturnBusy;
    case IrisGdsc::TimedOut: return kIOReturnTimeout;
    default: return kIOReturnNotReady;
    }
}
IOReturn IrisGdsc26::initialize()
{ return admitted()?status(sequence_.initialize()):kIOReturnNotReady; }
IOReturn IrisGdsc26::enable()
{ return admitted()?status(sequence_.enable()):kIOReturnNotReady; }
IOReturn IrisGdsc26::setHardwareControl(bool enable)
{ return admitted()?status(sequence_.setHardwareControl(enable)):kIOReturnNotReady; }
IOReturn IrisGdsc26::disableAfterQuiescence()
{ return admitted()?status(sequence_.disableAfterQuiescence()):kIOReturnNotReady; }
