/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7GmuRcg2Enable.h"
#include <kern/clock.h>
#include <libkern/OSAtomic.h>
#include <libkern/OSByteOrder.h>
namespace ZornGen7Clock {
namespace {
constexpr uint32_t root_en=1u<<1,root_off=1u<<31;
constexpr uint32_t src_mask=7u<<8,mode_mask=3u<<12,hw_ctrl=1u<<20,hid_mask=(1u<<5)-1u;
}
GmuRcg2Enable::GmuRcg2Enable(const ZornGen7RegisterConfig::Region &gpucc,
    const ActualRcgEnableFields &fields,RcgSource source):gpucc_(gpucc),fields_(fields),source_(source){}
bool GmuRcg2Enable::cell(const volatile void *p,size_t width)
{const uintptr_t at=reinterpret_cast<uintptr_t>(p);return at && !(at&(width-1u)) && at<=UINTPTR_MAX-(width-1u);}
bool GmuRcg2Enable::fits(uint32_t byte) const
{
    if (byte&3u) return false;
    const uint32_t word=byte/4u;const uintptr_t base=reinterpret_cast<uintptr_t>(gpucc_.mapped);
    if (!base || (base&3u) || word<gpucc_.source_word_origin) return false;
    const size_t at=size_t(word-gpucc_.source_word_origin)*4u;
    return at<=gpucc_.bytes && 4u<=gpucc_.bytes-at && base<=UINTPTR_MAX-at && base+at<=UINTPTR_MAX-3u;
}
uint32_t GmuRcg2Enable::read(uint32_t byte)
{const uint32_t value=OSReadLittleInt32(gpucc_.mapped,size_t(byte/4u-gpucc_.source_word_origin)*4u);OSSynchronizeIO();return value;}
void GmuRcg2Enable::write(uint32_t byte,uint32_t value)
{OSSynchronizeIO();OSWriteLittleInt32(gpucc_.mapped,size_t(byte/4u-gpucc_.source_word_origin)*4u,value);}
void GmuRcg2Enable::update(uint32_t byte,uint32_t mask,uint32_t value)
{const uint32_t old=read(byte),next=(old&~mask)|(value&mask);if (next!=old) write(byte,next);}
RcgEnableResult GmuRcg2Enable::run() {return runImpl(false);}
RcgEnableResult GmuRcg2Enable::runUnderActualHeldEnableGate() {return runImpl(true);}
RcgEnableResult GmuRcg2Enable::runImpl(bool native_atomic)
{
    if (attempted_) return result_;attempted_=true;
    const auto *source=rcgSourceData(source_);if (!source) return result_;
    const uint32_t cmd=source->cmd,cfg=cmd+4u;
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    const uint64_t actual_daif=__builtin_arm_rsr64("DAIF");
    if (native_atomic?!(actual_daif&(uint64_t(1)<<7)):(actual_daif&aif)!=0) {result_.assessment=RcgEnableAssessment::IrqContextUnavailable;return result_;}
    const auto &f=fields_;
    if (!cell(f.actual_current_frequency,8) || !cell(f.actual_configured_frequency,8) ||
        f.actual_current_frequency==f.actual_configured_frequency || !fits(cmd) || !fits(cfg)) return result_;
    const uint64_t rate=__atomic_load_n(f.actual_current_frequency,__ATOMIC_RELAXED);
    const RcgRateRow *row=&source->rates[source->rate_count-1u];for (size_t i=0;i<source->rate_count;++i) if (rate<=source->rates[i].frequency) {row=&source->rates[i];break;}
    if (rate==rcg_cxo.frequency) row=&rcg_cxo;
    uint32_t parent=0;bool found=false;
    for (size_t i=0;i<source->parent_count;++i) if (source->parents[i].source==row->source) {parent=source->parents[i].config;found=true;break;}
    if (!found) return result_; // Actual source table invariant,not a fallback route.
    update(cmd,root_en,root_en);result_.force_update_returned=true;
    for (uint32_t left=500;left>0;--left) {
        result_.actual_command=read(cmd);result_.actual_command_available=true;
        if (!(result_.actual_command&root_off)) {result_.actual_root_on_observed=true;break;}
        delay_for_interval_with_leeway(1,0,1000);
    }
    if (!result_.actual_root_on_observed) {
        result_.assessment=RcgEnableAssessment::ActualForceRootNotObserved;return result_; // No invented outer errno/0.
    }
    uint32_t value=read(cfg);value&=~(hid_mask|src_mask|mode_mask|hw_ctrl);
    value|=row->pre_div|(parent<<8)|hw_ctrl;write(cfg,value);
    __atomic_store_n(f.actual_configured_frequency,uint64_t(row->frequency),__ATOMIC_RELAXED);
    result_.configured_store_returned=true;
    update(cmd,1u,1u);
    const uint64_t current=__atomic_load_n(f.actual_current_frequency,__ATOMIC_RELAXED);
    const uint64_t configured=__atomic_load_n(f.actual_configured_frequency,__ATOMIC_RELAXED);
    uint32_t timeout=0;if (current) timeout+=uint32_t(3u*(1000000u/current));
    if (configured) timeout+=uint32_t(3u*(1000000u/configured));if (timeout<500u) timeout=500u;
    for (uint32_t left=timeout;left>0;--left) {
        result_.actual_command=read(cmd);result_.actual_command_available=true;
        if (!(result_.actual_command&1u)) {
            update(cmd,root_en,0u);result_.force_clear_returned=true;
            result_.assessment=RcgEnableAssessment::SourceForwardEnableReturned;
            result_.source_return_available=true;result_.source_return=0;return result_;
        }
        delay_for_interval_with_leeway(1,0,1000);
    }
    result_.assessment=RcgEnableAssessment::ActualConfigurationNotUpdated;
    result_.source_return_available=true;result_.source_return=-16;return result_; // Approved retain,not Linux post-error force clear.
}
}
