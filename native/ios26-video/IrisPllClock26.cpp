/* SPDX-License-Identifier: GPL-2.0-only */
#include "IrisPllClock26.h"
namespace {
using namespace ZornGen7Clock;
// MiCode d9e81e6 videocc-pineapple.c; source VDD_NUM includes sparse slots.
// Native range stores min/max; source's selector0 is not a third ABI field.
constexpr NativePllVcoRange videoVco26[]={{249600000,2300000000}};
constexpr uint64_t videoRateMax26[]={0,0,615000000,0,1100000000,0,1600000000,2000000000,0,0,2300000000};
constexpr NativeClockSourceOps videoOps26[]={
    {NativeRateOps::MiCodeVideoPll0LucidOle,NativePrepareOps::MiCodeVideoPll0LucidOle},
    {NativeRateOps::MiCodeVideoPll1LucidOle,NativePrepareOps::MiCodeVideoPll1LucidOle}};
constexpr char videoNames26[][14]={"video_cc_pll0","video_cc_pll1"};
}
IrisPllClock26::IrisPllClock26(unsigned index,ZornGen7RegisterConfig::Region region,IORecursiveLock &gate,
    ZornGen7Rpmh::NativeVddClassVote &vdd,const ZornGen7Clock::NativeClockFirmwareConsumer &consumer,
    const volatile bool &runtimePm,const volatile bool &hasSync):
    vco_(videoVco26),rate_max_(videoRateMax26),primary_(&vdd)
{
    using namespace ZornGen7Clock;
    // Private board construction passes the two source indices only. All
    // pointers below address this noncopyable object's persistent fields.
    vdd_={&gate,nullptr,&rate_max_,11,&rate_count_,&level_,nullptr,0,&class_count_,&primary_};
    rate_hooks_={vdd_,nullptr,nullptr,nullptr,0,&primary_};
    atomic_={region,{&vote_register_,&vote_mask_,&inverted_},&flags_,
        index==0?PllEnableSource::MiCodeD9e81e6VideoPll0:PllEnableSource::MiCodeD9e81e6VideoPll1};
    prepare_={&atomic_,{&flags_,&config_,nullptr}};
    fields_.controller=region;fields_.atomic.pll=&atomic_;fields_.pll_prepare=&prepare_;
    fields_.vdd=&vdd_;fields_.rate_hooks=&rate_hooks_;fields_.pll_rate=&rate_;
    fields_.pll_min_supported=&minimum_;fields_.pll_vco=&vco_;fields_.num_vco=&vco_count_;fields_.vco_capacity=1;
    // Source parent_data specifies fw_name, with zero-initialized index. No
    // copied board-XO rate or direct GPU hardware pointer replaces that lookup.
    parent_={nullptr,{"bi_tcxo",sizeof("bi_tcxo")},{nullptr,0},0};
    init_.name={videoNames26[index],sizeof(videoNames26[index])};init_.ops=&videoOps26[index];
    init_.num_parents=1;init_.parent_data=&parent_;init_.parent_data_capacity=1;
    init_.runtime_pm_enabled=&runtimePm;init_.provider_has_sync_state=&hasSync;
    init_.provider=&fields_;init_.firmware_consumer=&consumer;
    // OLE configure does not assign pll->config. Keep its genuine NULL cell;
    // CCF registration later supplies live rate/count/parent state, not zeros
    // pretending to be successful hardware getters or calibrated output.
}
