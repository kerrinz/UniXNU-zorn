/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7GmuPll1Rate.h"
#include <kern/clock.h>
#include <libkern/OSAtomic.h>
#include <libkern/OSByteOrder.h>
namespace ZornGen7Clock {
namespace {
constexpr uint32_t mode=0u,opmode=0x4u,l_value=0x10u,alpha=0x14u;
constexpr uint32_t reset_n=1u<<2,latch_input=1u<<14,ack_latch=1u<<13,lock_detect=1u<<31;
uint64_t sourceRound(uint64_t rate,uint64_t parent,uint32_t &l,uint64_t &a)
{
    const uint64_t quotient=rate/parent,remainder=rate%parent;
    l=uint32_t(quotient);
    if (!remainder) {a=0;return rate;}
    a=(remainder<<16)/parent;
    const uint64_t raw=parent*uint64_t(l)+((parent*a)>>16);
    return ((raw+999u)/1000u)*1000u; // Exact source unsigned-long roundup(rate,1000).
}
}
GmuPll1Rate::GmuPll1Rate(const ZornGen7RegisterConfig::Region &gpucc,
    const ActualPll1RateFields &fields,Pll1Source source):gpucc_(gpucc),fields_(fields),source_(source){}
bool GmuPll1Rate::cell(const volatile void *p)
{
    const uintptr_t at=reinterpret_cast<uintptr_t>(p);
    return at && !(at&7u) && at<=UINTPTR_MAX-7u;
}
bool GmuPll1Rate::fits(uint32_t byte) const
{
    byte+=source_==Pll1Source::MiCodeD9e81e6PineapplePll0LucidOle?0u:0x1000u;
    if (byte&3u) return false;
    const uint32_t word=byte/4u;const uintptr_t base=reinterpret_cast<uintptr_t>(gpucc_.mapped);
    if (!base || (base&3u) || word<gpucc_.source_word_origin) return false;
    const size_t at=size_t(word-gpucc_.source_word_origin)*4u;
    return at<=gpucc_.bytes && 4u<=gpucc_.bytes-at && base<=UINTPTR_MAX-at && base+at<=UINTPTR_MAX-3u;
}
uint32_t GmuPll1Rate::read(uint32_t byte)
{
    byte+=source_==Pll1Source::MiCodeD9e81e6PineapplePll0LucidOle?0u:0x1000u;
    const uint32_t value=OSReadLittleInt32(gpucc_.mapped,size_t(byte/4u-gpucc_.source_word_origin)*4u);
    OSSynchronizeIO();++result_.reads_returned;return value;
}
void GmuPll1Rate::write(uint32_t byte,uint32_t value)
{
    byte+=source_==Pll1Source::MiCodeD9e81e6PineapplePll0LucidOle?0u:0x1000u;
    OSSynchronizeIO();OSWriteLittleInt32(gpucc_.mapped,size_t(byte/4u-gpucc_.source_word_origin)*4u,value);
    ++result_.stores_returned;
}
void GmuPll1Rate::update(uint32_t byte,uint32_t mask,uint32_t value)
{
    const uint32_t old=read(byte),next=(old&~mask)|(value&mask);
    if (next!=old) write(byte,next);
}
Pll1RateResult GmuPll1Rate::run()
{
    if (attempted_) return result_;attempted_=true;
    if ((source_!=Pll1Source::MiCodeD9e81e6PineappleLucidOle && source_!=Pll1Source::MiCodeD9e81e6PineapplePll0LucidOle)) return result_;
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    if ((__builtin_arm_rsr64("DAIF")&aif)!=0) {
        result_.assessment=Pll1RateAssessment::IrqContextUnavailable;return result_;
    }
    if (!cell(fields_.actual_rounded_request_rate) || !cell(fields_.actual_reference_rate)) return result_;
    const uint64_t requested=__atomic_load_n(fields_.actual_rounded_request_rate,__ATOMIC_RELAXED);
    const uint64_t parent=__atomic_load_n(fields_.actual_reference_rate,__ATOMIC_RELAXED);
    return apply(requested,parent);
}
Pll1RateResult GmuPll1Rate::runFromActualCcf(IORecursiveLock *gate,const volatile uint64_t *new_rate,uint64_t parent)
{
    if (attempted_ || !gate || !IORecursiveLockHaveLock(gate)) return {};attempted_=true;
    if ((source_!=Pll1Source::MiCodeD9e81e6PineappleLucidOle && source_!=Pll1Source::MiCodeD9e81e6PineapplePll0LucidOle) || !cell(new_rate)) return result_;
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    if ((__builtin_arm_rsr64("DAIF")&aif)!=0) {result_.assessment=Pll1RateAssessment::IrqContextUnavailable;return result_;}
    return apply(__atomic_load_n(new_rate,__ATOMIC_RELAXED),parent);
}
Pll1RateResult GmuPll1Rate::apply(uint64_t requested,uint64_t parent)
{
    if (!parent || parent>UINT32_MAX) return result_; // Source do_div divisor representation,not XO policy.
    uint32_t l=0;uint64_t a=0;const uint64_t rounded=sourceRound(requested,parent,l,a);
    if (rounded>requested+500u || rounded<requested) {
        result_.assessment=Pll1RateAssessment::SourceRoundedRateRejected;
        result_.source_return_available=true;result_.source_return=-22;return result_;
    }
    if (!fits(mode) || !fits(opmode) || !fits(l_value) || !fits(alpha)) return result_;
    update(l_value,0xffffu,l);write(alpha,uint32_t(a));
    uint32_t actual_mode=read(mode);result_.actual_mode_available=true;result_.actual_mode=actual_mode;
    if (actual_mode&reset_n) {
        update(mode,latch_input,latch_input);result_.latch_assert_update_returned=true;
        delay_for_interval_with_leeway(1,0,1000);++result_.delays_returned;
        actual_mode=read(mode);result_.actual_mode=actual_mode;
        if (!(actual_mode&ack_latch)) {
            result_.assessment=Pll1RateAssessment::ActualLatchNotAcknowledged;
            result_.source_return_available=true;result_.source_return=-22;return result_;
        }
        update(mode,latch_input,0);result_.latch_clear_update_returned=true;
    }
    // Exact .is_enabled callback from OLE -> EVO -> clk_trion_pll_is_enabled.
    actual_mode=read(mode);const uint32_t actual_opmode=read(opmode);
    result_.actual_mode=actual_mode;
    if ((actual_opmode&1u) && (actual_mode&1u)) {
        result_.lock_wait_consumed=true;
        result_.actual_mode=read(mode); // Original wait_for_pll initial read,not success poll.
        for (uint32_t remaining=200;remaining>0;--remaining) {
            result_.actual_mode=read(mode);++result_.lock_poll_reads_returned;
            if ((result_.actual_mode&lock_detect)==lock_detect) {
                result_.assessment=Pll1RateAssessment::SourceRateHelperReturned;
                result_.source_return_available=true;result_.source_return=0;return result_;
            }
            delay_for_interval_with_leeway(1,0,1000);++result_.delays_returned;
        }
        result_.assessment=Pll1RateAssessment::ActualLockNotObserved;
        result_.source_return_available=true;result_.source_return=-110;return result_;
    }
    result_.assessment=Pll1RateAssessment::SourceRateHelperReturned;
    result_.source_return_available=true;result_.source_return=0;
    return result_; // May be actually disabled;not whole native clock/live-rate success.
}
static_assert(sizeof(uint64_t)==8 && sizeof(size_t)==8,"Actual LP64 input/source domains");
}
