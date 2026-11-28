/* SPDX-License-Identifier: GPL-2.0-only */
// Actual regmap callbacks. Any voltage-class invocation aborts this fixture.
#include "PllTestRuntime.h"
#include "ZornGen7ClockVddPrepare.h"
#include "ZornGen7ClockVddUnprepare.h"
#include "ZornGen7ClockVddRateChange.h"
#include <cstdio>
#include <cstdlib>
namespace PllTest { State state; }
namespace ZornGen7Rpmh {
VddClassResult NativeVddClassVote::addActualVote(int32_t){std::abort();}
VddClassResult NativeVddClassVote::changeActualVote(int32_t,bool){std::abort();}
}
// Use the existing friend boundaries only in this host test translation unit.
namespace ZornGen7Clock {
class NativeCcfPrepare {public:static auto call(ZornGen7Rpmh::ClockVddPrepare &p,IORecursiveLock *g){return p.prepareWithActualHeldGate(g);}};
class NativeCcfUnprepare {public:static auto call(ZornGen7Rpmh::ClockVddUnprepare &p,IORecursiveLock *g){return p.unprepareWithActualHeldGate(g);}};
class NativeCcfSetRate {public:static auto call(ZornGen7Rpmh::ClockVddRateChange &p,IORecursiveLock *g,bool before){return p.changeWithActualHeldGate(g,before);}};
}
using namespace ZornGen7Clock;
using namespace ZornGen7Rpmh;
int main(int argc,char **argv)
{
    const unsigned kind=argc==2?unsigned(std::atoi(argv[1])):0;
#ifndef TEST_VIDEO_RCG
    assert(kind==0);
#endif
    unsigned cases=0;
    for(unsigned phase=0;phase<4;++phase)for(unsigned held=0;held<2;++held)
    for(unsigned scenario=0;scenario<6;++scenario) {
        using namespace PllTest;state={};IORecursiveLock gate{},other{};gate.held=held;
        uint64_t rate=0;const uint64_t *table=nullptr;
        // No class/count/level storage is required for the real NULL table path.
        ActualClockVddFields v{&gate,&rate,&table,0,nullptr,nullptr,nullptr,0,nullptr,nullptr};
        IORecursiveLock *caller=&gate;
        if(scenario==1)v.rate_max=nullptr;
        if(scenario==2)v.actual_current_ccf_rate=nullptr;
        if(scenario==3)v.ccf_prepare_lock=nullptr;
        if(scenario==4)state.daif=1u<<7;
        if(scenario==5){caller=&other;other.held=true;}
        auto ops=NativeRateOps::MiCodePineappleCxoBranch2;
#ifdef TEST_VIDEO_INTERFACE
        ops=NativeRateOps::MiCodeGccVideoAxi0Branch2;
#endif
#ifdef TEST_VIDEO_RCG
        if(kind==1)ops=NativeRateOps::MiCodeVideoAhbRcg2;
        if(kind==2)ops=NativeRateOps::MiCodeVideoXoRcg2;
#ifdef TEST_VIDEO_BRANCH
        if(kind==3)ops=NativeRateOps::MiCodeVideoBranch2;
        assert(kind<=3);
#else
        assert(kind<=2);
#endif
#endif
        bool returned=false;
        if(phase==0) {
            ClockVddPrepare op(v);
            auto r=held?NativeCcfPrepare::call(op,caller):op.prepareFromActualCcfState();
            returned=r.forward_return_available;if(returned)assert(r.forward_return==0);
        } else if(phase==1) {
            ClockVddUnprepare op(v);
            auto r=held?NativeCcfUnprepare::call(op,caller):op.unprepareActual();returned=r.source_void_returned;
        } else {
            ActualClockVddRateFields f{v,nullptr,nullptr,nullptr,0,nullptr};ClockVddRateChange op(f,ops);
            auto r=held?NativeCcfSetRate::call(op,caller,phase==2):
                phase==2?op.preFromActualNewRate():op.postFromActualCurrentRate();
            returned=r.source_return_available;if(returned)assert(r.source_return==0);
        }
        const bool expected=scenario==0 || (scenario==2 && phase!=0) || (scenario==5 && !held);
        assert(returned==expected && gate.held==bool(held));
        // No register/rail access is permitted, even with a genuine zero rate.
        for(const auto &e:state.trace)assert(e.kind=='L' || e.kind=='U');
        std::printf("%u %u %u returned=%u locks=%zu\n",phase,held,scenario,unsigned(returned),state.trace.size());
        ++cases;
    }
    std::printf("PASS %u NULL-table prepare/unprepare/PRE/POST and gate/input cases\n",cases);
}
