/* SPDX-License-Identifier: GPL-2.0-only */
#include "PllTestRuntime.h"
#include "ZornGen7GmuAuxClockBranch.h"
#include <cstdio>
#include <cstdlib>
namespace PllTest {State state;}
namespace ZornGen7Clock {
// Test access only. Production calls this private leaf through real native
// CCF enable/disable under its IRQ-save lock, never this fixture class.
class NativeCcfEnable {
public:static GccBranchResult run(GmuAuxClockBranch &x,bool enabled){return x.run(enabled);}
};
}
using namespace ZornGen7Clock;
int main(int argc,char **argv){
    assert(argc==2);const bool video=std::atoi(argv[1])!=0;
#ifndef TEST_VIDEO_INTERFACE
    assert(!video);
#endif
    for(unsigned kind=0;kind<(video?1u:2u);++kind)for(unsigned enable=0;enable<2;++enable)
    for(unsigned initial=0;initial<4;++initial)for(unsigned context=0;context<3;++context){
        using namespace PllTest;state={};state.daif=context==1?0:128;
        auto source=kind?GccGpuBranchSource::MiCodeD9e81e6DdrssGpuAxi:GccGpuBranchSource::MiCodeD9e81e6GpuCxo;
#ifdef TEST_VIDEO_INTERFACE
        if(video)source=GccGpuBranchSource::MiCodeD9e81e6VideoAxi0;
#endif
        auto *data=gmuAuxClockBranchData(source);assert(data);
        if(video)assert(data->byte==0x32018 && !data->flags && data->prepare_vdd && !data->enable_only && data->skip_halt);
        const uint32_t old=0x60000a04u|initial;state.words[data->byte/4]=old;
        uint64_t rate=19200000;
        ZornGen7RegisterConfig::Region region{state.words.data(),context==2?4:sizeof(state.words),0};
        GmuAuxClockBranch leaf(region,source,video?nullptr:&rate);
        auto r=NativeCcfEnable::run(leaf,enable);
        if(video && context==0){
            assert(r.gate_update_returned && !r.delay_returned);
            assert(enable?(r.source_return_available && !r.source_return):r.source_void_returned);
            const auto expected=enable?old|1u:old&~1u;assert(state.words[data->byte/4]==expected);
            unsigned reads=0,writes=0;
            for(auto e:state.trace){assert(e.kind!='D');reads+=e.kind=='R';writes+=e.kind=='W';}
            assert(reads==1 && writes==unsigned(expected!=old));
        }
        if(context!=0)assert(!r.gate_update_returned && state.trace.empty());
        auto events=state.trace;auto repeated=NativeCcfEnable::run(leaf,enable);
        assert(!repeated.gate_update_returned && events==state.trace);
        std::printf("%u %u %u %u %u %u %u %u\n",kind,enable,initial,context,unsigned(r.assessment),r.source_return_available,r.source_void_returned,state.words[data->byte/4]);
        for(auto e:events)std::printf("%c %x %x\n",e.kind,e.at,e.value);
    }
    std::puts("PASS native branch source with synthetic MMIO/IRQ; no hardware qualification");
}
