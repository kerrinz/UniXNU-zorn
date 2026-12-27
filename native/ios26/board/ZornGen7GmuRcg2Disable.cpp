/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7GmuRcg2Disable.h"
#include <kern/clock.h>
#include <libkern/OSAtomic.h>
#include <libkern/OSByteOrder.h>
namespace ZornGen7Clock {
namespace {constexpr uint32_t root_en=1u<<1,root_off=1u<<31,hid_mask=31u,src_mask=7u<<8,mode_mask=3u<<12,hw_ctrl=1u<<20;}
GmuRcg2Disable::GmuRcg2Disable(const ZornGen7RegisterConfig::Region &r,const ActualRcgEnableFields &f,RcgSource source):gpucc_(r),fields_(f),source_(source){}
bool GmuRcg2Disable::cell(const volatile void *p,size_t width)
{const uintptr_t at=reinterpret_cast<uintptr_t>(p);return at && !(at&(width-1u)) && at<=UINTPTR_MAX-(width-1u);}
bool GmuRcg2Disable::fits(uint32_t byte) const
{if (byte&3u) return false;const uint32_t word=byte/4u;const uintptr_t base=reinterpret_cast<uintptr_t>(gpucc_.mapped);if (!base || (base&3u) || word<gpucc_.source_word_origin) return false;const size_t at=size_t(word-gpucc_.source_word_origin)*4u;return at<=gpucc_.bytes && 4u<=gpucc_.bytes-at && base<=UINTPTR_MAX-at && base+at<=UINTPTR_MAX-3u;}
uint32_t GmuRcg2Disable::read(uint32_t byte)
{const uint32_t value=OSReadLittleInt32(gpucc_.mapped,size_t(byte/4u-gpucc_.source_word_origin)*4u);OSSynchronizeIO();return value;}
void GmuRcg2Disable::write(uint32_t byte,uint32_t value)
{OSSynchronizeIO();OSWriteLittleInt32(gpucc_.mapped,size_t(byte/4u-gpucc_.source_word_origin)*4u,value);}
void GmuRcg2Disable::update(uint32_t byte,uint32_t mask,uint32_t value)
{const uint32_t old=read(byte),next=(old&~mask)|(value&mask);if (next!=old) write(byte,next);}
RcgDisableResult GmuRcg2Disable::disableActual() {return run(false);}
RcgDisableResult GmuRcg2Disable::disableUnderActualHeldEnableGate() {return run(true);}
RcgDisableResult GmuRcg2Disable::run(bool native_atomic)
{
    if (attempted_) return {};attempted_=true;constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);const uint64_t actual=__builtin_arm_rsr64("DAIF");
    if (native_atomic?!(actual&(uint64_t(1)<<7)):(actual&aif)!=0) {result_.assessment=RcgDisableAssessment::IrqContextUnavailable;return result_;}
    const auto *source=rcgSourceData(source_);if (!source) return result_;const uint32_t cmd=source->cmd,cfg=cmd+4u;
    const auto &f=fields_;if ( !cell(f.actual_current_frequency,8) || !cell(f.actual_configured_frequency,8) || f.actual_current_frequency==f.actual_configured_frequency || !fits(cmd) || !fits(cfg)) return result_;
    update(cmd,root_en,root_en);
    for (uint32_t left=500;left;--left) {if (!(read(cmd)&root_off)) {result_.actual_root_on_observed=true;break;}delay_for_interval_with_leeway(1,0,1000);}
    if (!result_.actual_root_on_observed) {result_.assessment=RcgDisableAssessment::ActualForceRootNotObserved;return result_;}
    uint32_t value=read(cfg);value&=~(hid_mask|src_mask|mode_mask|hw_ctrl);value|=1u|hw_ctrl;write(cfg,value);
    __atomic_store_n(f.actual_configured_frequency,uint64_t(19200000u),__ATOMIC_RELAXED);result_.configured_store_returned=true;
    update(cmd,1u,1u);const uint64_t current=__atomic_load_n(f.actual_current_frequency,__ATOMIC_RELAXED),configured=__atomic_load_n(f.actual_configured_frequency,__ATOMIC_RELAXED);
    uint32_t timeout=0;if (current) timeout+=uint32_t(3u*(1000000u/current));if (configured) timeout+=uint32_t(3u*(1000000u/configured));if (timeout<500u) timeout=500u;
    for (uint32_t left=timeout;left;--left) {
        if (!(read(cmd)&1u)) {update(cmd,root_en,0u);result_.force_clear_returned=true;result_.assessment=RcgDisableAssessment::SourceVoidReturned;result_.source_void_returned=true;return result_;}
        delay_for_interval_with_leeway(1,0,1000);
    }
    result_.assessment=RcgDisableAssessment::ActualConfigurationNotUpdated;result_.lower_return_available=true;result_.lower_return=-16;return result_;
}
}
