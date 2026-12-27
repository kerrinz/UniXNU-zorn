/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7GmuAuxClockBranch.h"
#include <kern/clock.h>
#include <libkern/OSAtomic.h>
#include <libkern/OSByteOrder.h>
namespace ZornGen7Clock {
namespace {
constexpr GmuAuxClockBranchData cxo{0x9144u,uint64_t(1)<<14,true,false,false,"gpu_cc_cxo_clk"};
constexpr GmuAuxClockBranchData axi{0x71154u,0,false,true,true,"gcc_ddrss_gpu_axi_clk"};
}
const GmuAuxClockBranchData *gmuAuxClockBranchData(GccGpuBranchSource source)
{
    if(source==GccGpuBranchSource::MiCodeD9e81e6GpuCxo)return &cxo;
    if(source==GccGpuBranchSource::MiCodeD9e81e6DdrssGpuAxi)return &axi;
    return nullptr;
}
GmuAuxClockBranch::GmuAuxClockBranch(const ZornGen7RegisterConfig::Region &r,GccGpuBranchSource s,
    const volatile uint64_t *rate):controller_(r),source_(s),rate_(rate){}
GccBranchResult GmuAuxClockBranch::run(bool enable)
{
    if(attempted_)return {};attempted_=true;
    if(!(__builtin_arm_rsr64("DAIF")&(uint64_t(1)<<7))) {result_.assessment=GccBranchAssessment::IrqContextUnavailable;return result_;}
    const auto *source=gmuAuxClockBranchData(source_);if(!source || (!enable && source->enable_only))return result_;
    const auto &r=controller_;const uint32_t word=source->byte/4u;const uintptr_t base=reinterpret_cast<uintptr_t>(r.mapped);
    if(!base || (base&3u) || word<r.source_word_origin)return result_;
    const size_t at=size_t(word-r.source_word_origin)*4u;
    if(at>r.bytes || 4u>r.bytes-at || base>UINTPTR_MAX-at || base+at>UINTPTR_MAX-3u)return result_;
    auto read=[&] {const uint32_t v=OSReadLittleInt32(r.mapped,at);OSSynchronizeIO();return v;};
    const uint32_t old=read(),next=enable?(old|1u):(old&~1u);
    if(next!=old){OSSynchronizeIO();OSWriteLittleInt32(r.mapped,at,next);}result_.gate_update_returned=true;
    auto returned=[&] {
        if(enable){result_.assessment=GccBranchAssessment::SourceEnableReturned;result_.source_return_available=true;result_.source_return=0;}
        else {result_.assessment=GccBranchAssessment::SourceDisableVoidReturned;result_.source_void_returned=true;}
        return result_;
    };
    // HALT_SKIP returns before HWCG, rate, status read or delay in clk_branch_wait.
    if(source->skip_halt)return returned();
    const uintptr_t rate_at=reinterpret_cast<uintptr_t>(rate_);
    if(!rate_at || (rate_at&7u) || rate_at>UINTPTR_MAX-7u)return result_;
    const uint64_t rate=__atomic_load_n(rate_,__ATOMIC_RELAXED);
    // The private enable/disable callers both prove actual null parent and
    // num_parents0 via auxBranch(). Source CXO has no parent/recalc rate;
    // cached0 is not a measured XO frequency. Keep the source200us minimum
    // and actual halt/status polling for this parentless branch. Positive
    // rate arithmetic is unchanged;AXI HALT_SKIP already returned above.
    // This explicit Darwin compatibility does not define Linux C divide0.
    if(rate>uint64_t(INT32_MAX))return result_;
    uint32_t timeout=200u;
    if(rate){timeout=3u*(1000000u/uint32_t(rate));if(timeout<200u)timeout=200u;}
    for(uint32_t remaining=timeout;remaining;--remaining) {
        const uint32_t status=read(),masked=status&0xf0000000u;
        if(enable?(!(masked&(1u<<31)) || masked==(2u<<28)):(status&(1u<<31)))return returned();
        delay_for_interval_with_leeway(1,0,1000);result_.delay_returned=true;
    }
    result_.assessment=GccBranchAssessment::ActualHaltNotCleared;
    if(enable){result_.source_return_available=true;result_.source_return=-16;}
    else result_.source_void_returned=true; // Source void disable ignores wait -EBUSY, not a cleared-halt claim.
    return result_;
}
}
