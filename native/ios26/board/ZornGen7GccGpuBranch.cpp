/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7GccGpuBranch.h"
#include <kern/clock.h>
#include <libkern/OSAtomic.h>
#include <libkern/OSByteOrder.h>
namespace ZornGen7Clock {
namespace {
constexpr uint64_t dont_hold_state=uint64_t(1)<<14;
constexpr uint64_t set_rate_parent=uint64_t(1)<<2;
constexpr SmmuClockBranchData gpu_memnoc{0x71010u,1u<<1,dont_hold_state,0,true};
constexpr SmmuClockBranchData gpu_snoc_dvm{0x71018u,0,dont_hold_state,0,false};
constexpr SmmuClockBranchData gpu_ahb{0x911cu,0,set_rate_parent,1,false};
constexpr SmmuClockBranchData hlos1_smmu_vote{0x7000u,0,0,0,true};
}

const SmmuClockBranchData *smmuClockBranchData(GccGpuBranchSource source)
{
    switch (source) {
    case GccGpuBranchSource::MiCodeD9e81e6GpuMemnoc:return &gpu_memnoc;
    case GccGpuBranchSource::MiCodeD9e81e6GpuSnocDvm:return &gpu_snoc_dvm;
    case GccGpuBranchSource::MiCodeD9e81e6GpuAhb:return &gpu_ahb;
    case GccGpuBranchSource::MiCodeD9e81e6Hlos1SmmuVote:return &hlos1_smmu_vote;
    default:return nullptr;
    }
}

GccGpuBranch::GccGpuBranch(const ZornGen7RegisterConfig::Region &r,GccGpuBranchSource source):gcc_(r),source_(source){}
GccBranchResult GccGpuBranch::enableUnderActualHeldGate() {return run(true,nullptr);}
GccBranchResult GccGpuBranch::enableUnderActualHeldGate(const volatile uint64_t *rate) {return run(true,rate);}
GccBranchResult GccGpuBranch::disableUnderActualHeldGate() {return run(false,nullptr);}
GccBranchResult GccGpuBranch::run(bool enable,const volatile uint64_t *actual_core_rate)
{
    if (attempted_) return {};attempted_=true;
    if (!(__builtin_arm_rsr64("DAIF")&(uint64_t(1)<<7))) {result_.assessment=GccBranchAssessment::IrqContextUnavailable;return result_;}
    const auto *data=smmuClockBranchData(source_);
    uint32_t byte=0x52000u,mask;
    if (data) {byte=data->byte;mask=1u;}
    else if (source_==GccGpuBranchSource::MiCodeD9e81e6Gpll0Main) mask=1u<<15;
    else if (source_==GccGpuBranchSource::MiCodeD9e81e6Gpll0Div) mask=1u<<16;
    else return result_;
    const uint32_t word=byte/4u;const uintptr_t base=reinterpret_cast<uintptr_t>(gcc_.mapped);
    if (!base || (base&3u) || word<gcc_.source_word_origin) return result_;const size_t at=size_t(word-gcc_.source_word_origin)*4u;
    if (at>gcc_.bytes || 4u>gcc_.bytes-at || base>UINTPTR_MAX-at || base+at>UINTPTR_MAX-3u) return result_;
    auto read=[&] {
        const uint32_t value=OSReadLittleInt32(gcc_.mapped,at);
        OSSynchronizeIO();
        return value;
    };
    const uint32_t old=read();const uint32_t next=enable?(old|mask):(old&~mask);
    if (next!=old) {OSSynchronizeIO();OSWriteLittleInt32(gcc_.mapped,at,next);}result_.gate_update_returned=true;

    if (!data || !data->hwcg_mask || !(read()&data->hwcg_mask)) {
        if (!data || !data->voted || !enable) {
            delay_for_interval_with_leeway(10,0,1000);
            result_.delay_returned=true;
        } else {
            const uintptr_t rate_at=reinterpret_cast<uintptr_t>(actual_core_rate);
            if (!rate_at || (rate_at&7u) || rate_at>UINTPTR_MAX-7u) return result_;
            const uint64_t rate=__atomic_load_n(actual_core_rate,__ATOMIC_RELAXED);
            if (rate>uint64_t(INT32_MAX) || (!rate && data->parent_count)) return result_;
            // Exact parentless vote branches have no frequency provider and
            // keep their real cached0. Darwin compatibility uses the original
            // poll minimum for that case;no fake rate or skipped halt check.
            uint32_t timeout=200u;
            if (rate) {timeout=3u*(1000000u/uint32_t(rate));if(timeout<200u)timeout=200u;}
            for (;;) {
                const uint32_t status=read()&(0xfu<<28);
                if (!(status&(1u<<31)) || status==(2u<<28)) break;
                delay_for_interval_with_leeway(1,0,1000);
                result_.delay_returned=true;
                if (--timeout==0) {
                    result_.assessment=GccBranchAssessment::ActualHaltNotCleared;
                    result_.source_return_available=true;
                    result_.source_return=-16;
                    return result_;
                }
            }
        }
    }
    if (enable) {result_.assessment=GccBranchAssessment::SourceEnableReturned;result_.source_return_available=true;result_.source_return=0;}
    else {result_.assessment=GccBranchAssessment::SourceDisableVoidReturned;result_.source_void_returned=true;}
    return result_;
}
}
