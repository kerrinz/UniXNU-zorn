/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7GmuBranchEnable.h"
#include <kern/clock.h>
#include <libkern/OSAtomic.h>
#include <libkern/OSByteOrder.h>
namespace ZornGen7Clock {
namespace {constexpr uint32_t off=1u<<31,status_mask=(7u<<28)|off,on_state=2u<<28;}
GmuBranchEnable::GmuBranchEnable(const ZornGen7RegisterConfig::Region &gpucc,
    const volatile uint64_t *actual_rate,BranchSource source):gpucc_(gpucc),actual_rate_(actual_rate),source_(source){}
bool GmuBranchEnable::fits(uint32_t cbcr) const
{
    const uint32_t word=cbcr/4u;const uintptr_t base=reinterpret_cast<uintptr_t>(gpucc_.mapped);
    if (!base || (base&3u) || word<gpucc_.source_word_origin) return false;
    const size_t at=size_t(word-gpucc_.source_word_origin)*4u;
    return at<=gpucc_.bytes && 4u<=gpucc_.bytes-at && base<=UINTPTR_MAX-at && base+at<=UINTPTR_MAX-3u;
}
uint32_t GmuBranchEnable::read(uint32_t cbcr)
{
    const uint32_t value=OSReadLittleInt32(gpucc_.mapped,size_t(cbcr/4u-gpucc_.source_word_origin)*4u);
    OSSynchronizeIO();++result_.reads_returned;return value;
}
void GmuBranchEnable::write(uint32_t cbcr,uint32_t value)
{
    OSSynchronizeIO();OSWriteLittleInt32(gpucc_.mapped,size_t(cbcr/4u-gpucc_.source_word_origin)*4u,value);
    ++result_.stores_returned;
}
BranchEnableResult GmuBranchEnable::run() {return runImpl(false);}
BranchEnableResult GmuBranchEnable::runUnderActualHeldEnableGate() {return runImpl(true);}
BranchEnableResult GmuBranchEnable::runImpl(bool native_atomic)
{
    if (attempted_) return result_;attempted_=true;
    uint32_t cbcr;
    switch (source_) {
    case BranchSource::MiCodeD9e81e6PineappleCxGmu:cbcr=0x913cu;break;
    case BranchSource::MiCodeD9e81e6PineappleHubAon:cbcr=0x93e8u;break;
    case BranchSource::MiCodeD9e81e6PineappleHubCxInt:cbcr=0x9148u;break;
    case BranchSource::Unknown:return result_;
    }
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    const uint64_t actual_daif=__builtin_arm_rsr64("DAIF");
    if (native_atomic?!(actual_daif&(uint64_t(1)<<7)):(actual_daif&aif)!=0) {
        result_.assessment=BranchAssessment::IrqContextUnavailable;return result_;
    }
    if (!fits(cbcr)) return result_;
    const uint32_t old=read(cbcr);if (!(old&1u)) write(cbcr,old|1u);
    result_.enable_update_returned=true;
    const uintptr_t at=reinterpret_cast<uintptr_t>(actual_rate_);
    if (!at || (at&7u) || at>UINTPTR_MAX-7u) return result_;
    const uint64_t actual_rate=__atomic_load_n(actual_rate_,__ATOMIC_RELAXED);
    if (!actual_rate || actual_rate>uint64_t(INT32_MAX)) return result_;
    uint32_t timeout=3u*(1000000u/uint32_t(actual_rate));if (timeout<200u) timeout=200u;
    for (uint32_t remaining=timeout;remaining>0;--remaining) {
        result_.actual_cbcr=read(cbcr);result_.actual_cbcr_available=true;++result_.poll_reads_returned;
        const uint32_t status=result_.actual_cbcr&status_mask;
        if (!(status&off) || status==on_state) {
            result_.assessment=BranchAssessment::SourceEnableHelperReturned;
            result_.source_return_available=true;result_.source_return=0;return result_;
        }
        delay_for_interval_with_leeway(1,0,1000);++result_.delays_returned;
    }
    result_.assessment=BranchAssessment::ActualHaltNotCleared;
    result_.source_return_available=true;result_.source_return=-16;return result_;
}
}
