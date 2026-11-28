"""Compare real branch leaves to pinned MiCode branch2, and unchanged GPU traces."""
import json,re
from pathlib import Path
from iris_clock_validation import RUNTIME
from iris_rcg_validation import function
from iris_branch_sources import ROWS,identity


def reference(repo,out):
    spec=json.loads((repo/'native/ios26-video/BRANCH-SOURCES.json').read_text())
    src={Path(p['path']).name:Path(p['path']).read_text() for p in spec['public_files']}
    rows=[];checks=[]
    for kind,label,_,_,parent in ROWS:
        name='video_cc_'+label+'_clk'
        b=re.search(r'static struct clk_branch '+name+r' = \{(.*?)\n\};',src['videocc-pineapple.c'],re.S).group(1)
        def field(n):return re.search(r'\.'+n+r'\s*=\s*([^,\n]+)',b).group(1).strip()
        byte=int(field('halt_reg'),0);assert byte==int(field('enable_reg'),0)
        mode=field('halt_check');assert mode in ('BRANCH_HALT','BRANCH_HALT_VOTED')
        hwcg=int(field('hwcg_reg'),0) if '.hwcg_reg' in b else 0
        bit=int(field('hwcg_bit')) if hwcg else 0
        assert (not hwcg or hwcg==byte) and field('enable_mask')=='BIT(0)' and field('num_parents')=='1'
        assert field('flags')=='CLK_SET_RATE_PARENT' and field('ops')=='&clk_branch2_ops' and '.vdd_data' not in b
        actual_parent=re.search(r'&([a-z0-9_]+)\.clkr.hw',b).group(1)
        expected='video_cc_xo_clk_src' if parent=='Xo' else 'video_cc_'+parent.lower()+('_div2_div_clk_src' if parent.endswith('c') else '_div_clk_src')
        assert actual_parent==expected
        rows.append(dict(name=name,byte=byte,halt=mode,hwcg=hwcg,hwcg_bit=bit,parent=actual_parent))
        checks.append('{auto *d=videoClockBranchData(GccGpuBranchSource::'+identity(kind)+');assert(d && d->byte=='+str(byte)+' && d->hwcg_mask=='+str((1<<bit) if hwcg else 0)+' && d->flags==4 && d->parent_count==1 && d->voted=='+str(mode=='BRANCH_HALT_VOTED').lower()+' && d->plain_halt=='+str(mode=='BRANCH_HALT').lower()+');assert(!std::strcmp(videoClockBranchName(GccGpuBranchSource::'+identity(kind)+'),"'+name+'"));}')
    defs='\n'.join(l for l in src['clk-branch.h'].splitlines() if l.startswith('#define BRANCH_'))
    defs+='\n'+'\n'.join(l for l in src['clk-branch.c'].splitlines() if l.startswith('#define BRANCH_'))
    text='''// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <cstring>
#include <cerrno>
namespace PublicReference {
using u32=uint32_t;
#define BIT(x) (1u<<(x))
#define WARN_CLK(...) ((void)0)
'''+defs+'''
struct clk_branch;struct clk_hw {clk_branch *branch;uint64_t rate;};
struct clk_regmap {clk_hw hw;void *regmap;u32 enable_reg,enable_mask;bool enable_is_inverted;};
struct clk_branch {u32 halt_reg,halt_check,hwcg_reg,hwcg_bit;clk_regmap clkr;};
static clk_branch *to_clk_branch(clk_hw *p){return p->branch;}
static clk_regmap *to_clk_regmap(clk_hw *p){return &p->branch->clkr;}
static uint64_t clk_hw_get_rate(const clk_hw *p){return p->rate;}
static int max(int a,int b){return a>b?a:b;}
static void udelay(unsigned n){delay_for_interval_with_leeway(n,0,1000);}
static void regmap_read(void *p,u32 at,u32 *v){*v=OSReadLittleInt32(p,at);OSSynchronizeIO();}
static int regmap_update_bits(void *p,u32 at,u32 mask,u32 v){u32 old;regmap_read(p,at,&old);u32 next=(old&~mask)|(v&mask);if(next!=old){OSSynchronizeIO();OSWriteLittleInt32(p,at,next);}return 0;}
'''
    for ret,name,file in [('int','clk_enable_regmap','clk-regmap.c'),('void','clk_disable_regmap','clk-regmap.c'),
        ('bool','clk_branch_in_hwcg_mode','clk-branch.c'),('bool','clk_branch2_check_halt','clk-branch.c'),
        ('int','get_branch_timeout','clk-branch.c'),('int','clk_branch_wait','clk-branch.c'),
        ('int','clk_branch_toggle','clk-branch.c'),('int','clk_branch2_enable','clk-branch.c'),('void','clk_branch2_disable','clk-branch.c')]:
        text+='static '+ret+' '+function(src[file],name)+'\n'
    text+='struct Meta {const char *name;uint32_t byte,halt,hwcg,bit;};\nstatic const Meta meta[]={'+','.join('{"'+r['name']+'",'+str(r['byte'])+','+r['halt']+','+str(r['hwcg'])+','+str(r['hwcg_bit'])+'}' for r in rows)+'};\n}\nstatic void check_public_metadata(){'+''.join(checks)+'}\n'
    (out/'PublicBranchReference.h').write_text(text)
    return rows


def check_branches(repo,folder,original,modified,run,pin):
    out=folder/'branch-host';out.mkdir()
    runtime=RUNTIME.replace('8192','131072').replace('uint64_t daif=0;',
        'uint64_t daif=0;uint32_t at=UINT32_MAX,reads=0,changeAfter=0;bool enabling=false;')
    runtime=runtime.replace('auto v=PllTest::state.words[offset/4];', '''auto &s=PllTest::state;
    if(offset==s.at && ++s.reads==s.changeAfter){if(s.enabling)s.words[offset/4]&=~(1u<<31);else s.words[offset/4]|=1u<<31;}
    auto v=s.words[offset/4];''')
    (out/'PllTestRuntime.h').write_text(runtime)
    for name in ('kern/clock.h','libkern/OSAtomic.h','libkern/OSByteOrder.h'):
        p=out/name;p.parent.mkdir(parents=True,exist_ok=True);p.write_text('#include "PllTestRuntime.h"\n')
    metadata=reference(repo,out);commands=[];test=repo/'native/clock/Test/video-branch.cpp'
    for label,source in (('original',original),('modified',modified)):
        binary=out/label
        cmd=['clang++','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-omit-frame-pointer',
             '-include',str(out/'PllTestRuntime.h'),'-I',str(source),'-I',str(out)]
        if label=='modified':cmd+=['-DTEST_VIDEO_BRANCH=1']
        commands.append(run(cmd+[str(test),str(source/'ZornGen7GccGpuBranch.cpp'),'-o',str(binary)],repo,out/(label+'-build.log')))
        commands.append(run([str(binary),'0'],repo,out/(label+'-gpu.trace')))
        if label=='modified':commands.append(run([str(binary),'1'],repo,out/'video.log'))
    assert (out/'original-gpu.trace').read_bytes()==(out/'modified-gpu.trace').read_bytes()
    result=dict(passed=True,commands=commands,metadata=metadata,reference=pin(out/'PublicBranchReference.h'),
        test=pin(test),runtime=pin(out/'PllTestRuntime.h'),old_gpu_trace_identical=True,hardware_qualified=False,
        scope='Real native branch2 leaves versus verbatim source functions with synthetic regmap/IRQ; native CCF and physical clock execution are separate checks.')
    (out/'result.json').write_text(json.dumps(result,indent=2)+'\n');return result
