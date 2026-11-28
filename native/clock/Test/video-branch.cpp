/* SPDX-License-Identifier: GPL-2.0-only */
#include "PllTestRuntime.h"
#include "ZornGen7GccGpuBranch.h"
#include <cstdio>
#include <cstdlib>
namespace PllTest {State state;}
namespace ZornGen7Clock {
// Existing friend access in this host translation unit only.
class NativeCcfEnable {public:static auto call(GccGpuBranch &b,const uint64_t *r){return b.enableUnderActualHeldGate(r);}};
class NativeCcfDisable {public:static auto call(GccGpuBranch &b,const uint64_t *r){
#ifdef TEST_VIDEO_BRANCH
    return b.disableUnderActualHeldGate(r);
#else
    (void)r;return b.disableUnderActualHeldGate();
#endif
}};
}
using namespace ZornGen7Clock;
#ifdef TEST_VIDEO_BRANCH
#include "PublicBranchReference.h"
#endif
int main(int argc,char **argv){
    assert(argc==2);bool video=std::atoi(argv[1]);using namespace PllTest;
    const GccGpuBranchSource old[]={GccGpuBranchSource::MiCodeD9e81e6Gpll0Main,GccGpuBranchSource::MiCodeD9e81e6Gpll0Div,
        GccGpuBranchSource::MiCodeD9e81e6GpuMemnoc,GccGpuBranchSource::MiCodeD9e81e6GpuSnocDvm,
        GccGpuBranchSource::MiCodeD9e81e6GpuAhb,GccGpuBranchSource::MiCodeD9e81e6Hlos1SmmuVote};
#ifdef TEST_VIDEO_BRANCH
    const GccGpuBranchSource videos[]={GccGpuBranchSource::MiCodeD9e81e6VideoMvs0Branch,GccGpuBranchSource::MiCodeD9e81e6VideoMvs0ShiftBranch,
        GccGpuBranchSource::MiCodeD9e81e6VideoMvs0cBranch,GccGpuBranchSource::MiCodeD9e81e6VideoMvs0cShiftBranch,
        GccGpuBranchSource::MiCodeD9e81e6VideoMvs1Branch,GccGpuBranchSource::MiCodeD9e81e6VideoMvs1ShiftBranch,
        GccGpuBranchSource::MiCodeD9e81e6VideoMvs1cBranch,GccGpuBranchSource::MiCodeD9e81e6VideoMvs1cShiftBranch};
    if(video)check_public_metadata();
#else
    assert(!video);
#endif
    unsigned cases=0;
    for(unsigned kind=0;kind<(video?8u:6u);++kind)for(bool enable:{false,true})
    for(uint32_t initial:{0u,1u,2u,3u,0x80000000u,0x80000003u,0xa0000001u,0x20000001u})
    for(uint32_t transition:{0u,3u,10u,202u})for(uint64_t rate:{1000ull,32000ull,19200000ull,1600000000ull}) {
        auto source=old[kind%6];
#ifdef TEST_VIDEO_BRANCH
        if(video)source=videos[kind];
#endif
        auto *data=smmuClockBranchData(source);
#ifdef TEST_VIDEO_BRANCH
        if(video)data=videoClockBranchData(source);
#endif
        uint32_t byte=data?data->byte:0x52000;
        state={};state.daif=128;state.at=byte;state.changeAfter=transition;state.enabling=enable;
        state.words[byte/4]=initial|0x04000a04u;auto original=state;
        GccGpuBranch leaf({state.words.data(),sizeof(state.words),0},source);
        auto r=enable?NativeCcfEnable::call(leaf,&rate):NativeCcfDisable::call(leaf,&rate);
        auto actual=state;auto repeat=enable?NativeCcfEnable::call(leaf,&rate):NativeCcfDisable::call(leaf,&rate);
        assert(!repeat.gate_update_returned && actual.trace==state.trace);
        if(video){
#ifdef TEST_VIDEO_BRANCH
            state=original;const auto &m=PublicReference::meta[kind];
            PublicReference::clk_branch b{m.byte,m.halt,m.hwcg,m.bit,{{nullptr,rate},state.words.data(),m.byte,1,false}};b.clkr.hw.branch=&b;
            int raw=0;if(enable)raw=PublicReference::clk_branch2_enable(&b.clkr.hw);else PublicReference::clk_branch2_disable(&b.clkr.hw);
            assert(actual.trace==state.trace && actual.words==state.words);
            assert(enable?(r.source_return_available && r.source_return==raw):r.source_void_returned);
            assert(r.gate_update_returned);
#endif
        }else{
            std::printf("%u %u %x %u %llu %u %u %d %u\n",kind,enable,initial,transition,(unsigned long long)rate,unsigned(r.assessment),r.source_return_available,r.source_return,r.source_void_returned);
            for(auto e:actual.trace)std::printf("%c %x %x\n",e.kind,e.at,e.value);
        }
        ++cases;
    }
#ifdef TEST_VIDEO_BRANCH
    if(video)for(auto chosen:videos)for(bool enable:{false,true})for(unsigned fault=0;fault<8;++fault){
        auto source=chosen;state={};state.daif=128;const auto *d=videoClockBranchData(source);state.words[d->byte/4]=enable?(1u<<31):1u;
        uint64_t rate=19200000;const uint64_t *p=&rate;ZornGen7RegisterConfig::Region map{state.words.data(),sizeof(state.words),0};
        if(fault==0)state.daif=0;if(fault==1)map.bytes=4;if(fault==2)map.source_word_origin=d->byte/4+1;
        if(fault==3)p=nullptr;if(fault==4)rate=0;if(fault==5)rate=uint64_t(INT32_MAX)+1;if(fault==6)map.mapped=nullptr;
        if(fault==7)source=GccGpuBranchSource::Unknown;
        GccGpuBranch leaf(map,source);auto r=enable?NativeCcfEnable::call(leaf,p):NativeCcfDisable::call(leaf,p);
        bool needsRate=enable || d->plain_halt;
        if(fault<=2 || fault>=6)assert(!r.gate_update_returned && state.trace.empty());
        else if(needsRate)assert(r.gate_update_returned && !r.source_return_available && !r.source_void_returned && !r.delay_returned);
        else assert(r.source_void_returned && r.delay_returned);
    }
#endif
    std::printf("PASS %u branch sequences; source oracle for video, trace comparison for existing GPU\n",cases);
}
