// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornPeakHold26.h"
#include "ZornGpuLoad26.h"
#include <cassert>
#include <cstdio>
#include <random>

using Hold = ZornPeakHold26;
static constexpr uint32_t khz[] = {0,231000,310000,366000,422000,500000,578000,629000,680000,720000,770000,834000,903000};
static constexpr uint32_t top = 12;
int main()
{
    Hold h{};
    auto sample = [&](unsigned e, unsigned dt, unsigned low) {
        return h.early(e,dt,true,true,1,top,top,top,top,low);
    };
    assert(!sample(1,20000,100000));
    assert(!sample(1,32000,132000));
    assert(!sample(1,31999,163999));
    assert(sample(1,1,164000));
    assert(h.finish(1)==Hold::Busy && sample(1,20000,184000));
    auto failed = h;
    assert(failed.finish(-3)==Hold::Failed && !failed.observedUs);
    assert(h.finish(0)==Hold::Accepted && !h.observedUs);
    assert(!sample(1,32000,32000) && !sample(3,32000,64000));
    assert(!sample(3,32000,96000) && sample(3,32000,128000));
    for (unsigned test=0;test<12;++test) {
        auto t=h;
        assert(!t.early(test==0?2:3, test==1?0:test==2?32001:20000, test!=3, test!=4,
                        test==5?2:1, test==6?11:12,12,test==7?11:12,test==8?11:12,
                        test==9?0:test==10?240000:test==11?63999:150000));
    }
    // Couple directly to the governor. A saturated interval, elevated
    // backlog, or an active thermal cap overrides a pending early drop.
    ZornGpuLoad26 load{};
    Hold peak{};
    unsigned reason=0;
    for (unsigned i=1;i<=5;++i) {
        load.sample(20000,10400);
        const auto want=load.choose(khz,top,top,20000,true,true,false,false,true,1,reason,true);
        assert(want==top);
        assert(peak.early(1,20000,true,true,1,top,top,top,want,load.lowUs)==(i==5));
    }
    assert(peak.finish(1)==Hold::Busy && load.finishDownVote(top,top-1,1));
    for (unsigned scenario=0;scenario<3;++scenario) {
        auto l=load;auto t=peak;
        unsigned cap=scenario==0?7:top, queue=scenario==1?2:1;
        l.sample(20000,scenario==2?20000:10400);
        auto target=l.choose(khz,top,cap,20000,true,true,false,false,true,queue,reason,true);
        assert(target==cap && !t.early(1,20000,true,true,queue,top,top,cap,target,l.lowUs));
    }
    // Independent duration model with mixed epochs, gaps and vote outcomes.
    std::mt19937 rng(347);
    Hold actual{};
    unsigned elapsed=0,epoch=1,prev=0;
    for (unsigned i=0;i<200000;++i) {
        if (rng()%60==0) epoch+=1+rng()%2;
        unsigned dt=2000+rng()%32000,queued=rng()%15==0?2:1;
        bool measured=rng()%30!=0,bound=rng()%30!=0;
        unsigned low=rng()%16?200000:0;
        bool eligible=epoch==prev && (epoch&1) && measured && bound && dt<=32000 && queued<=1 && low;
        prev=epoch;
        elapsed=eligible?elapsed+dt:0;
        bool vote=actual.early(epoch,dt,measured,bound,queued,top,top,top,top,low);
        assert(vote==(elapsed>=64000));
        if (vote) {
            int rc=int(rng()%3)-1;
            actual.finish(rc);
            if (rc!=1) elapsed=0;
        }
    }
    puts("PASS display peak hold, thermal priority, busy retry and 200000 sampled decisions");
}
