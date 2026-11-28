/* SPDX-License-Identifier: GPL-2.0-only */
// Production PRE/POST callback, with fault-injected voltage-class boundary.
#include "PllTestRuntime.h"
#include "ZornGen7ClockVddRateChange.h"
#include <cstdio>
#include <cstdlib>
namespace PllTest { State state; unsigned operation=0,failAt=0;bool unknown=false; }
namespace ZornGen7Rpmh {
NativeVddClassVote::NativeVddClassVote(IOLock *lock,const ActualVddClassFields &fields):lock_(lock),fields_(fields){}
VddClassResult NativeVddClassVote::changeActualVote(int32_t level,bool add)
{
    using namespace PllTest;state.trace.push_back({add?'A':'R',uint32_t(level),0});
    VddClassResult result{};result.forward_return_available=true;
    if(++operation==failAt) {
        result.forward_return_available=!unknown;result.forward_return=-5;return result;
    }
    assert(level>=0 && size_t(level)<fields_.votes_capacity);
    if(add)++fields_.level_votes[level];else {assert(fields_.level_votes[level]>0);--fields_.level_votes[level];}
    return result;
}
}
using namespace ZornGen7Clock;
using namespace ZornGen7Rpmh;
int main(int argc,char **argv)
{
    assert(argc==2);const bool video=std::atoi(argv[1])!=0;unsigned cases=0;
    for(unsigned pll=0;pll<2;++pll)for(unsigned scenario=0;scenario<8;++scenario)
    for(unsigned prepared=0;prepared<2;++prepared)for(unsigned fail=0;fail<5;++fail) {
        using namespace PllTest;state={};operation=0;failAt=(fail+1)/2;unknown=fail && !(fail&1);
        IORecursiveLock gate{};IOLock global{};
        auto ops=pll?NativeRateOps::MiCodePineapplePll1LucidOle:NativeRateOps::MiCodePineapplePll0LucidOle;
#ifdef TEST_VIDEO_CCF
        if(video)ops=pll?NativeRateOps::MiCodeVideoPll1LucidOle:NativeRateOps::MiCodeVideoPll0LucidOle;
#else
        assert(!video);
#endif
        int32_t levels=10,regulators=1,current=2,votes[10]{},values[11]{};NativeVddRail *rails[1]{};
        ActualVddClassFields cf{&levels,&regulators,&current,votes,10,values,11,rails,1};
        NativeVddClassVote primary(&global,cf);NativeVddClassVote *pp=&primary;
        const uint64_t rates[]={0,0,615000000,0,1100000000,0,1600000000,2000000000,0,0,2300000000};
        const uint64_t *rateTable=rates;int32_t rateCount=11,classCount=0;
        bool before=scenario!=1;int32_t old=scenario==1?4:2,level=old;votes[old]=1;
        uint64_t rate=scenario==1?588000000:900000000;uint32_t count=prepared;
        if(scenario==2)rate=588000000;      // Already at the required level.
        if(scenario==3)rate=2400000000;     // Above the source table.
        if(scenario==4)rateCount=0;         // Source -ENODATA, no vote.
        if(scenario==5)rateTable=nullptr;   // Actual NULL source table branch.
        if(scenario==6)count=0;            // CPU-only new level publication.
        ActualClockVddFields vf{&gate,&rate,&rateTable,11,&rateCount,&level,nullptr,0,&classCount,&pp};
        ActualClockVddRateFields rf{vf,&count,&rate,nullptr,0,&pp};
        if(scenario==7)rf.old_vote_primary=nullptr;
        ClockVddRateChange change(rf,ops);
        auto result=before?change.preFromActualNewRate():change.postFromActualCurrentRate();
        if(scenario<2 && !fail)assert(result.source_return_available && result.source_return==0 && level==(before?4:2));
        if(scenario<2 && count && fail)assert(level==old && !result.vdd_level_published && operation==failAt);
        if(scenario==3)assert(result.source_return_available && result.source_return==-22 && operation==0);
        if(scenario==4)assert(result.source_return_available && result.source_return==-61 && operation==0);
        if(scenario==5)assert(result.source_return_available && result.source_return==0 && operation==0);
        const auto first=state.trace;
        auto repeat=before?change.preFromActualNewRate():change.postFromActualCurrentRate();
        assert(!repeat.source_return_available && first==state.trace);
        std::printf("%u %u %u %u result %u %u %d level %d votes %d %d\n",pll,scenario,prepared,fail,
            unsigned(result.assessment),unsigned(result.source_return_available),result.source_return,level,votes[2],votes[4]);
        for(const auto &event:state.trace)std::printf("%c %x %x\n",event.kind,event.at,event.value);++cases;
    }
    std::printf("PASS %u VDD PRE/POST cases; synthetic class/rail boundary\n",cases);
}
