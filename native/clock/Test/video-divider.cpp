/* SPDX-License-Identifier: GPL-2.0-only */
#include "PllTestRuntime.h"
#include "ZornGen7NativeClockRound.h"
#include "ZornGen7NativeClockRecalc.h"
#include "ZornGen7HubReadOnlyDivider.h"
#include "PublicDividerReference.h"
#include <cstdio>
#include <cstdlib>
namespace PllTest {State state;}
namespace ZornGen7Clock {
class NativeCcfSetRate {
public:static DividerReadResult read(HubReadOnlyDivider &d,IORecursiveLock *gate){return d.readWithActualHeldGate(gate);}
};
}
using namespace ZornGen7Clock;
void trace(){for(auto &e:PllTest::state.trace)std::printf("%c %x %x\n",e.kind,e.at,e.value);}
int main(int argc,char **argv){
    assert(argc==2);bool video=std::atoi(argv[1])!=0;unsigned cases=0;
    for(unsigned index=0;index<(video?4u:1u);++index){
        auto ops=NativeRateOps::MiCodePineappleHubReadOnlyDiv;uint32_t byte=0x942c;
#ifdef TEST_VIDEO_DIVIDER
        auto source=ReadOnlyDividerSource::MiCodeD9e81e6GpuHub;
        if(video){
            const NativeRateOps kinds[]={NativeRateOps::MiCodeVideoMvs0ReadOnlyDiv,NativeRateOps::MiCodeVideoMvs0cReadOnlyDiv,
                NativeRateOps::MiCodeVideoMvs1ReadOnlyDiv,NativeRateOps::MiCodeVideoMvs1cReadOnlyDiv};
            ops=kinds[index];source=nativeDividerSource(ops);byte=readOnlyDividerByte(source);
        }
#else
        assert(!video);
#endif
        for(uint32_t raw=0;raw<32;++raw)for(uint64_t parentRate:{0ull,1ull,19200000ull,588000000ull,900000001ull,1600000000ull,UINT64_MAX})
        for(uint64_t requested:{0ull,1000000ull,UINT64_MAX})for(unsigned scenario=0;scenario<6;++scenario){
            auto &s=PllTest::state;s={};IORecursiveLock gate;bool pm=false;
            ZornGen7RegisterConfig::Region map{s.words.data(),s.words.size()*4,0};s.words[byte/4]=raw|0xabcde000;
            if(scenario==5)map.bytes=byte+3;
#ifdef TEST_VIDEO_DIVIDER
            HubReadOnlyDivider divider(&gate,map,&pm,source);
#else
            HubReadOnlyDivider divider(&gate,map,&pm);
#endif
            uint64_t parentFlags=0,flags=scenario==1?0:4,current=123,lo=scenario==2?10000000:0,hi=UINT64_MAX;
            uint32_t protection=scenario==3?1:0,parentProtection=0;uint8_t one=1,zero=0;
            NativeClockRound *nullParent=nullptr;NativeClockRateUser *users=nullptr;
            ActualClockRoundFields parentFields{&gate,&parentRate,&parentFlags,&lo,&hi,&users,&nullParent,&zero,&parentProtection,nullptr,0,nullptr,nullptr,nullptr,0};
            NativeClockRound parent(parentFields,NativeRateOps::MiCodeRegisteredFixedRate,nullptr);
            NativeClockRound *parentPtr=scenario==4?nullptr:&parent;
            ActualClockRoundFields fields{&gate,&current,&flags,&lo,&hi,&users,&parentPtr,&one,&protection,nullptr,0,nullptr,nullptr,nullptr,0};
            NativeClockRound round(fields,ops,&divider);
            auto r=round.roundActual(requested);
            if(scenario==5)assert(!r.source_return_available);
            else if(scenario==3)assert(r.source_return_available && !r.source_return && r.rounded_rate==current);
            else {
                DividerReference::clk_hw hw{flags,0},phw{0,parentRate};
                DividerReference::clk_rate_request req{requested<lo?lo:requested,parentPtr?parentRate:0,parentPtr?&phw:nullptr};
                int error=DividerReference::divider_ro_determine_rate(&hw,&req,nullptr,4,16,raw&15);
                // Native retains the signed-long callback conversion as well.
                if(!error && int64_t(req.rate)<0)error=int32_t(int64_t(req.rate));
                assert(r.source_return_available && r.source_return==error);
                if(!error)assert(r.rounded_rate_available && r.rounded_rate==req.rate && r.best_parent_rate==req.best_parent_rate);
            }
            std::printf("round %u %u %llu %llu %u %u %d %llu\n",index,raw,(unsigned long long)parentRate,(unsigned long long)requested,scenario,
                unsigned(r.source_return_available),r.source_return,(unsigned long long)r.rounded_rate);trace();++cases;
            s.trace.clear();ActualClockRecalcFields f{&gate,map,&pm,nullptr,nullptr,nullptr};
            NativeClockRecalc recalc(f,ops);auto v=recalc.recalcActual(parentRate);
            if(scenario==5)assert(!v.source_value_available);
            else {DividerReference::clk_hw hw{flags,0};assert(v.source_value_available &&
                v.source_value==DividerReference::divider_recalc_rate(&hw,parentRate,raw&15,nullptr,16,4));}
            std::printf("recalc %u %llu\n",unsigned(v.source_value_available),(unsigned long long)v.source_value);trace();++cases;
        }
        for(unsigned scenario=0;scenario<8;++scenario){
            auto &s=PllTest::state;s={};IORecursiveLock gate;gate.held=true;bool pm=scenario==1;
            ZornGen7RegisterConfig::Region map{s.words.data(),s.words.size()*4,0};s.words[byte/4]=7;
            if(scenario==2)s.daif=0x80;if(scenario==3)gate.held=false;
            if(scenario==4)map.source_word_origin=byte/4+1;if(scenario==5)map.bytes=byte+3;
            if(scenario==6)s.pm_on_read=&pm;
#ifdef TEST_VIDEO_DIVIDER
            HubReadOnlyDivider divider(&gate,map,scenario==7?nullptr:&pm,source);
#else
            HubReadOnlyDivider divider(&gate,map,scenario==7?nullptr:&pm);
#endif
            auto r=NativeCcfSetRate::read(divider,&gate);assert(r.source_value_available==(scenario==0));
            if(r.source_value_available)assert(r.source_value==7);
            std::printf("leaf %u %u %u\n",scenario,unsigned(r.assessment),r.source_value);trace();++cases;
            for(auto &e:s.trace)assert(e.kind!='W');
        }
    }
    std::printf("PASS %u divider cases; native reads/round/recalc, source oracle, synthetic services\n",cases);
}
