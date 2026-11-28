"""Run real native divider/round/recalc and source comparison; no MMIO hardware."""
import json
import re
from pathlib import Path
from iris_clock_validation import RUNTIME
from iris_rcg_validation import function
from iris_pll_objects_validation import declaration
from iris_divider_sources import KINDS


def check_dividers(repo,folder,original,modified,run,pin):
    out=folder/'divider-host';out.mkdir()
    # Reuse the same explicit IOKit/CCF header boundary as the prior PLL suite.
    existing=folder/'ccf-host'
    for p in existing.iterdir():
        if p.suffix=='.h':(out/p.name).write_bytes(p.read_bytes())
    runtime=RUNTIME.replace('8192','16384').replace('uint64_t daif=0;','uint64_t daif=0;bool *pm_on_read=nullptr;')
    runtime=runtime.replace('return v;','if(PllTest::state.pm_on_read)*PllTest::state.pm_on_read=true;return v;')
    runtime+='''
inline void IORecursiveLockLock(IORecursiveLock *p){assert(p && !p->held);p->held=true;PllTest::state.trace.push_back({'L',0,0});}
inline void IORecursiveLockUnlock(IORecursiveLock *p){assert(p && p->held);p->held=false;PllTest::state.trace.push_back({'U',0,0});}
'''
    (out/'PllTestRuntime.h').write_text(runtime)
    for name in ['IOKit/IOLocks.h','libkern/OSAtomic.h','libkern/OSByteOrder.h']:
        p=out/name;p.parent.mkdir(parents=True,exist_ok=True);p.write_text('#include "PllTestRuntime.h"\n')
    public=repo.parent/'zorn-kernel/drivers/clk/clk-divider.c';source=public.read_text()
    reference='''// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <cstdlib>
#include <cerrno>
namespace DividerReference {
using u8=uint8_t;using u64=uint64_t;
struct clk_div_table {};
struct clk_hw {unsigned long flags,rate;};
struct clk_rate_request {unsigned long rate,best_parent_rate;clk_hw *best_parent_hw;};
constexpr unsigned long CLK_DIVIDER_ONE_BASED=1,CLK_DIVIDER_POWER_OF_TWO=2,CLK_DIVIDER_ALLOW_ZERO=4,
    CLK_DIVIDER_ROUND_CLOSEST=16,CLK_DIVIDER_MAX_AT_ZERO=64,CLK_SET_RATE_PARENT=4;
static unsigned clk_div_mask(u8 width){return (1u<<width)-1;}
static unsigned _get_table_div(const clk_div_table *,unsigned){std::abort();}
static const char *clk_hw_get_name(clk_hw *){return "fixture";}
static unsigned long clk_hw_get_flags(clk_hw *hw){return hw->flags;}
static unsigned long clk_hw_round_rate(clk_hw *hw,unsigned long){return hw->rate;}
static void warn(bool condition,const char *,const char *){if(condition)std::abort();}
#define WARN(x,...) warn(x,__VA_ARGS__)
#define DIV_ROUND_UP_ULL(x,d) (((x)+(d)-1)/(d))
'''
    for prefix,name in [('static unsigned int ','_get_div'),('unsigned long ','divider_recalc_rate'),('int ','divider_ro_determine_rate')]:
        reference+=prefix+function(source,name)+'\n'
    reference+='\n#undef WARN\n#undef DIV_ROUND_UP_ULL\n}\n'
    reference_path=out/'PublicDividerReference.h';reference_path.write_text(reference)
    # Parse all register geometry, parents and callbacks from fixed K80 source.
    video=repo.parent/'zorn-kernel/drivers/clk/qcom/videocc-pineapple.c';body=video.read_text()
    metadata=(repo/'native/clock/ZornNativeReadOnlyDividerSource.h').read_text();rows=[]
    for k in KINDS:
        suffix=k.lower()+('_div2' if k.endswith('c') else '')+'_div_clk_src'
        name='video_cc_'+suffix;block=declaration(body,'struct clk_regmap_div',name)
        byte=int(re.search(r'\.reg\s*=\s*(0x[0-9a-f]+)',block).group(1),16)
        native=re.search('case ReadOnlyDividerSource::MiCodeD9e81e6Video'+k+r':return (0x[0-9a-f]+)u;',metadata)
        assert native and int(native.group(1),16)==byte
        assert '.shift = 0' in block and '.width = 4' in block and '.ops = &clk_regmap_div_ro_ops' in block
        assert '.flags = CLK_SET_RATE_PARENT' in block and '.num_parents = 1' in block
        parent='video_cc_mvs'+('0' if k.startswith('Mvs0') else '1')+'_clk_src'
        assert '&'+parent+'.clkr.hw' in block and 'return "'+name+'";' in metadata
        rows.append(dict(name=name,byte=byte,parent=parent,shift=0,width=4))
    callbacks=(repo.parent/'zorn-kernel/drivers/clk/qcom/clk-regmap-divider.c').read_text()
    ro=re.search(r'const struct clk_ops clk_regmap_div_ro_ops = \{(.*?)\};',callbacks,re.S).group(1)
    assert '.round_rate = div_round_ro_rate' in ro and '.recalc_rate = div_recalc_rate' in ro
    assert not any('.'+name in ro for name in ['set_rate','prepare','enable','disable','unprepare'])
    commands=[]
    for label,inputs in [('original',original),('modified',modified)]:
        binary=out/label
        cmd=['clang++','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-omit-frame-pointer',
            '-include',str(out/'PllTestRuntime.h'),'-I',str(inputs),'-I',str(out)]
        if label=='modified':cmd.append('-DTEST_VIDEO_DIVIDER=1')
        cmd += [str(repo/'native/clock/Test/video-divider.cpp'),str(inputs/'ZornGen7HubReadOnlyDivider.cpp'),
            str(inputs/'ZornGen7NativeClockRound.cpp'),str(inputs/'ZornGen7NativeClockRecalc.cpp'),'-o',str(binary)]
        commands.append(run(cmd,repo,out/(label+'-build.log')))
        commands.append(run([str(binary),'0'],repo,out/(label+'-gpu.trace')))
        if label=='modified':commands.append(run([str(binary),'1'],repo,out/'modified-video.trace'))
    assert (out/'original-gpu.trace').read_bytes()==(out/'modified-gpu.trace').read_bytes()
    result=dict(passed=True,commands=commands,reference=pin(reference_path),source=pin(public),metadata=rows,
        test=pin(repo/'native/clock/Test/video-divider.cpp'),gpu_trace_identical=True,
        traces=[pin(out/n) for n in ('original-gpu.trace','modified-gpu.trace','modified-video.trace')],
        limits='Actual read-only leaf,CCF round and recalc; source arithmetic uses an explicit fixed-rate parent boundary. No full native registration or physical clock proof.')
    (out/'result.json').write_text(json.dumps(result,indent=2)+'\n')
    return result
