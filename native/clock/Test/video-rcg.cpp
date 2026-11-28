/* SPDX-License-Identifier: GPL-2.0-only */
#include "PllTestRuntime.h"
#include "ZornGen7GmuRcg2.h"
#include "ZornGen7GmuRcg2Enable.h"
#include "ZornGen7GmuRcg2Disable.h"
#include "ZornGen7NativeClockRecalc.h"
#include <cstdio>
#include <cstdlib>
namespace PllTest {State state;}
using namespace ZornGen7Clock;
#ifdef TEST_VIDEO_RCG
#include "PublicRcgReference.h"
#endif
static unsigned cases;
static void trace(){for(const auto &e:PllTest::state.trace)std::printf("%c %x %x\n",e.kind,e.at,e.value);++cases;}
static bool safe(const RcgSourceData &data){
#ifdef TEST_VIDEO_RCG
    return data.safe_config;
#else
    (void)data;return true;
#endif
}
static void exercise(RcgSource source,NativeRateOps ops)
{
    const auto &data=*rcgSourceData(source);auto &s=PllTest::state;
    for(unsigned scenario=0;scenario<12;++scenario)for(unsigned p=0;p<2;++p) {
        s={};s.command=data.cmd;s.clearUpdate=scenario!=1;
        s.words[data.cmd/4]=scenario==2?1u<<31:0;
        s.words[(data.cmd+4)/4]=0xa5f03e1f;
        uint64_t request=data.rates[scenario%data.rate_count].frequency,current=scenario==3?0:19200000,configured=17;
        if(scenario==4)++request;
        if(scenario==5)request=data.rates[data.rate_count-1].frequency+1;
        bool prepared=p!=0;
        ZornGen7RegisterConfig::Region map{s.words.data(),s.words.size()*4,0};
        ActualRcgFields f{&request,&prepared,&current,&configured};
        if(scenario==6)f.actual_configured_frequency=&current;
        if(scenario==7)map.bytes=data.cmd+4;
        if(scenario==8)s.daif=0x80;
        if(scenario==9)f.actual_current_frequency=nullptr;
        if(scenario==10)f.actual_prepared=nullptr;
        if(scenario==11)map.mapped=nullptr;
        const uint64_t before=current;
        GmuRcg2 setter(map,f,source);auto r=setter.run();
        if(scenario==8 || scenario==9 || scenario==10)assert(!r.source_return_available && s.trace.empty());
        else if(safe(data) && !prepared)assert(r.source_return_available && !r.source_return && s.trace.empty() && current==request);
        else if(scenario==6 || scenario==7 || scenario==11)assert(!r.source_return_available && s.trace.empty());
        else if(scenario==1)assert(r.source_return_available && r.source_return==-16 && current==before && r.configured_store_returned);
        else {
            assert(r.source_return_available && !r.source_return && r.current_store_returned && current==request);
#ifdef TEST_VIDEO_RCG
            assert(bool(s.words[(data.cmd+4)/4]&(1u<<20))==data.hw_control);
#endif
        }
        std::printf("set %u %u %u %d %u %u %llu %llu\n",scenario,p,unsigned(r.assessment),r.source_return,
            r.source_return_available,r.current_store_returned,(unsigned long long)current,(unsigned long long)configured);trace();
        auto count=s.trace.size();setter.run();assert(s.trace.size()==count);
    }
    for(unsigned scenario=0;scenario<8;++scenario)for(unsigned enable=0;enable<2;++enable) {
        s={};s.command=data.cmd;s.clearUpdate=scenario!=1;s.words[data.cmd/4]=scenario==2?1u<<31:0;
        s.words[(data.cmd+4)/4]=0xa5f03e1f;
        uint64_t current=scenario==3?19200000:data.rates[data.rate_count-1].frequency,configured=17;
        ZornGen7RegisterConfig::Region map{s.words.data(),s.words.size()*4,0};
        ActualRcgEnableFields f{&current,&configured};
        if(scenario==4)map.bytes=data.cmd+4;
        if(scenario==5)f={nullptr,nullptr};
        if(scenario==6)f.actual_configured_frequency=&current;
        if(scenario==7)s.daif=0x80;
        if(enable) {
            GmuRcg2Enable leaf(map,f,source);auto r=leaf.run();
            if(scenario==7)assert(!r.source_return_available && s.trace.empty());
            else if(!safe(data))assert(r.source_return_available && r.source_return==0 && s.trace.empty() && configured==17);
            else if(scenario>=4)assert(!r.source_return_available && s.trace.empty());
            else if(scenario==2)assert(!r.source_return_available && !r.force_clear_returned);
            else if(scenario==1)assert(r.source_return_available && r.source_return==-16 && !r.force_clear_returned);
            else assert(r.source_return_available && r.source_return==0 && r.force_clear_returned);
            std::printf("enable %u %u %u %d %llu\n",scenario,unsigned(r.assessment),r.source_return_available,r.source_return,(unsigned long long)configured);
            auto count=s.trace.size();leaf.run();assert(s.trace.size()==count);
        } else {
            GmuRcg2Disable leaf(map,f,source);auto r=leaf.disableActual();
            if(scenario==7)assert(!r.source_void_returned && s.trace.empty());
            else if(!safe(data))assert(r.source_void_returned && s.trace.empty() && configured==17);
            else if(scenario>=4)assert(!r.source_void_returned && s.trace.empty());
            else if(scenario==2)assert(!r.source_void_returned && !r.force_clear_returned);
            else if(scenario==1)assert(!r.source_void_returned && r.lower_return_available && r.lower_return==-16 && !r.force_clear_returned);
            else assert(r.source_void_returned && r.force_clear_returned && configured==19200000);
            std::printf("disable %u %u %u %d %llu\n",scenario,unsigned(r.assessment),r.source_void_returned,r.lower_return,(unsigned long long)configured);
            auto count=s.trace.size();leaf.disableActual();assert(s.trace.size()==count);
        }
        trace();
    }
    for(uint64_t parent:{32000ull,19200000ull,588000001ull,2300000000ull})
    for(uint32_t cfg:{0u,1u,7u,31u,0x101u,0x307u})for(unsigned flags=0;flags<16;++flags) {
        s={};s.command=data.cmd;s.words[data.cmd/4]=(flags&2)?0:1u<<31;s.words[(data.cmd+4)/4]=cfg;
        IORecursiveLock gate{};bool pm=false;uint32_t prepared=flags&1;
        uint64_t current=(flags&4)?data.rates[data.rate_count-1].frequency:0,expectedCurrent=current;
        ZornGen7RegisterConfig::Region map{s.words.data(),s.words.size()*4,0};
        ActualClockRecalcFields f{&gate,map,&pm,&prepared,&current,nullptr};
        if(flags&8){f.prepare_count=nullptr;f.rcg_current_frequency=nullptr;}
        NativeClockRecalc recalc(f,ops);auto r=recalc.recalcActual(parent);
        if(safe(data) && (flags&8))assert(!r.source_value_available);
        else {
            assert(r.source_value_available);
#ifdef TEST_VIDEO_RCG
            auto expected=PublicReference::recalc(data,cfg,prepared,(flags&2)!=0,parent,expectedCurrent);
            assert(r.source_value==expected && current==expectedCurrent);
            if(!safe(data)) {
                assert(!r.source_cxo_software_fallback && !r.current_frequency_store_returned);
                for(const auto &e:s.trace)if(e.kind=='R')assert(e.at==data.cmd+4);
            }
#else
            (void)expectedCurrent;
#endif
        }
        std::printf("recalc %llu %u %u %u %u %llu %llu %u %u\n",(unsigned long long)parent,cfg,flags,
            unsigned(r.assessment),r.source_value_available,(unsigned long long)r.source_value,(unsigned long long)current,
            r.current_frequency_store_returned,r.source_cxo_software_fallback);trace();
    }
}
#ifdef TEST_VIDEO_RCG
static void checkVideoStartupRow(){
    const auto source=RcgSource::MiCodeD9e81e6VideoMvs0;
    auto &s=PllTest::state;
    s={};s.command=0x8000;s.clearUpdate=true;
    uint64_t request=1599999999,current=588000000,configured=current;
    bool prepared=true;
    ActualRcgFields fields{&request,&prepared,&current,&configured};
    ZornGen7RegisterConfig::Region map{s.words.data(),s.words.size()*4,0};
    GmuRcg2 setter(map,fields,source);
    const auto result=setter.run();
    assert(result.assessment==RcgAssessment::ActualUpdateBitCleared && result.source_return_available && !result.source_return);
    assert(configured==1600000000 && current==request && s.words[0x8004/4]==((1u<<20)|(1u<<8)|1u));
    std::puts("PASS MVS0 startup row, PLL0 selector, divider and RCG update acknowledgement on synthetic MMIO");
}
#endif
int main(int argc,char **argv)
{
    assert(argc==2);bool video=std::atoi(argv[1])!=0;
#ifdef TEST_VIDEO_RCG
    check_public_metadata();
    if(video) {
        checkVideoStartupRow();
        exercise(RcgSource::MiCodeD9e81e6VideoAhb,NativeRateOps::MiCodeVideoAhbRcg2);
        exercise(RcgSource::MiCodeD9e81e6VideoMvs0,NativeRateOps::MiCodeVideoMvs0Rcg2);
        exercise(RcgSource::MiCodeD9e81e6VideoMvs1,NativeRateOps::MiCodeVideoMvs1Rcg2);
        exercise(RcgSource::MiCodeD9e81e6VideoSleep,NativeRateOps::MiCodeVideoSleepRcg2);
        exercise(RcgSource::MiCodeD9e81e6VideoXo,NativeRateOps::MiCodeVideoXoRcg2);
    } else
#else
    assert(!video);
#endif
    {
        exercise(RcgSource::MiCodeD9e81e6PineappleGmu,NativeRateOps::MiCodePineappleGmuRcg2);
        exercise(RcgSource::MiCodeD9e81e6PineappleHub,NativeRateOps::MiCodePineappleHubRcg2);
        exercise(RcgSource::MiCodeD9e81e6GccCpussUbwcp,NativeRateOps::MiCodeGccCpussUbwcpRcg2);
    }
    std::printf("PASS %u cases; synthetic MMIO/cells, actual RCG algorithms\n",cases);
}
