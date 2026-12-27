/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7NativeClockRecalc.h"
#include <libkern/OSAtomic.h>
#include <libkern/OSByteOrder.h>
namespace ZornGen7Clock {
namespace {
uint64_t sourceFraction(uint64_t rate,uint32_t denominator)
{const uint64_t quotient=rate/denominator,remainder=rate%denominator;return quotient*2u+(remainder*2u)/denominator;}
}
NativeClockRecalc::NativeClockRecalc(const ActualClockRecalcFields &fields,NativeRateOps ops):fields_(fields),ops_(ops){}
bool NativeClockRecalc::cell(const volatile void *p,size_t width)
{const uintptr_t at=reinterpret_cast<uintptr_t>(p);return at && !(at&(width-1u)) && at<=UINTPTR_MAX-(width-1u);}
bool NativeClockRecalc::fits(uint32_t byte) const
{
    if (byte&3u) return false;const auto &r=fields_.gpucc;
    const uint32_t word=byte/4u;const uintptr_t base=reinterpret_cast<uintptr_t>(r.mapped);
    if (!base || (base&3u) || word<r.source_word_origin) return false;
    const size_t at=size_t(word-r.source_word_origin)*4u;
    return at<=r.bytes && 4u<=r.bytes-at && base<=UINTPTR_MAX-at && base+at<=UINTPTR_MAX-3u;
}
uint32_t NativeClockRecalc::read(uint32_t byte) const
{const auto &r=fields_.gpucc;const uint32_t value=OSReadLittleInt32(r.mapped,size_t(byte/4u-r.source_word_origin)*4u);OSSynchronizeIO();return value;}
ClockRecalcResult NativeClockRecalc::recalcWithActualHeldGate(IORecursiveLock *gate,uint64_t parent_rate)
{
    ClockRecalcResult out{};const auto &f=fields_;if (!gate || f.prepare_gate!=gate || !IORecursiveLockHaveLock(gate)) return out;
    auto value=[&](uint64_t rate,ClockRecalcAssessment assessment) {out.source_value_available=true;out.source_value=rate;out.assessment=assessment;return out;};
    if (ops_==NativeRateOps::Unknown) return out;
    if (ops_==NativeRateOps::MiCodePineappleCxGmuAon || ops_==NativeRateOps::MiCodePineappleHubAon || ops_==NativeRateOps::MiCodePineappleHubCxInt || ops_==NativeRateOps::MiCodeGccGpuGpll0Main || ops_==NativeRateOps::MiCodeGccGpuGpll0Div || ops_==NativeRateOps::MiCodeGpuSmmuBranch2 || ops_==NativeRateOps::MiCodePineappleCxoBranch2 || ops_==NativeRateOps::MiCodeGccDdrssGpuAxiAon) return value(parent_rate,ClockRecalcAssessment::SourcePassthroughValue);
    if (!cell(f.rpm_enabled,1)) return out;
    if (__atomic_load_n(f.rpm_enabled,__ATOMIC_RELAXED)) {out.assessment=ClockRecalcAssessment::NeedsActualRuntimePm;return out;}
    if(ops_==NativeRateOps::MiCodePineappleXoPadRpmh || ops_==NativeRateOps::MiCodePineappleBiTcxoFactor)
        return value(parent_rate/2u,ClockRecalcAssessment::SourceXoDividedValue); // Two distinct source div2 stages; never a supplied fixed19.2MHz clock.
    if (ops_==NativeRateOps::MiCodeGccGpll0PostDiv) {
        if (!fits(0x18u)) return out;const uint32_t val=(read(0x18u)>>10u)&15u;
        if (!val) return out; // Fabia num_post_div includes {0,0}:source division undefined,not invented parent/2/errno.
        const uint32_t div=val==1u?2u:1u; // Exact first matching {1,2},otherwise initial default1.
        return value(parent_rate/uint64_t(div),ClockRecalcAssessment::SourceGccPostDividerRegisterValue);
    }
    if (ops_==NativeRateOps::MiCodePineappleHubReadOnlyDiv) {
        if (!fits(0x942cu)) return out;const uint32_t div=(read(0x942cu)&15u)+1u;
        return value((parent_rate+uint64_t(div-1u))/uint64_t(div),ClockRecalcAssessment::SourceHubDividerRegisterValue);
    }
    if (ops_==NativeRateOps::MiCodeRegisteredFixedRate) {
        if (!cell(f.fixed_rate,8)) return out;return value(__atomic_load_n(f.fixed_rate,__ATOMIC_RELAXED),ClockRecalcAssessment::SourceFixedValue);
    }
    if ((ops_==NativeRateOps::MiCodePineapplePll1LucidOle || ops_==NativeRateOps::MiCodePineapplePll0LucidOle) || (ops_==NativeRateOps::MiCodeGccFixedGpll0 || nativeAoFixedPll(ops_))) {
        const uint32_t base=nativePllBase(ops_);
        if (!fits(base+0x10u) || !fits(base+0x14u)) return out;
        const uint32_t l=read(base+0x10u)&0xffffu,alpha=read(base+0x14u);
        const uint64_t raw=parent_rate*uint64_t(l)+((parent_rate*uint64_t(alpha))>>16u);
        return value(((raw+999u)/1000u)*1000u,ClockRecalcAssessment::SourcePllRegisterValue);
    }
    if (!nativeRcg(ops_)) return out;
    const auto *source=rcgSourceData(nativeRcgSource(ops_));
    if (!source || !fits(source->cmd+4u)) return out;
    const uint32_t cfg=read(source->cmd+4u),src=(cfg>>8u)&7u;
    if (!cell(f.prepare_count,4)) return out;
    const bool prepared=__atomic_load_n(f.prepare_count,__ATOMIC_RELAXED)!=0;bool safe_cache=!prepared;
    if (prepared) {
        if (!fits(source->cmd)) return out;
        safe_cache=(read(source->cmd)&(1u<<31))!=0; // Actual clk_core_is_enabled source callback,not enable_count substitute.
    }
    if (safe_cache && !src) {
        if (!cell(f.rcg_current_frequency,8)) return out;
        uint64_t current=__atomic_load_n(f.rcg_current_frequency,__ATOMIC_RELAXED);
        if (!current) {
            current=19200000u;__atomic_store_n(f.rcg_current_frequency,current,__ATOMIC_RELAXED);
            out.current_frequency_store_returned=true;out.source_cxo_software_fallback=true;
        }
        return value(__atomic_load_n(f.rcg_current_frequency,__ATOMIC_RELAXED),ClockRecalcAssessment::SourceRcgSafeCachedValue);
    }
    uint32_t divider;
    if (!src) {
        if (!cell(f.rcg_current_frequency,8)) return out;
        const uint64_t current=__atomic_load_n(f.rcg_current_frequency,__ATOMIC_RELAXED);
        const RcgRateRow *row=&source->rates[source->rate_count-1u];for (size_t i=0;i<source->rate_count;++i) if (current<=source->rates[i].frequency) {row=&source->rates[i];break;}
        divider=row->pre_div;
    } else divider=cfg&31u;
    const uint64_t recalculated=divider?sourceFraction(parent_rate,divider+1u):parent_rate;
    if (!cell(f.rcg_current_frequency,8)) return out;
    if (!__atomic_load_n(f.rcg_current_frequency,__ATOMIC_RELAXED)) {
        __atomic_store_n(f.rcg_current_frequency,recalculated,__ATOMIC_RELAXED);out.current_frequency_store_returned=true;
    }
    return value(recalculated,ClockRecalcAssessment::SourceRcgRegisterValue);
}
ClockRecalcResult NativeClockRecalc::recalcActual(uint64_t parent_rate)
{
    ClockRecalcResult out{};constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    if ((__builtin_arm_rsr64("DAIF")&aif)!=0) {out.assessment=ClockRecalcAssessment::IrqContextUnavailable;return out;}
    if (!fields_.prepare_gate) return out;
    IORecursiveLockLock(fields_.prepare_gate);out=recalcWithActualHeldGate(fields_.prepare_gate,parent_rate);IORecursiveLockUnlock(fields_.prepare_gate);return out;
}
static_assert(sizeof(unsigned long)==8,"Actual source/native LP64 recalc width");
}
