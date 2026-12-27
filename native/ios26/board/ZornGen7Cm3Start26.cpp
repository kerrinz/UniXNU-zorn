/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7Cm3Start26.h"
#include <arm/machine_routines.h>
#include <kern/clock.h>
#include <libkern/OSAtomic.h>
#include <libkern/OSByteOrder.h>
namespace ZornGen7Cm3Native26 {
namespace {
constexpr uint32_t origin=0x1a000,sysreset=0x1f800,init_result=0x1f81c;
constexpr uint32_t ao_lo=0x1f880,ao_hi=0x1f881;
constexpr uint64_t standard_aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
size_t offset(uint32_t word){return size_t(word-origin)*4u;}
bool fits(uintptr_t base,size_t bytes,uint32_t word){
    const size_t at=offset(word);return base && !(base&3u) && word>=origin &&
        at<=bytes && 4u<=bytes-at && base<=UINTPTR_MAX-at && base+at<=UINTPTR_MAX-3u;
}
uint32_t read(volatile uint8_t *view,uint32_t word){
    const uint32_t value=OSReadLittleInt32(view,offset(word));OSSynchronizeIO();return value;
}
}
Result StartFresh(volatile uint8_t *view,size_t bytes)
{
    Result result;const uintptr_t base=reinterpret_cast<uintptr_t>(view);
    if((__builtin_arm_rsr64("DAIF")&standard_aif)!=0){result.assessment=Assessment::IrqContextUnavailable;return result;}
    if(!fits(base,bytes,sysreset) || !fits(base,bytes,init_result) || !fits(base,bytes,ao_lo) || !fits(base,bytes,ao_hi))return result;
    // Reused original gen7 gmu_ao_sync_event/read_alwayson sequence. No IOLock,
    // allocation,IOLog or foreign callback may enter this IRQ-off interval.
    const boolean_t old_irq=ml_set_interrupts_enabled(FALSE);
    uint32_t hi=read(view,ao_hi),lo=read(view,ao_lo);
    const uint32_t second_hi=read(view,ao_hi);
    if(hi!=second_hi){lo=read(view,ao_lo);hi=second_hi;}
    result.aoTicks=(uint64_t(hi)<<32)|lo;result.aoSampled=true;
    (void)ml_set_interrupts_enabled(old_irq);
    result.releaseAttempted=true;OSSynchronizeIO();OSWriteLittleInt32(view,offset(sysreset),0);OSSynchronizeIO();
    // Same source mask/expected/deadline/final-read semantics as the retained
    // K80 Cm3Start helper;only current26 private mapped backend is substituted.
    uint64_t deadline=0;clock_interval_to_deadline(100,1000000,&deadline);
    for(;;){
        result.lastInitValue=read(view,init_result);result.initValueAvailable=true;
        if((result.lastInitValue&0x1ffu)==0x100u)break;
        uint64_t now=0;clock_get_uptime(&now);
        if(now>deadline){result.lastInitValue=read(view,init_result);break;}
        delay_for_interval_with_leeway(26,74,1000);__asm__ volatile("yield":::"memory");
    }
    result.assessment=(result.lastInitValue&0x1ffu)==0x100u?
        Assessment::InitializationObserved:Assessment::InitializationTimedOut;
    return result;
}
}
