/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7GmuPll1Enable.h"
#include <kern/clock.h>
#include <libkern/OSAtomic.h>
#include <libkern/OSByteOrder.h>
namespace ZornGen7Clock {
namespace {
constexpr uint32_t vote_run=1u<<25,reset_n=1u<<2,lock_detect=1u<<31;
}
GmuPll1Enable::GmuPll1Enable(const ZornGen7RegisterConfig::Region &gpucc,
    const ActualPll1VoteFields &vote,PllEnableSource source):gpucc_(gpucc),vote_(vote),source_(source){}
bool GmuPll1Enable::cell(const volatile void *p,size_t width)
{
    const uintptr_t at=reinterpret_cast<uintptr_t>(p);
    return at && !(at&(width-1u)) && at<=UINTPTR_MAX-(width-1u);
}
bool GmuPll1Enable::fits(uint32_t byte) const
{
    if (byte&3u) return false;
    const uint32_t word=byte/4u;const uintptr_t base=reinterpret_cast<uintptr_t>(gpucc_.mapped);
    if (!base || (base&3u) || word<gpucc_.source_word_origin) return false;
    const size_t at=size_t(word-gpucc_.source_word_origin)*4u;
    return at<=gpucc_.bytes && 4u<=gpucc_.bytes-at && base<=UINTPTR_MAX-at && base+at<=UINTPTR_MAX-3u;
}
uint32_t GmuPll1Enable::read(uint32_t byte)
{
    const uint32_t value=OSReadLittleInt32(gpucc_.mapped,size_t(byte/4u-gpucc_.source_word_origin)*4u);
    OSSynchronizeIO();++result_.reads_returned;return value;
}
void GmuPll1Enable::write(uint32_t byte,uint32_t value)
{
    OSSynchronizeIO();OSWriteLittleInt32(gpucc_.mapped,size_t(byte/4u-gpucc_.source_word_origin)*4u,value);
    ++result_.stores_returned;
}
void GmuPll1Enable::update(uint32_t byte,uint32_t mask,uint32_t value)
{
    const uint32_t old=read(byte),next=(old&~mask)|(value&mask);
    if (next!=old) write(byte,next);
}
bool GmuPll1Enable::waitActualLock()
{
    const uint32_t mode=pllSourceBase(source_);
    result_.actual_mode=read(mode);result_.actual_mode_available=true; // Original initial read.
    for (uint32_t remaining=200;remaining>0;--remaining) {
        result_.actual_mode=read(mode);++result_.lock_poll_reads_returned;
        if ((result_.actual_mode&lock_detect)==lock_detect) return true;
        delay_for_interval_with_leeway(1,0,1000);++result_.delays_returned;
    }
    result_.assessment=PllEnableAssessment::ActualLockNotObserved;
    result_.source_return_available=true;result_.source_return=-110;return false;
}
PllEnableResult GmuPll1Enable::run() {return runImpl(false);}
PllEnableResult GmuPll1Enable::runUnderActualHeldEnableGate() {return runImpl(true);}
PllEnableResult GmuPll1Enable::runImpl(bool native_atomic)
{
    if (attempted_) return result_;attempted_=true;
    if (!pllSourceKnown(source_)) return result_;
    const uint32_t mode=pllSourceBase(source_),opmode=mode+4u,user_ctl=mode+0x18u;
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    const uint64_t actual_daif=__builtin_arm_rsr64("DAIF");
    if (native_atomic?!(actual_daif&(uint64_t(1)<<7)):(actual_daif&aif)!=0) {
        result_.assessment=PllEnableAssessment::IrqContextUnavailable;return result_;
    }
    if (!fits(user_ctl) || !fits(mode)) return result_;
    if (read(user_ctl)&vote_run) {
        if (!cell(vote_.actual_enable_register,4) || !cell(vote_.actual_enable_mask,4) ||
            !cell(vote_.actual_enable_is_inverted,1)) {
            result_.assessment=PllEnableAssessment::NeedsActualVoteFields;return result_;
        }
        const uint32_t at=__atomic_load_n(vote_.actual_enable_register,__ATOMIC_RELAXED);
        const uint32_t mask=__atomic_load_n(vote_.actual_enable_mask,__ATOMIC_RELAXED);
        const bool inverted=__atomic_load_n(vote_.actual_enable_is_inverted,__ATOMIC_RELAXED);
        if (!fits(at)) return result_;
        update(at,mask,inverted?0u:mask);result_.vote_update_returned=true;
        if (!waitActualLock()) return result_;
    } else {
        if (!fits(opmode)) return result_;
        result_.actual_mode=read(mode);result_.actual_mode_available=true;
        const uint32_t actual_opmode=read(opmode);
        if ((actual_opmode&1u) && (result_.actual_mode&1u)) {
            result_.assessment=PllEnableAssessment::SourceAlreadyEnabled;
            result_.source_return_available=true;result_.source_return=0;return result_;
        }
        update(mode,reset_n,reset_n);result_.reset_release_update_returned=true;
        write(opmode,1u);result_.run_store_returned=true;
        if (!waitActualLock()) return result_;
        update(mode,1u,1u);result_.output_update_returned=true;
        OSSynchronizeIO(); // Source final mb(),including unchanged update case.
    }
    result_.assessment=PllEnableAssessment::SourceEnableHelperReturned;
    result_.source_return_available=true;result_.source_return=0;
    return result_; // Inner source helper,not full native clock/power lifecycle.
}
}
