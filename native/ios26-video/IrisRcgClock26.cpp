/* SPDX-License-Identifier: GPL-2.0-only */
#include "IrisRcgClock26.h"
namespace {
using namespace ZornGen7Clock;
// MiCode d9e81e6 videocc-pineapple.c plus pineapple-v2 fixup. Sparse VDD_NUM
// slots are preserved, including levels not advertised for these clocks.
constexpr uint64_t videoMvs0Max26[]={0,0,588000000,900000000,1140000000,0,1305000000,1440000000,0,1600000000,0};
constexpr uint64_t videoMvs1Max26[]={0,0,840000000,1110000000,1350000000,0,1500000000,1650000000,0,0,0};
constexpr uint64_t videoSleepMax26[]={0,0,32768,0,0,0,0,0,0,0,0};
constexpr NativeClockRegistrationName videoRcgNames26[]={
    {"video_cc_ahb_clk_src",sizeof("video_cc_ahb_clk_src")},
    {"video_cc_mvs0_clk_src",sizeof("video_cc_mvs0_clk_src")},
    {"video_cc_mvs1_clk_src",sizeof("video_cc_mvs1_clk_src")},
    {"video_cc_sleep_clk_src",sizeof("video_cc_sleep_clk_src")},
    {"video_cc_xo_clk_src",sizeof("video_cc_xo_clk_src")}};
constexpr NativeClockSourceOps videoRcgOps26[]={
    {NativeRateOps::MiCodeVideoAhbRcg2,NativePrepareOps::MiCodeVideoAhbRcg2Regmap},
    {NativeRateOps::MiCodeVideoMvs0Rcg2,NativePrepareOps::MiCodeVideoMvs0Rcg2Regmap},
    {NativeRateOps::MiCodeVideoMvs1Rcg2,NativePrepareOps::MiCodeVideoMvs1Rcg2Regmap},
    {NativeRateOps::MiCodeVideoSleepRcg2,NativePrepareOps::MiCodeVideoSleepRcg2Regmap},
    {NativeRateOps::MiCodeVideoXoRcg2,NativePrepareOps::MiCodeVideoXoRcg2Regmap}};
constexpr RcgSource videoRcgSources26[]={RcgSource::MiCodeD9e81e6VideoAhb,RcgSource::MiCodeD9e81e6VideoMvs0,
    RcgSource::MiCodeD9e81e6VideoMvs1,RcgSource::MiCodeD9e81e6VideoSleep,RcgSource::MiCodeD9e81e6VideoXo};
}
IrisRcgClock26::IrisRcgClock26(unsigned index,ZornGen7RegisterConfig::Region region,IORecursiveLock &gate,
    ZornGen7Rpmh::NativeVddClassVote &mmcx,ZornGen7Rpmh::NativeVddClassVote &mxc,
    ZornGen7Clock::NativeClockHardware &pll0,ZornGen7Clock::NativeClockHardware &pll1,
    const ZornGen7Clock::NativeClockFirmwareConsumer &consumer,const volatile bool &pm,const volatile bool &sync)
{
    using namespace ZornGen7Clock;
    const bool mvs=index==1 || index==2;
    if(mvs){classes_[0]=&mmcx;classes_[1]=&mxc;class_count_=2;rate_max_=index==1?videoMvs0Max26:videoMvs1Max26;}
    if(index==3){primary_=&mmcx;rate_max_=videoSleepMax26;}
    rate_count_=rate_max_?11:0;
    vdd_={&gate,nullptr,&rate_max_,size_t(rate_count_),&rate_count_,&level_,
        class_count_?classes_:nullptr,size_t(class_count_),&class_count_,&primary_};
    rate_hooks_={vdd_,nullptr,nullptr,class_count_?classes_:nullptr,size_t(class_count_),&primary_};
    rate_={nullptr,nullptr,&current_,&configured_};
    atomic_={region,{&current_,&configured_},videoRcgSources26[index]};
    fields_.controller=region;fields_.atomic.rcg=&atomic_;fields_.rcg_rate=&rate_;
    fields_.vdd=&vdd_;fields_.rate_hooks=&rate_hooks_;
    if(mvs) {
        parents_[0]={nullptr,{"bi_tcxo",sizeof("bi_tcxo")},{nullptr,0},0};
        parents_[1]={index==1?&pll0:&pll1,{nullptr,0},{nullptr,0},0};
    } else if(index==3)parents_[0]={nullptr,{"sleep_clk",sizeof("sleep_clk")},{nullptr,0},0};
    else parents_[0]={nullptr,{"bi_tcxo_ao",sizeof("bi_tcxo_ao")},{nullptr,0},0};
    init_.name=videoRcgNames26[index];init_.ops=&videoRcgOps26[index];init_.flags=1u<<2;
    init_.num_parents=mvs?2:1;init_.parent_data=parents_;init_.parent_data_capacity=init_.num_parents;
    init_.runtime_pm_enabled=&pm;init_.provider_has_sync_state=&sync;
    init_.provider=&fields_;init_.firmware_consumer=&consumer;
}
