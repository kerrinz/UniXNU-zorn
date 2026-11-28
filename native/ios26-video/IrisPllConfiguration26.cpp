/* SPDX-License-Identifier: GPL-2.0-only */
#include "IrisPllConfiguration26.h"
#include "../video/board/ZornIrisResources.h"
#include "../video/board/ZornVideoPllConfiguration.h"
#include "ZornGen7GmuPll1Prepare.h"
#include <IOKit/IOMemoryDescriptor.h>
#include <kern/sched_prim.h>
#include <machine/machine_routines.h>
#include <libkern/OSAtomic.h>
#include <libkern/OSByteOrder.h>

IrisPllConfiguration26::IrisPllConfiguration26(IOMemoryMap &map,IORecursiveLock &gate,unsigned index):
    map_(map),gate_(gate),index_(index),bus_{*this}{}
bool IrisPllConfiguration26::Bus::fits(uint32_t offset) const
{ return !(offset&3u) && offset<ZORN_IRIS_VIDEOCC_BYTES; }
uint32_t IrisPllConfiguration26::Bus::read(uint32_t offset)
{
    const auto result=OSReadLittleInt32(reinterpret_cast<void *>(owner.map_.getVirtualAddress()),offset);
    OSSynchronizeIO(); return result;
}
void IrisPllConfiguration26::Bus::write(uint32_t offset,uint32_t value)
{
    OSSynchronizeIO();
    OSWriteLittleInt32(reinterpret_cast<void *>(owner.map_.getVirtualAddress()),offset,value);
}
void IrisPllConfiguration26::Bus::update(uint32_t offset,uint32_t mask,uint32_t value)
{ const auto old=read(offset),next=(old&~mask)|(value&mask); if(old!=next)write(offset,next); }
void IrisPllConfiguration26::Bus::barrier() { OSSynchronizeIO(); }
bool IrisPllConfiguration26::admitted() const
{
    if (index_>1 || !preemption_enabled() || ml_at_interrupt_context() ||
        !ml_get_interrupts_enabled() || !IORecursiveLockHaveLock(&gate_)) return false;
    const uintptr_t address=map_.getVirtualAddress();
    if (!address || (address&3u) || address>UINTPTR_MAX-ZORN_IRIS_VIDEOCC_BYTES ||
        map_.getPhysicalAddress()!=ZORN_IRIS_VIDEOCC_BASE || map_.getLength()!=ZORN_IRIS_VIDEOCC_BYTES ||
        (map_.getMapOptions()&kIOMapCacheMask)!=kIOMapInhibitCache) return false;
    return true;
}
ZornLucidOle::ConfigureResult IrisPllConfiguration26::configure()
{
    if(attempted_ || !admitted())return {false,0};
    attempted_=true;
    const auto config=ZornVideoPll::configuration<ZornGen7Clock::NativePll1Configuration>(index_);
    result_=ZornLucidOle::configure(bus_,index_*0x1000u,config);return result_;
}
ZornLucidOle::ConfigureResult IrisPllConfiguration26::keepControllerClocksEnabled()
{
    if(index_ || fixup_attempted_ || !admitted() || !result_.source_return_available ||
       (result_.source_return!=0 && result_.source_return!=1))return {false,0};
    fixup_attempted_=true;
    return {ZornVideoPll::keepControllerClocks(bus_),0};
}
