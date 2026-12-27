/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7GmuRcg2.h"
#include <kern/clock.h>
#include <libkern/OSAtomic.h>
#include <libkern/OSByteOrder.h>
namespace ZornGen7Clock {
namespace {
constexpr uint32_t src_mask=7u<<8,mode_mask=3u<<12,hw_ctrl=1u<<20,hid_mask=(1u<<5)-1u;
static_assert(sizeof(uint64_t)==8 && sizeof(size_t)==8,"Actual LP64 source/native field widths");
}
GmuRcg2::GmuRcg2(const ZornGen7RegisterConfig::Region &gpucc,
    const ActualRcgFields &fields,RcgSource source):gpucc_(gpucc),fields_(fields),source_(source){}
bool GmuRcg2::cell(const volatile void *p,size_t width)
{
    const uintptr_t at=reinterpret_cast<uintptr_t>(p);
    return at && !(at&(width-1u)) && at<=UINTPTR_MAX-(width-1u);
}
bool GmuRcg2::fits(uint32_t byte) const
{
    if (byte&3u) return false;
    const uint32_t word=byte/4u;const uintptr_t base=reinterpret_cast<uintptr_t>(gpucc_.mapped);
    if (!base || (base&3u) || word<gpucc_.source_word_origin) return false;
    const size_t at=size_t(word-gpucc_.source_word_origin)*4u;
    return at<=gpucc_.bytes && 4u<=gpucc_.bytes-at && base<=UINTPTR_MAX-at && base+at<=UINTPTR_MAX-3u;
}
uint32_t GmuRcg2::read(uint32_t byte)
{
    const uint32_t value=OSReadLittleInt32(gpucc_.mapped,size_t(byte/4u-gpucc_.source_word_origin)*4u);
    OSSynchronizeIO();++result_.reads_returned;return value;
}
void GmuRcg2::write(uint32_t byte,uint32_t value)
{
    OSSynchronizeIO();OSWriteLittleInt32(gpucc_.mapped,size_t(byte/4u-gpucc_.source_word_origin)*4u,value);
    ++result_.stores_returned;
}
RcgResult GmuRcg2::run()
{
    if (attempted_) return result_;attempted_=true;
    if (!rcgSourceData(source_)) return result_;
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    if ((__builtin_arm_rsr64("DAIF")&aif)!=0) {
        result_.assessment=RcgAssessment::IrqContextUnavailable;return result_;
    }
    const auto &f=fields_;
    if (!cell(f.actual_determined_request_rate,8) || !cell(f.actual_prepared,1) ||
        !cell(f.actual_current_frequency,8)) return result_;
    const uint64_t requested=__atomic_load_n(f.actual_determined_request_rate,__ATOMIC_RELAXED);
    return apply(requested,__atomic_load_n(f.actual_prepared,__ATOMIC_RELAXED));
}
RcgResult GmuRcg2::runFromActualCcf(IORecursiveLock *gate,const volatile uint64_t *new_rate,const volatile uint32_t *prepare_count)
{
    if (attempted_ || !gate || !IORecursiveLockHaveLock(gate)) return {};attempted_=true;
    if (!rcgSourceData(source_) || !cell(new_rate,8) || !cell(prepare_count,4) || !cell(fields_.actual_current_frequency,8)) return result_;
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    if ((__builtin_arm_rsr64("DAIF")&aif)!=0) {result_.assessment=RcgAssessment::IrqContextUnavailable;return result_;}
    return apply(__atomic_load_n(new_rate,__ATOMIC_RELAXED),__atomic_load_n(prepare_count,__ATOMIC_RELAXED)!=0);
}
RcgResult GmuRcg2::apply(uint64_t requested,bool prepared)
{
    const auto &f=fields_;const auto *source=rcgSourceData(source_);if (!source) return result_;
    const uint32_t cmd=source->cmd,cfg=cmd+4u;
    const RcgRateRow *row=&source->rates[source->rate_count-1u];
    for (size_t i=0;i<source->rate_count;++i) if (requested<=source->rates[i].frequency) {row=&source->rates[i];break;}
    if (!prepared) {
        __atomic_store_n(f.actual_current_frequency,requested,__ATOMIC_RELAXED);
        result_.current_store_returned=true;
        result_.assessment=RcgAssessment::SourceDeferredWhileUnprepared;
        result_.source_return_available=true;result_.source_return=0;return result_;
    }
    if (!cell(f.actual_configured_frequency,8) ||
        f.actual_current_frequency==f.actual_configured_frequency || !fits(cmd) || !fits(cfg)) return result_;
    uint32_t parent=0;bool found=false;
    for (size_t i=0;i<source->parent_count;++i) if (source->parents[i].source==row->source) {parent=source->parents[i].config;found=true;break;}
    if (!found) return result_; // Source table invariant,never guessed fallback parent.
    uint32_t value=read(cfg);
    value&=~(hid_mask|src_mask|mode_mask|hw_ctrl);
    value|=row->pre_div|(parent<<8)|hw_ctrl;
    write(cfg,value); // Source CFG write is unconditional;no M/N/D in MND0.
    __atomic_store_n(f.actual_configured_frequency,uint64_t(row->frequency),__ATOMIC_RELAXED);
    result_.configured_store_returned=true;
    const uint32_t command=read(cmd);
    if (!(command&1u)) write(cmd,command|1u); // Real update_bits,not force-write.
    const uint64_t current=__atomic_load_n(f.actual_current_frequency,__ATOMIC_RELAXED);
    const uint64_t configured=__atomic_load_n(f.actual_configured_frequency,__ATOMIC_RELAXED);
    uint32_t timeout=0;
    if (current) timeout+=uint32_t(3u*(1000000u/current));
    if (configured) timeout+=uint32_t(3u*(1000000u/configured));
    if (timeout<500u) timeout=500u;
    for (uint32_t left=timeout;left>0;--left) {
        result_.actual_command=read(cmd);result_.actual_command_available=true;++result_.poll_reads_returned;
        if (!(result_.actual_command&1u)) {
            __atomic_store_n(f.actual_current_frequency,requested,__ATOMIC_RELAXED);
            result_.current_store_returned=true;
            result_.assessment=RcgAssessment::ActualUpdateBitCleared;
            result_.source_return_available=true;result_.source_return=0;return result_;
        }
        delay_for_interval_with_leeway(1,0,1000);++result_.delays_returned;
    }
    result_.assessment=RcgAssessment::ActualUpdateBitNotCleared;
    result_.source_return_available=true;result_.source_return=-16; // exact source -EBUSY
    return result_;
}
}
