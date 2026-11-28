"""Exercise real native CCF PLL arithmetic/reads with isolated host boundaries."""
import json
from pathlib import Path
import re
from iris_clock_validation import RUNTIME


def check_vdd(repo,out,original,modified,run,pin):
    host=out/'ccf-host';vdd=host/'vdd';vdd.mkdir()
    text=(host/'ZornGen7ClockVddPrepare.h').read_text()
    begin=text.index('struct ActualVddClassFields {');end=text.index('enum class ClockVddAssessment')
    (vdd/'ZornGen7ClockVddPrepare.h').write_text('''#pragma once
#include "PllTestRuntime.h"
struct IOLock {};
namespace ZornGen7Clock {class NativeGpuccProxyVote;class NativeGccGpuPrefix;}
namespace ZornGen7Rpmh {
class NativeVddRail;struct CoreVoltageResult {};struct CoreEnableResult {};
'''+text[begin:end]+'\n}\n')
    (vdd/'ZornGen7ClockVddRateChange.h').write_bytes((host/'ZornGen7ClockVddRateChange.h').read_bytes())
    commands=[]
    for label,source in [('original',original),('modified',modified)]:
        binary=vdd/label
        args=['clang++','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
            '-fno-omit-frame-pointer','-include',str(host/'PllTestRuntime.h'),'-I',str(source),'-I',str(vdd),'-I',str(host)]
        if label=='modified':args.append('-DTEST_VIDEO_CCF=1')
        args += [str(repo/'native/clock/Test/ccf-vdd.cpp'),str(source/'ZornGen7ClockVddRateChange.cpp'),'-o',str(binary)]
        commands.append(run(args,repo,vdd/(label+'-build.log')))
        commands.append(run([str(binary),'0'],repo,vdd/(label+'-gpu.trace')))
        if label=='modified':commands.append(run([str(binary),'1'],repo,vdd/'modified-video.trace'))
    traces=[vdd/n for n in ['original-gpu.trace','modified-gpu.trace','modified-video.trace']]
    assert len({p.read_bytes() for p in traces})==1,'CCF VDD PRE/POST regression'
    result=dict(passed=True,commands=commands,traces=[pin(p) for p in traces],case_count=160,
        limits='Actual PRE/POST callback and class declaration fields; class vote is a fault-injected fixture,not physical regulator or full CCF lifecycle proof.')
    (out/'ccf-vdd-host.json').write_text(json.dumps(result,indent=2)+'\n')
    return result


def check_ccf(repo,out,original,modified,run,pin):
    host=out/'ccf-host';host.mkdir()
    spec=json.loads((repo/'native/ios26-video/CCF-SOURCES.json').read_text())
    runtime=RUNTIME+'''
inline void IORecursiveLockLock(IORecursiveLock *p){assert(p && !p->held);p->held=true;PllTest::state.trace.push_back({'L',0,0});}
inline void IORecursiveLockUnlock(IORecursiveLock *p){assert(p && p->held);p->held=false;PllTest::state.trace.push_back({'U',0,0});}
'''
    (host/'PllTestRuntime.h').write_text(runtime)
    for name in ['IOKit/IOLocks.h','libkern/OSAtomic.h','libkern/OSByteOrder.h']:
        p=host/name;p.parent.mkdir(parents=True,exist_ok=True);p.write_text('#include "PllTestRuntime.h"\n')
    for item in spec['host_headers']:
        p=Path(item['path']);assert pin(p)['sha256']==item['sha256'],p
        (host/p.name).write_bytes(p.read_bytes())
    # Round references registry and divider methods outside the PLL branch.
    # These boundaries abort if reached; no success or parent is fabricated.
    (host/'ZornGen7NativeClockRegistry.h').write_text('''#pragma once
#include <cstdlib>
namespace ZornGen7Clock {
class NativeClockRegistry {
public: bool roundParent(NativeClockRound &,uint8_t,NativeClockRound *&){std::abort();}
};
}
''')
    commands=[]
    for label,source in [('original',original),('modified',modified)]:
        # Same declarations as the selected real native headers, including
        # the original enum prefix. Only appended members may differ.
        binary=host/label
        args=['clang++','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
            '-fno-omit-frame-pointer','-include',str(host/'PllTestRuntime.h'),'-I',str(source),'-I',str(host)]
        if label=='modified':args.append('-DTEST_VIDEO_CCF=1')
        args += [str(repo/'native/clock/Test/ccf-pll.cpp'),str(source/'ZornGen7NativeClockRound.cpp'),
                 str(source/'ZornGen7NativeClockRecalc.cpp'),'-o',str(binary)]
        commands.append(run(args,repo,host/(label+'-build.log')))
        commands.append(run([str(binary),'0'],repo,host/(label+'-gpu.trace')))
        if label=='modified':commands.append(run([str(binary),'1'],repo,host/'modified-video.trace'))
    traces=[host/n for n in ['original-gpu.trace','modified-gpu.trace','modified-video.trace']]
    assert len({p.read_bytes() for p in traces})==1,'CCF round/recalc regression'
    for file,enum in [('ZornGen7NativeClockRound.h','NativeRateOps'),('ZornGen7NativeCcfPrepare.h','NativePrepareOps')]:
        def members(root):
            s=re.search(r'enum class '+enum+r' : uint32_t \{(.*?)\};',(root/file).read_text(),re.S).group(1)
            return [v.strip() for v in s.split(',')]
        a,b=members(original),members(modified)
        expected=['MiCodeVideoPll0LucidOle','MiCodeVideoPll1LucidOle',
            'MiCodeGccVideoAxi0Branch2' if enum=='NativeRateOps' else 'MiCodeGccVideoAxi0Regmap']
        expected += ['MiCodeVideo'+kind+('Rcg2' if enum=='NativeRateOps' else 'Rcg2Regmap')
                     for kind in ('Ahb','Mvs0','Mvs1','Sleep','Xo')]
        expected += ['MiCodeVideo'+kind+('ReadOnlyDiv' if enum=='NativeRateOps' else 'DivNoPrepare')
                     for kind in ('Mvs0','Mvs0c','Mvs1','Mvs1c')]
        expected.append('MiCodeVideoBranch2' if enum=='NativeRateOps' else 'MiCodeVideoBranch2Regmap')
        assert b[:len(a)]==a and b[len(a):]==expected
    vdd=check_vdd(repo,out,original,modified,run,pin)
    result=dict(passed=True,commands=commands,traces=[pin(p) for p in traces],case_count=288,vdd=vdd,
        enum_prefixes_preserved=True,
        limits='Actual round/recalc only; registry/divider calls abort. Synthetic CCF cells/MMIO,not full registration,set-rate,VDD/lifecycle,hardware or startup proof.')
    (out/'ccf-host.json').write_text(json.dumps(result,indent=2)+'\n')
    return result
