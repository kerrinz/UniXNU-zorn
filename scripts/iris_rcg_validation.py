"""Run actual RCG leaves/recalc, old GPU trace comparison and MiCode oracle."""
import json
import re
from pathlib import Path
from iris_clock_validation import RUNTIME
from iris_rcg_sources import KINDS, identity


def function(text, name):
    start=text.index(name+'(')
    begin=text.index('{',start);depth=1;end=begin+1
    while depth:
        depth += (text[end]=='{')-(text[end]=='}');end+=1
    return text[start:end]


def reference(repo, host):
    spec=json.loads((repo/'native/ios26-video/RCG-SOURCES.json').read_text())
    public={Path(p['path']).name:Path(p['path']).read_text() for p in spec['public_files']}
    body=public['videocc-pineapple.c'];assertions=[];metadata=[]
    def declaration(kind,name):
        return re.search(r'static (?:const )?struct '+kind+' '+name+r'(?:\[\])? = \{(.*?)\n\};',body,re.S).group(1)
    names=re.search(r'enum \{\s*(P_BI_TCXO,.*?)\};',body,re.S).group(1)
    sources={s.strip():i for i,s in enumerate(names.split(',')) if s.strip()}
    for kind in KINDS:
        name='video_cc_'+kind.lower()+'_clk_src';desc=declaration('clk_rcg2',name)
        def field(f):return re.search(r'\.'+f+r'\s*=\s*(\w+)',desc).group(1)
        table=field('freq_tbl')
        if kind in ('Mvs0','Mvs1'):
            table+='_pineapple_v2'
            assert name+'.freq_tbl = '+table+';' in body
        rows=[]
        for f,s,d,m,n in re.findall(r'F\((\d+),\s*(\w+),\s*(\d+),\s*(\d+),\s*(\d+)\)',declaration('freq_tbl',table)):
            assert m==n=='0';rows.append((int(f),sources[s],2*int(d)-1))
        parents=[(sources[s],int(c)) for s,c in re.findall(r'\{\s*(P_\w+),\s*(\d+)\s*\}',declaration('parent_map',field('parent_map')))]
        assert rows and parents and field('mnd_width')=='0' and field('hid_width')=='5'
        flags=re.findall(r'\.flags\s*=\s*([^,]+)',desc)
        assert flags in (['HW_CLK_CTRL_MODE','CLK_SET_RATE_PARENT'],['CLK_SET_RATE_PARENT'])
        safe='.enable_safe_config = true' in desc;hw='HW_CLK_CTRL_MODE' in flags
        cmd=int(field('cmd_rcgr'),0)
        metadata.append(dict(name=name,cmd=cmd,safe_config=safe,hw_control=hw,rates=rows,parents=parents,table=table))
        assertions += ['{auto *s=rcgSourceData(RcgSource::'+identity(kind)+');assert(s);',
            f'assert(s->cmd=={cmd}u && s->safe_config=={str(safe).lower()} && s->hw_control=={str(hw).lower()});',
            f'assert(s->rate_count=={len(rows)} && s->parent_count=={len(parents)});']
        for i,(f,s,d) in enumerate(rows):assertions.append(f'assert(s->rates[{i}].frequency=={f}u && s->rates[{i}].source=={s}u && s->rates[{i}].pre_div=={d}u);')
        for i,(s,c) in enumerate(parents):assertions.append(f'assert(s->parents[{i}].source=={s}u && s->parents[{i}].config=={c}u);')
        assertions.append('}')
    rcg=public['clk-rcg2.c']
    # These three function bodies are compiled verbatim from the pinned source.
    # Kernel services below are explicit host fixtures; MND is zero on all five
    # clocks, so touching its regmap path aborts rather than returning success.
    source='''// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <cstdlib>
#include <cerrno>
namespace PublicReference {
using u32=uint32_t;
constexpr u32 CFG_SRC_SEL_MASK=7u<<8,CFG_SRC_SEL_SHIFT=8,CFG_MODE_MASK=3u<<12,CFG_MODE_SHIFT=12,CFG_SRC_DIV_SHIFT=0;
#define BIT(x) (1u<<(x))
#define RCG_M_OFFSET(x) 8u
#define RCG_N_OFFSET(x) 12u
static_assert(EINVAL==22,"Source/native EINVAL value");
struct freq_tbl {unsigned long freq;u32 src,pre_div;};
struct clk_rcg2;
struct clk_hw {clk_rcg2 *rcg;bool prepared,enabled;};
struct clk_rcg2 {bool enable_safe_config;unsigned long current_freq;u32 mnd_width,hid_width;
    const freq_tbl *freq_tbl;struct {void *regmap;} clkr;};
static clk_rcg2 *to_clk_rcg2(clk_hw *hw){return hw->rcg;}
static bool clk_hw_is_prepared(clk_hw *hw){return hw->prepared;}
static bool clk_hw_is_enabled(clk_hw *hw){return hw->enabled;}
static void regmap_read(void *,u32,u32 *){std::abort();}
static unsigned long mult_frac(unsigned long x,unsigned long n,unsigned long d){return (x/d)*n+((x%d)*n)/d;}
static const freq_tbl cxo_f{19200000,0,1};
'''
    source += 'static const struct freq_tbl *'+function(public['common.c'],'qcom_find_freq')+'\n'
    source += 'static unsigned long '+function(rcg,'calc_rate')+'\n'
    source += 'static unsigned long '+function(rcg,'__clk_rcg2_recalc_rate')+'\n'
    source += '''static uint64_t recalc(const ZornGen7Clock::RcgSourceData &data,uint32_t cfg,bool prepared,bool enabled,uint64_t parent,uint64_t &cached) {
    freq_tbl rows[16]{};assert(data.rate_count<16);
    for(size_t i=0;i<data.rate_count;++i)rows[i]={data.rates[i].frequency,data.rates[i].source,data.rates[i].pre_div};
    clk_rcg2 rcg{data.safe_config,cached,0,5,rows,{nullptr}};clk_hw hw{&rcg,prepared,enabled};
    auto result=__clk_rcg2_recalc_rate(&hw,parent,cfg);cached=rcg.current_freq;return result;
}
}
static void check_public_metadata(){
'''+''.join(assertions)+'}\n'
    path=host/'PublicRcgReference.h';path.write_text(source)
    return metadata


def check_rcg(repo,out,original,modified,run,pin):
    host=out/'rcg-host';host.mkdir()
    runtime=RUNTIME.replace('8192','131072').replace('uint64_t daif=0;',
        'uint64_t daif=0;uint32_t command=UINT32_MAX,polls=0;bool clearUpdate=true;')
    runtime=runtime.replace('auto v=PllTest::state.words[offset/4];',
        '''auto &s=PllTest::state;
    if(offset==s.command && (s.words[offset/4]&1u) && s.clearUpdate && ++s.polls>=2)s.words[offset/4]&=~1u;
    auto v=PllTest::state.words[offset/4];''')
    runtime=runtime.replace('PllTest::state.words[offset/4]=value;',
        '''if(offset==PllTest::state.command && (value&1u))PllTest::state.polls=0;
    PllTest::state.words[offset/4]=value;''')
    runtime+='''
inline void IORecursiveLockLock(IORecursiveLock *p){assert(p && !p->held);p->held=true;PllTest::state.trace.push_back({'L',0,0});}
inline void IORecursiveLockUnlock(IORecursiveLock *p){assert(p && p->held);p->held=false;PllTest::state.trace.push_back({'U',0,0});}
'''
    (host/'PllTestRuntime.h').write_text(runtime)
    for name in ['IOKit/IOLocks.h','libkern/OSAtomic.h','libkern/OSByteOrder.h','kern/clock.h']:
        p=host/name;p.parent.mkdir(parents=True,exist_ok=True);p.write_text('#include "PllTestRuntime.h"\n')
    metadata=reference(repo,host);commands=[]
    for label,source in [('original',original),('modified',modified)]:
        binary=host/label
        args=['clang++','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
            '-fno-omit-frame-pointer','-include',str(host/'PllTestRuntime.h'),'-I',str(source),'-I',str(host),'-I',str(out/'ccf-host')]
        if label=='modified':args.append('-DTEST_VIDEO_RCG=1')
        args += [str(repo/'native/clock/Test/video-rcg.cpp'),*[str(source/('ZornGen7'+n+'.cpp')) for n in
            ('GmuRcg2','GmuRcg2Enable','GmuRcg2Disable','NativeClockRecalc')],'-o',str(binary)]
        commands.append(run(args,repo,host/(label+'-build.log')))
        commands.append(run([str(binary),'0'],repo,host/(label+'-gpu.trace')))
        if label=='modified':commands.append(run([str(binary),'1'],repo,host/'modified-video.trace'))
    assert (host/'original-gpu.trace').read_bytes()==(host/'modified-gpu.trace').read_bytes(),'GPU RCG operation trace changed'
    result=dict(passed=True,commands=commands,metadata=metadata,reference=pin(host/'PublicRcgReference.h'),
        traces=[pin(host/n) for n in ('original-gpu.trace','modified-gpu.trace','modified-video.trace')],
        limits='Actual native leaves/recalc and source reference on synthetic MMIO/cells. Does not prove full CCF registration, parent propagation, physical clocks or VPU startup.')
    (host/'result.json').write_text(json.dumps(result,indent=2)+'\n')
    return result
