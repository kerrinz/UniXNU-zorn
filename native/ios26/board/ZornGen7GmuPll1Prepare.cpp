/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7GmuPll1Prepare.h"
#include <libkern/OSAtomic.h>
#include <libkern/OSByteOrder.h>
namespace ZornGen7Clock {
namespace {
struct PllRegisters {
    uint32_t mode,opmode,l_val,alpha,user_ctl,user_ctl_u,config_ctl,config_ctl_u,config_ctl_u1,test_ctl,test_ctl_u,test_ctl_u1,test_ctl_u2;
    explicit PllRegisters(PllEnableSource source) {
        const uint32_t base=source==PllEnableSource::MiCodeD9e81e6PineapplePll0?0u:0x1000u;
        mode=base;opmode=base+4u;l_val=base+0x10u;alpha=base+0x14u;user_ctl=base+0x18u;user_ctl_u=base+0x1cu;
        config_ctl=base+0x20u;config_ctl_u=base+0x24u;config_ctl_u1=base+0x28u;
        test_ctl=base+0x2cu;test_ctl_u=base+0x30u;test_ctl_u1=base+0x34u;test_ctl_u2=base+0x38u;
    }
};
constexpr uint32_t reset_n=1u<<2,pcal_not_done=1u<<8,vote_run=1u<<25;
constexpr uint8_t enable_in_prepare=1u<<6,disable_to_off=1u<<5;
}
GmuPll1Prepare::GmuPll1Prepare(const ZornGen7RegisterConfig::Region &gpucc,
    const ActualPll1VoteFields &vote,const ActualPll1PrepareFields &fields,
    const ZornGen7Rpmh::ActualClockVddFields &vdd,PllEnableSource source):gpucc_(gpucc),vote_(vote),
    fields_(fields),vdd_(vdd),source_(source),enable_(gpucc_,vote_,source_){}
bool GmuPll1Prepare::cell(const volatile void *p,size_t width)
{const uintptr_t at=reinterpret_cast<uintptr_t>(p);return at && !(at&(width-1u)) && at<=UINTPTR_MAX-(width-1u);}
bool GmuPll1Prepare::fits(uint32_t byte) const
{
    if (byte&3u) return false;
    const uint32_t word=byte/4u;const uintptr_t base=reinterpret_cast<uintptr_t>(gpucc_.mapped);
    if (!base || (base&3u) || word<gpucc_.source_word_origin) return false;
    const size_t at=size_t(word-gpucc_.source_word_origin)*4u;
    return at<=gpucc_.bytes && 4u<=gpucc_.bytes-at && base<=UINTPTR_MAX-at && base+at<=UINTPTR_MAX-3u;
}
uint32_t GmuPll1Prepare::read(uint32_t byte)
{const uint32_t value=OSReadLittleInt32(gpucc_.mapped,size_t(byte/4u-gpucc_.source_word_origin)*4u);OSSynchronizeIO();return value;}
void GmuPll1Prepare::write(uint32_t byte,uint32_t value)
{OSSynchronizeIO();OSWriteLittleInt32(gpucc_.mapped,size_t(byte/4u-gpucc_.source_word_origin)*4u,value);}
void GmuPll1Prepare::update(uint32_t byte,uint32_t mask,uint32_t value)
{const uint32_t old=read(byte),next=(old&~mask)|(value&mask);if (next!=old) write(byte,next);}
void GmuPll1Prepare::returned(int32_t raw)
{result_.assessment=PllPrepareAssessment::SourceReturned;result_.source_return_available=true;result_.source_return=raw;}
bool GmuPll1Prepare::configureActual(const NativePll1Configuration &config)
{
    const PllRegisters r(source_);
    if (!fits(r.user_ctl) || !fits(r.mode) || !fits(r.opmode) || !fits(r.l_val)) return false;
    update(r.user_ctl,7u,7u);
    const uint32_t actual_mode=read(r.mode),actual_opmode=read(r.opmode);
    if ((actual_opmode&1u) && (actual_mode&1u)) {returned(1);return false;} // Exact source ret=trion_is_enabled;if(ret)return ret.
    if (read(r.l_val)&0xffffu) return true;
    if (config.l) update(r.l_val,0xffffu,config.l);
    if (config.cal_l_ringosc) {
        update(r.l_val,0x00ff0000u,config.cal_l<<16u);
        update(r.l_val,0xff000000u,config.cal_l_ringosc<<24u);
    } else if (config.cal_l) update(r.l_val,0xffff0000u,config.cal_l<<16u);
    else write(r.mode,0x44u<<16u); // OLE PLL_OFF_CAL_L_VAL omitted -> source zero offset,NOT guessed register.
    auto store=[&](uint32_t at,uint32_t value) {if (!value) return true;if (!fits(at)) return false;write(at,value);return true;};
    if (!store(r.alpha,config.alpha) || !store(r.config_ctl,config.config_ctl_val) ||
        !store(r.config_ctl_u,config.config_ctl_hi_val) || !store(r.config_ctl_u1,config.config_ctl_hi1_val)) return false;
    if (config.user_ctl_val) write(r.user_ctl,config.user_ctl_val|7u);
    if (!store(r.user_ctl_u,config.user_ctl_hi_val) || !store(r.test_ctl,config.test_ctl_val) ||
        !store(r.test_ctl_u,config.test_ctl_hi_val) || !store(r.test_ctl_u1,config.test_ctl_hi1_val) ||
        !store(r.test_ctl_u2,config.test_ctl_hi2_val)) return false;
    update(r.mode,1u,0u);write(r.opmode,0u);OSSynchronizeIO();update(r.mode,reset_n,reset_n);
    return true; // Actual native stores returned;no supplied regmap errno/hardware guarantee.
}
bool GmuPll1Prepare::standbyActual(uint8_t flags)
{
    const PllRegisters r(source_);
    if (!fits(r.user_ctl) || !fits(r.mode)) return false;
    if (read(r.user_ctl)&vote_run) {
        if (!cell(vote_.actual_enable_register,4) || !cell(vote_.actual_enable_mask,4) ||
            !cell(vote_.actual_enable_is_inverted,1)) {
            result_.assessment=PllPrepareAssessment::NeedsActualStandbyVoteFields;return false;
        }
        const uint32_t at=__atomic_load_n(vote_.actual_enable_register,__ATOMIC_RELAXED);
        const uint32_t mask=__atomic_load_n(vote_.actual_enable_mask,__ATOMIC_RELAXED);
        const bool inverted=__atomic_load_n(vote_.actual_enable_is_inverted,__ATOMIC_RELAXED);
        if (!fits(at)) return false;
        update(at,mask,inverted?mask:0u);
    } else {
        if (!fits(r.opmode)) return false;
        update(r.mode,1u,0u);write(r.opmode,0u);
        if (flags&disable_to_off) update(r.mode,reset_n,0u); // Normal pinned prepare(reset=false),NOT error cleanup.
    }
    result_.normal_standby_returned=true;return true;
}
PllPrepareResult GmuPll1Prepare::prepareActual() {return prepareImpl(nullptr);}
PllPrepareResult GmuPll1Prepare::prepareWithActualHeldGate(IORecursiveLock *gate)
{if (!gate || gate!=vdd_.fields_.ccf_prepare_lock || !IORecursiveLockHaveLock(gate)) return {};return prepareImpl(gate);}
PllPrepareResult GmuPll1Prepare::prepareImpl(IORecursiveLock *held_gate)
{
    const PllRegisters r(source_);
    if (attempted_) return result_;attempted_=true;
    if (source_!=PllEnableSource::MiCodeD9e81e6PineapplePll1 && source_!=PllEnableSource::MiCodeD9e81e6PineapplePll0) return result_;
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    if ((__builtin_arm_rsr64("DAIF")&aif)!=0) {result_.assessment=PllPrepareAssessment::IrqContextUnavailable;return result_;}
    result_.vdd=held_gate?vdd_.prepareWithActualHeldGate(held_gate):vdd_.prepareFromActualCcfState();
    if (!result_.vdd.forward_return_available) {result_.assessment=PllPrepareAssessment::NativeVddUnavailable;return result_;}
    if (result_.vdd.forward_return) {returned(result_.vdd.forward_return);return result_;}
    if (!fits(r.mode) || !cell(fields_.flags,1)) return result_;
    const uint32_t actual_mode=read(r.mode);const uint8_t flags=__atomic_load_n(fields_.flags,__ATOMIC_RELAXED);
    if (!(actual_mode&pcal_not_done) && !(flags&enable_in_prepare)) {returned(0);return result_;}
    if (!cell(fields_.config,8)) {result_.assessment=PllPrepareAssessment::NeedsActualConfig;return result_;}
    const auto *config=*fields_.config;
    if (config) {
        if (!cell(config,alignof(NativePll1Configuration)) || !fits(r.l_val)) return result_;
        if (!(read(r.l_val)&0xffff0000u)) {
            result_.configuration_called=true;
            if (!configureActual(*config)) return result_;
        }
    }
    if (!cell(fields_.parent_hw,8)) {result_.assessment=PllPrepareAssessment::NeedsActualParentState;return result_;}
    const auto *parent=*fields_.parent_hw;
    if (!parent) {returned(-22);return result_;}
    if (!cell(parent,alignof(ActualPll1ParentRateFields)) || !cell(parent->core_num_parents,1)) {
        result_.assessment=PllPrepareAssessment::NeedsActualParentState;return result_;
    }
    uint64_t prate;
    if (__atomic_load_n(parent->core_num_parents,__ATOMIC_RELAXED)==0) {
        if (!cell(parent->core_rate,8)) {result_.assessment=PllPrepareAssessment::NeedsActualParentState;return result_;}
        prate=__atomic_load_n(parent->core_rate,__ATOMIC_RELAXED);
    } else {
        if (!cell(parent->parent_core_parent,8)) {result_.assessment=PllPrepareAssessment::NeedsActualParentState;return result_;}
        if (!*parent->parent_core_parent) prate=0; // Exact clk_core_get_rate_nolock orphan route.
        else {
            if (!cell(parent->core_rate,8)) {result_.assessment=PllPrepareAssessment::NeedsActualParentState;return result_;}
            prate=__atomic_load_n(parent->core_rate,__ATOMIC_RELAXED);
        }
    }
    if (!prate) {returned(-22);return result_;}
    result_.calibration_inner_called=true;result_.enable=enable_.run();
    if (!result_.enable.source_return_available) {result_.assessment=PllPrepareAssessment::NativeInnerEnableUnavailable;return result_;}
    if (result_.enable.source_return) {returned(result_.enable.source_return);return result_;}
    if (!(flags&enable_in_prepare) && !standbyActual(flags)) return result_;
    returned(0);return result_;
}
static_assert(sizeof(unsigned long)==8,"Native LP64 CCF rate width");
}
