/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7GmuPll1Disable.h"
#include <libkern/OSAtomic.h>
#include <libkern/OSByteOrder.h>
namespace ZornGen7Clock {
namespace {constexpr uint32_t vote_run=1u<<25;}
GmuPll1Disable::GmuPll1Disable(const ZornGen7RegisterConfig::Region &r,const ActualPll1VoteFields &v,const volatile uint8_t *flags,PllEnableSource source):gpucc_(r),vote_(v),flags_(flags),source_(source){}
bool GmuPll1Disable::cell(const volatile void *p,size_t width)
{const uintptr_t at=reinterpret_cast<uintptr_t>(p);return at && !(at&(width-1u)) && at<=UINTPTR_MAX-(width-1u);}
bool GmuPll1Disable::fits(uint32_t byte) const
{if (byte&3u) return false;const uint32_t word=byte/4u;const uintptr_t base=reinterpret_cast<uintptr_t>(gpucc_.mapped);if (!base || (base&3u) || word<gpucc_.source_word_origin) return false;const size_t at=size_t(word-gpucc_.source_word_origin)*4u;return at<=gpucc_.bytes && 4u<=gpucc_.bytes-at && base<=UINTPTR_MAX-at && base+at<=UINTPTR_MAX-3u;}
uint32_t GmuPll1Disable::read(uint32_t byte)
{const uint32_t value=OSReadLittleInt32(gpucc_.mapped,size_t(byte/4u-gpucc_.source_word_origin)*4u);OSSynchronizeIO();return value;}
void GmuPll1Disable::write(uint32_t byte,uint32_t value)
{OSSynchronizeIO();OSWriteLittleInt32(gpucc_.mapped,size_t(byte/4u-gpucc_.source_word_origin)*4u,value);}
void GmuPll1Disable::update(uint32_t byte,uint32_t mask,uint32_t value)
{const uint32_t old=read(byte),next=(old&~mask)|(value&mask);if (next!=old) write(byte,next);}
bool GmuPll1Disable::inner(uint8_t flags)
{
    const uint32_t mode=pllSourceBase(source_),opmode=mode+4u,user_ctl=mode+0x18u;
    if (!fits(user_ctl)) return false;
    if (read(user_ctl)&vote_run) {
        if (!cell(vote_.actual_enable_register,4) || !cell(vote_.actual_enable_mask,4) || !cell(vote_.actual_enable_is_inverted,1)) {result_.assessment=PllDisableAssessment::NeedsActualVoteFields;return false;}
        const uint32_t at=__atomic_load_n(vote_.actual_enable_register,__ATOMIC_RELAXED),mask=__atomic_load_n(vote_.actual_enable_mask,__ATOMIC_RELAXED);
        const bool inverted=__atomic_load_n(vote_.actual_enable_is_inverted,__ATOMIC_RELAXED);if (!fits(at)) return false;
        update(at,mask,inverted?mask:0u);result_.vote_update_returned=true;return true;
    }
    if (!fits(mode) || !fits(opmode)) return false;
    update(mode,1u,0u);result_.output_clear_returned=true;write(opmode,0u);result_.standby_store_returned=true;
    if (flags&(1u<<5)) {update(mode,1u<<2,0u);result_.normal_reset_update_returned=true;}
    return true;
}
PllDisableResult GmuPll1Disable::disableActual() {return run(false,false);}
PllDisableResult GmuPll1Disable::disableUnderActualHeldEnableGate() {return run(false,true);}
PllDisableResult GmuPll1Disable::unprepareWithActualHeldGate(IORecursiveLock *gate)
{if (!gate || !IORecursiveLockHaveLock(gate)) return {};return run(true,false);}
PllDisableResult GmuPll1Disable::run(bool unprepare,bool native_atomic)
{
    if (attempted_) return {};attempted_=true;
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);const uint64_t actual=__builtin_arm_rsr64("DAIF");
    if (native_atomic?!(actual&(uint64_t(1)<<7)):(actual&aif)!=0) {result_.assessment=PllDisableAssessment::IrqContextUnavailable;return result_;}
    if ((!pllSourceKnown(source_)) || !cell(flags_,1)) return result_;
    if (unprepare && (source_==PllEnableSource::MiCodeD9e81e6GccFixedGpll0 || gccAoFixedPll(source_))) return result_; // Fixed ops unprepare is VDD-only,not this GPUCC outer helper.
    const uint8_t flags=__atomic_load_n(flags_,__ATOMIC_RELAXED);const bool prepared_enable=(flags&(1u<<6))!=0;
    if (unprepare==prepared_enable && !inner(flags)) return result_;
    result_.assessment=PllDisableAssessment::SourceVoidReturned;result_.source_void_returned=true;return result_;
}
}
