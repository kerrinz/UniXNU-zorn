/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7GccGpll0PostDivRate.h"
#include <libkern/OSAtomic.h>
#include <libkern/OSByteOrder.h>
namespace ZornGen7Clock {
GccGpll0PostDivRate::GccGpll0PostDivRate(IORecursiveLock *gate,const ZornGen7RegisterConfig::Region &r):gate_(gate),gcc_(r){}
GccPostDivResult GccGpll0PostDivRate::setWithActualHeldGate(IORecursiveLock *gate,const volatile uint64_t *new_rate,uint64_t parent_rate)
{
    if (attempted_) return {};attempted_=true;
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    const uintptr_t cell=reinterpret_cast<uintptr_t>(new_rate);
    if (!gate || gate!=gate_ || (__builtin_arm_rsr64("DAIF")&aif)!=0 || !IORecursiveLockHaveLock(gate) || !cell || (cell&7u) || cell>UINTPTR_MAX-7u) return result_;
    constexpr uint32_t byte=0x18u,word=byte/4u;const uintptr_t base=reinterpret_cast<uintptr_t>(gcc_.mapped);
    if (!base || (base&3u) || word<gcc_.source_word_origin) return result_;const size_t at=size_t(word-gcc_.source_word_origin)*4u;
    if (at>gcc_.bytes || 4u>gcc_.bytes-at || base>UINTPTR_MAX-at || base+at>UINTPTR_MAX-3u) return result_;
    const uint32_t original=OSReadLittleInt32(gcc_.mapped,at);OSSynchronizeIO();result_.user_ctl_read_returned=true;result_.actual_user_ctl=original;
    if (original&(1u<<25)) {result_.assessment=GccPostDivAssessment::SourceVoteNoopReturned;result_.source_return_available=true;result_.source_return=0;return result_;}
    const uint64_t rate=__atomic_load_n(new_rate,__ATOMIC_RELAXED);const uint32_t divisor=uint32_t(rate);
    if (!divisor) {result_.assessment=GccPostDivAssessment::SourceArithmeticUnavailable;return result_;}
    const uint32_t div=uint32_t((parent_rate+rate-1u)/uint64_t(divisor)); // Exact source int bits after do_div narrowing.
    uint32_t val=original;bool found=false;
    if (div==2u) {val=1u;found=true;} else if (div==0u) {val=0u;found=true;} // Source includes zero sentinel in num_post_div.
    if (!found && val>uint32_t(INT32_MAX)>>10u) {result_.assessment=GccPostDivAssessment::SourceArithmeticUnavailable;return result_;}
    const uint32_t value=val<<10u,mask=0x3c00u;
    const uint32_t old=OSReadLittleInt32(gcc_.mapped,at);OSSynchronizeIO();const uint32_t next=(old&~mask)|(value&mask);
    if (next!=old) {OSSynchronizeIO();OSWriteLittleInt32(gcc_.mapped,at,next);}result_.update_returned=true;
    result_.assessment=GccPostDivAssessment::SourceSetReturned;result_.source_return_available=true;result_.source_return=0;return result_;
}
}
