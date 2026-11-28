/* SPDX-License-Identifier: GPL-2.0-only */
// Runs the unchanged/extended native PLL implementations against identical
// synthetic MMIO and VDD boundaries. No host test substitutes a kernel backend.
#include "PllTestRuntime.h"
#include "ZornGen7GmuPll1Prepare.h"
#include "ZornGen7GmuPll1Disable.h"
#include "ZornGen7GmuPll1Rate.h"
#include "../../video/board/ZornVideoPllConfiguration.h"
#include <cstdio>
#include <cstdlib>
using namespace ZornGen7Clock;
namespace PllTest { State state; }

static void print(unsigned caseId,int32_t assessment,bool returned,int32_t raw)
{
    std::printf("case %u result %d %u %d\n",caseId,assessment,unsigned(returned),raw);
    for(const auto &e:PllTest::state.trace)std::printf("%c %x %x\n",e.kind,e.at,e.value);
}
int main(int argc,char **argv)
{
    assert(argc==2);const bool video=std::atoi(argv[1])!=0;
    unsigned caseId=0;
    for(unsigned pll=0;pll<2;++pll)for(unsigned scenario=0;scenario<64;++scenario) {
        auto &s=PllTest::state;s={};
        s.daif=(scenario&32)?0x80:0;
        const uint32_t base=pll*0x1000u;
        s.words[base/4]=(scenario&1?1u:0u)|(scenario&2?4u:0u)|(scenario&4?1u<<8:0u)|
            (scenario&8?1u<<13:0u)|(scenario&16?1u<<31:0u);
        s.words[(base+4)/4]=(scenario&1)?1:0;
        const auto initial=s.words;
        auto source=pll?PllEnableSource::MiCodeD9e81e6PineapplePll1:PllEnableSource::MiCodeD9e81e6PineapplePll0;
        auto rateSource=pll?Pll1Source::MiCodeD9e81e6PineappleLucidOle:Pll1Source::MiCodeD9e81e6PineapplePll0LucidOle;
#ifdef TEST_VIDEO_IDENTITIES
        if(video) {
            source=pll?PllEnableSource::MiCodeD9e81e6VideoPll1:PllEnableSource::MiCodeD9e81e6VideoPll0;
            rateSource=pll?Pll1Source::MiCodeD9e81e6VideoPll1LucidOle:Pll1Source::MiCodeD9e81e6VideoPll0LucidOle;
        }
#else
        assert(!video);
#endif
        ZornGen7RegisterConfig::Region region{s.words.data(),s.words.size()*4,0};
        uint32_t enableRegister=0x7000,enableMask=8;bool inverted=false;
        ActualPll1VoteFields votes{&enableRegister,&enableMask,&inverted};
        GmuPll1Enable enable(region,votes,source);auto en=enable.run();
        print(caseId++,int(en.assessment),en.source_return_available,en.source_return);
        const auto enTrace=s.trace;enable.run();assert(s.trace==enTrace);

        s.words=initial;s.trace.clear();
        uint8_t flags=(scenario&4)?32:0;
        GmuPll1Disable disable(region,votes,&flags,source);auto dis=disable.disableActual();
        print(caseId++,int(dis.assessment),dis.source_void_returned,0);
        const auto disTrace=s.trace;disable.disableActual();assert(s.trace==disTrace);

        s.words=initial;s.trace.clear();
        uint64_t request=588000000,reference=19200000;
        ActualPll1RateFields rates{&request,&reference};
        GmuPll1Rate rate(region,rates,rateSource);auto set=rate.run();
        print(caseId++,int(set.assessment),set.source_return_available,set.source_return);
        const auto rateTrace=s.trace;rate.run();assert(s.trace==rateTrace);

        s.words=initial;s.trace.clear();s.vddReturned=true;s.vddRaw=0;
        auto config=ZornVideoPll::configuration<NativePll1Configuration>(pll);
        // Exercise every optional config field and both CAL_L source branches.
        if(scenario&1){config.cal_l_ringosc=0;config.cal_l=0;}
        if(scenario&2){config.user_ctl_val=0x10;config.test_ctl_val=0x20;}
        if(scenario&8)s.words[(base+0x10)/4]=0x20;
        const NativePll1Configuration *cfg=&config;
        uint8_t parents=0;const void *parentCore=nullptr;
        ActualPll1ParentRateFields parent{&reference,&parents,&parentCore};
        const ActualPll1ParentRateFields *parentPointer=&parent;
        ActualPll1PrepareFields fields{&flags,&cfg,&parentPointer};
        IORecursiveLock gate{};ZornGen7Rpmh::ActualClockVddFields vdd{&gate};
        GmuPll1Prepare prepare(region,votes,fields,vdd,source);auto pre=prepare.prepareActual();
        print(caseId++,int(pre.assessment),pre.source_return_available,pre.source_return);
        const auto preTrace=s.trace;prepare.prepareActual();assert(s.trace==preTrace);
    }
    // VDD refusal must precede any MMIO; no constant-success replacement.
    for(unsigned fail=0;fail<2;++fail) {
        auto &s=PllTest::state;s={};s.vddReturned=fail;s.vddRaw=-5;
        ZornGen7RegisterConfig::Region region{s.words.data(),s.words.size()*4,0};
        ActualPll1VoteFields votes{};ActualPll1PrepareFields fields{};
        IORecursiveLock gate{};ZornGen7Rpmh::ActualClockVddFields vdd{&gate};
        GmuPll1Prepare p(region,votes,fields,vdd,PllEnableSource::MiCodeD9e81e6PineapplePll0);
        auto r=p.prepareActual();assert(s.trace.size()==1 && s.trace[0].kind=='V');
        print(caseId++,int(r.assessment),r.source_return_available,r.source_return);
    }
}
