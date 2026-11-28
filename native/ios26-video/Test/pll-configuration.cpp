/* SPDX-License-Identifier: GPL-2.0-only */
// Production configuration adapter with host-only IOKit/MMIO boundaries.
#include "PllTestRuntime.h"
#include <IOKit/IOMemoryDescriptor.h>
#include "../IrisPllConfiguration26.h"
#include "../../video/board/ZornIrisResources.h"
#include <type_traits>
#include <cstdio>
namespace PllTest { State state; }
static_assert(!std::is_copy_constructible<IrisPllConfiguration26>::value,
    "configuration owns a bus self-reference and one-attempt state");
static_assert(!std::is_move_constructible<IrisPllConfiguration26>::value,
    "moving would invalidate the bus owner");

int main()
{
    using namespace PllTest;
    unsigned cases=0;
    for(unsigned index=0;index<2;++index) {
        state={}; IORecursiveLock gate{true}; IOMemoryMap map;
        IrisPllConfiguration26 config(map,gate,index);
        auto result=config.configure();assert(result.source_return_available && result.source_return==0);
        const unsigned base=index*0x1000/4;
        assert(state.words[base+0x10/4]==(0x44440000u|(index?0x2bu:0x1eu)));
        assert(state.words[base+0x14/4]==(index?0xc000u:0xa000u));
        assert(state.words[base+0x20/4]==0x20485699u);
        const auto trace=state.trace;result=config.configure();
        assert(!result.source_return_available && state.trace==trace);++cases;
    }
    for(unsigned bad=0;bad<12;++bad) {
        state={}; IORecursiveLock gate{true}; IOMemoryMap map; unsigned index=0;
        switch(bad) {
        case 0:state.preemption=false;break;
        case 1:state.interruptContext=true;break;
        case 2:state.interrupts=false;break;
        case 3:gate.held=false;break;
        case 4:index=2;break;
        case 5:map.address=0;break;
        case 6:map.address+=1;break;
        case 7:map.address=UINTPTR_MAX-3;break;
        case 8:map.physical+=0x1000;break;
        case 9:map.length-=4;break;
        case 10:map.length+=4;break;
        case 11:map.options=0;break;
        }
        IrisPllConfiguration26 config(map,gate,index);
        assert(!config.configure().source_return_available && state.trace.empty());++cases;
    }
    // Refused context is not an attempted hardware sequence; admission can be
    // retried after the real caller has obtained its gate, without prior IO.
    state={}; IORecursiveLock gate{false}; IOMemoryMap map;
    IrisPllConfiguration26 config(map,gate,0);
    assert(!config.configure().source_return_available && state.trace.empty());
    gate.held=true; assert(config.configure().source_return_available);++cases;
    // Preserve the source's already-running positive return. No conversion to0.
    state={}; state.words[0]=1;state.words[1]=1;
    IrisPllConfiguration26 running(map,gate,0);auto result=running.configure();
    assert(result.source_return_available && result.source_return==1);
    for(const auto &event:state.trace)if(event.kind=='W')assert(event.at==0x18);++cases;
    state={};IrisPllConfiguration26 kept(map,gate,0);
    assert(!kept.keepControllerClocksEnabled().source_return_available && state.trace.empty());
    assert(kept.configure().source_return_available);
    state.words[0x80f4/4]=0xa4;state.words[0x8124/4]=0xfe;state.words[0x8150/4]=0x101;
    state.trace.clear();result=kept.keepControllerClocksEnabled();
    assert(result.source_return_available && !result.source_return);
    assert(state.words[0x80f4/4]==0xa5 && state.words[0x8124/4]==0xff && state.words[0x8150/4]==0x101);
    unsigned writes=0;for(const auto &event:state.trace)if(event.kind=='W'){
        assert(event.at==0x80f4 || event.at==0x8124);++writes;
    }
    assert(writes==2);auto saved=state.trace;
    assert(!kept.keepControllerClocksEnabled().source_return_available && state.trace==saved);++cases;
    state={};IrisPllConfiguration26 wrong(map,gate,1);assert(wrong.configure().source_return_available);
    state.trace.clear();assert(!wrong.keepControllerClocksEnabled().source_return_available && state.trace.empty());++cases;
    state={};IrisPllConfiguration26 changed(map,gate,0);assert(changed.configure().source_return_available);
    state.trace.clear();map.length-=4;
    assert(!changed.keepControllerClocksEnabled().source_return_available && state.trace.empty());++cases;
    std::printf("PASS native PLL configuration: %u cases; invalid boundaries produce no MMIO; synthetic mappings only\n",cases);
}
