/* SPDX-License-Identifier: GPL-2.0-only */
// Actual round/recalc code. Registry traversal and divider callbacks are
// deliberately unavailable in this isolated PLL test, never successful fakes.
#include "PllTestRuntime.h"
#include "ZornGen7NativeClockRound.h"
#include "ZornGen7NativeClockRecalc.h"
#include "ZornGen7HubReadOnlyDivider.h"
#include <cstdio>
#include <cstdlib>
namespace PllTest { State state; }
namespace ZornGen7Clock {
DividerReadResult HubReadOnlyDivider::readWithActualHeldGate(IORecursiveLock *)
{ std::abort(); }
}
using namespace ZornGen7Clock;
static void trace()
{ for(const auto &e:PllTest::state.trace)std::printf("%c %x %x\n",e.kind,e.at,e.value); }

int main(int argc,char **argv)
{
    assert(argc==2);const bool video=std::atoi(argv[1])!=0;unsigned cases=0;
    for(unsigned pll=0;pll<2;++pll)for(unsigned scenario=0;scenario<16;++scenario) {
        auto &s=PllTest::state;s={};IORecursiveLock gate{};
        auto ops=pll?NativeRateOps::MiCodePineapplePll1LucidOle:NativeRateOps::MiCodePineapplePll0LucidOle;
#ifdef TEST_VIDEO_CCF
        if(video)ops=pll?NativeRateOps::MiCodeVideoPll1LucidOle:NativeRateOps::MiCodeVideoPll0LucidOle;
        assert(nativePllBase(ops)==pll*0x1000);
#else
        assert(!video);
#endif
        uint64_t ref=(scenario&1)?24000000:19200000,flags=0,lo=0,hi=UINT64_MAX,min=249600000;
        uint64_t current=600000000;uint32_t protectedCount=(scenario&2)?1:0;uint8_t zero=0,one=1;
        NativeClockRateUser user{nullptr,300000000,2000000000},*users=(scenario&4)?&user:nullptr;
        NativeClockRound *nullParent=nullptr;const NativePllVcoRange ranges[]={{249600000,2300000000}};
        const NativePllVcoRange *vco=ranges;size_t count=1;
        ActualClockRoundFields parentFields{&gate,&ref,&flags,&lo,&hi,&users,&nullParent,&zero,&protectedCount,
            nullptr,0,&min,&vco,&count,1};
        NativeClockRound parent(parentFields,NativeRateOps::MiCodeRegisteredFixedRate,nullptr);auto *parentPtr=&parent;
        ActualClockRoundFields fields{&gate,&current,&flags,&lo,&hi,&users,&parentPtr,&one,&protectedCount,
            nullptr,0,&min,&vco,&count,1};
        if(scenario&8)fields.pll_vco=nullptr;
        NativeClockRound round(fields,ops,nullptr);
        for(uint64_t request:{0ull,249599999ull,249600000ull,588000000ull,900000001ull,2300000000ull,2400000000ull}) {
            s.trace.clear();auto r=round.roundActual(request);
            std::printf("round %u %u %llu %u %u %d %u %llu %llu\n",pll,scenario,(unsigned long long)request,
                unsigned(r.assessment),unsigned(r.source_return_available),r.source_return,unsigned(r.rounded_rate_available),
                (unsigned long long)r.rounded_rate,(unsigned long long)r.best_parent_rate);trace();++cases;
        }
        bool pm=(scenario&2)!=0;uint32_t prepared=1;uint64_t cached=0;
        const uint32_t base=pll*0x1000;
        s.words[(base+0x10)/4]=(scenario&4)?0x1234002b:0x1e;
        s.words[(base+0x14)/4]=(scenario&4)?0xc000:0xa000;
        ZornGen7RegisterConfig::Region map{s.words.data(),s.words.size()*4,0};
        if(scenario&8)map.bytes=base+0x14; // ALPHA word must be wholly present.
        ActualClockRecalcFields recalcFields{&gate,map,&pm,&prepared,&cached,nullptr};
        NativeClockRecalc recalc(recalcFields,ops);s.trace.clear();auto r=recalc.recalcActual(ref);
        if(pm || (scenario&8))assert(!r.source_value_available);
        else {
            const uint64_t raw=ref*(s.words[(base+0x10)/4]&0xffffu)+((ref*s.words[(base+0x14)/4])>>16);
            assert(r.source_value_available && r.source_value==((raw+999)/1000)*1000);
        }
        std::printf("recalc %u %u %u %u %llu\n",pll,scenario,unsigned(r.assessment),unsigned(r.source_value_available),(unsigned long long)r.source_value);trace();++cases;
        s.trace.clear();s.daif=0x80;r=recalc.recalcActual(ref);
        assert(!r.source_value_available && s.trace.empty());s.daif=0;++cases;
    }
    std::printf("PASS %u round/recalc cases; synthetic CCF cells and MMIO\n",cases);
}
