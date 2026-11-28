"""Compare old GPU PLL behavior and new video identities using native source."""
import json
from pathlib import Path
import re


RUNTIME = r'''#pragma once
#include <array>
#include <vector>
#include <cassert>
#include <cstdint>
#include <cstddef>
namespace PllTest {
struct Event {char kind;uint32_t at,value;bool operator==(const Event &x)const{return kind==x.kind && at==x.at && value==x.value;}};
struct State {std::array<uint32_t,8192> words{};std::vector<Event> trace;uint64_t daif=0;bool vddReturned=true;int vddRaw=0;bool preemption=true,interruptContext=false,interrupts=true;};
extern State state;
}
#define __builtin_arm_rsr64(x) (PllTest::state.daif)
struct IORecursiveLock {bool held=false;};
inline bool IORecursiveLockHaveLock(IORecursiveLock *p){return p && p->held;}
inline uint32_t OSReadLittleInt32(const volatile void *p,size_t offset) {
    assert(p==PllTest::state.words.data() && !(offset&3) && offset<sizeof(PllTest::state.words));
    auto v=PllTest::state.words[offset/4];PllTest::state.trace.push_back({'R',uint32_t(offset),v});return v;
}
inline void OSWriteLittleInt32(volatile void *p,size_t offset,uint32_t value) {
    assert(p==PllTest::state.words.data() && !(offset&3) && offset<sizeof(PllTest::state.words));
    PllTest::state.words[offset/4]=value;PllTest::state.trace.push_back({'W',uint32_t(offset),value});
}
inline void OSSynchronizeIO(){PllTest::state.trace.push_back({'B',0,0});}
inline void delay_for_interval_with_leeway(uint32_t delay,uint32_t leeway,uint32_t scale) {
    assert(leeway==0 && scale==1000);PllTest::state.trace.push_back({'D',delay,0});
}
'''


def check_configuration(repo, out, modified, run, pin):
    host=out/'configuration-host';host.mkdir()
    (host/'PllTestRuntime.h').write_text(RUNTIME.replace('8192','16384'))
    (host/'ZornGen7ClockVddPrepare.h').write_text(VDD)
    for name in ['IOKit/IOTypes.h','IOKit/IOLocks.h','libkern/OSAtomic.h','libkern/OSByteOrder.h']:
        p=host/name;p.parent.mkdir(parents=True,exist_ok=True);p.write_text('#include "PllTestRuntime.h"\n')
    (host/'kern').mkdir()
    (host/'kern/sched_prim.h').write_text('''#pragma once
#include "PllTestRuntime.h"
inline bool preemption_enabled(){return PllTest::state.preemption;}
inline bool ml_at_interrupt_context(){return PllTest::state.interruptContext;}
inline bool ml_get_interrupts_enabled(){return PllTest::state.interrupts;}
''')
    (host/'machine').mkdir()
    (host/'machine/machine_routines.h').write_text('#include <kern/sched_prim.h>\n')
    (host/'IOKit/IOMemoryDescriptor.h').write_text('''#pragma once
#include "PllTestRuntime.h"
#include "ZornIrisResources.h"
constexpr unsigned kIOMapCacheMask=0xf00,kIOMapInhibitCache=0x100;
class IOMemoryMap {
public:
    uintptr_t address=reinterpret_cast<uintptr_t>(PllTest::state.words.data());
    uint64_t physical=ZORN_IRIS_VIDEOCC_BASE,length=ZORN_IRIS_VIDEOCC_BYTES;
    unsigned options=kIOMapInhibitCache;
    uintptr_t getVirtualAddress()const{return address;}
    uint64_t getPhysicalAddress()const{return physical;}
    uint64_t getLength()const{return length;}
    unsigned getMapOptions()const{return options;}
};
''')
    binary=host/'configuration'
    args=['clang++','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
          '-fno-omit-frame-pointer','-I',str(modified),'-I',str(host),'-I',str(repo/'native/video/board'),
          str(repo/'native/ios26-video/Test/pll-configuration.cpp'),
          str(repo/'native/ios26-video/IrisPllConfiguration26.cpp'),'-o',str(binary)]
    commands=[run(args,repo,host/'build.log'),run([str(binary)],repo,host/'run.log')]
    receipt=dict(passed=True,commands=commands,case_count=19,
                 limits='Synthetic IOKit/MMIO only; caller power, real mapping lifetime and hardware not qualified.')
    (out/'configuration-host.json').write_text(json.dumps(receipt,indent=2)+'\n')
    return receipt
VDD = r'''#pragma once
#include "PllTestRuntime.h"
namespace ZornGen7Rpmh {
struct ActualClockVddFields {IORecursiveLock *ccf_prepare_lock;};
struct ClockVddResult {bool forward_return_available;int forward_return;};
class ClockVddPrepare {
public:
    ActualClockVddFields fields_;
    ClockVddPrepare(const ActualClockVddFields &f):fields_(f){}
    ClockVddResult prepareFromActualCcfState(){PllTest::state.trace.push_back({'V',0,0});return {PllTest::state.vddReturned,PllTest::state.vddRaw};}
    ClockVddResult prepareWithActualHeldGate(IORecursiveLock *){return prepareFromActualCcfState();}
};
}
'''


def check_pll(repo, out, original, modified, run, pin):
    host=out/'host';host.mkdir()
    (host/'PllTestRuntime.h').write_text(RUNTIME)
    (host/'ZornGen7ClockVddPrepare.h').write_text(VDD)
    for name in ['IOKit/IOLocks.h','libkern/OSAtomic.h','libkern/OSByteOrder.h','kern/clock.h']:
        path=host/name;path.parent.mkdir(parents=True,exist_ok=True);path.write_text('#include "PllTestRuntime.h"\n')
    commands=[]
    test=repo/'native/clock/Test/pll-native.cpp'
    for label,source in [('original',original),('modified',modified)]:
        binary=host/label
        args=['clang++','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
              '-fno-omit-frame-pointer','-include',str(host/'PllTestRuntime.h'),
              '-I',str(source),'-I',str(host),'-I',str(repo/'native/clock')]
        if label=='modified':args.append('-DTEST_VIDEO_IDENTITIES=1')
        args += [str(test),*[str(source/f'ZornGen7GmuPll1{n}.cpp') for n in ['Prepare','Rate','Enable','Disable']],'-o',str(binary)]
        commands.append(run(args,repo,host/(label+'-build.log')))
        commands.append(run([str(binary),'0'],repo,host/(label+'-gpu.trace')))
        if label=='modified':commands.append(run([str(binary),'1'],repo,host/'modified-video.trace'))
    traces=[(host/n).read_bytes() for n in ['original-gpu.trace','modified-gpu.trace','modified-video.trace']]
    assert traces[0]==traces[1]==traces[2], 'native PLL trace regression'
    # Bind board initialization values to the actual public source declarations,
    # not values inferred from firmware or from a test fixture.
    spec=json.loads((repo/'native/ios26-video/CLOCK-SOURCES.json').read_text())
    source=Path(next(x['path'] for x in spec['public_sources'] if x['path'].endswith('/videocc-pineapple.c')))
    text=source.read_text(); assertions=[];configs=[]
    for index in range(2):
        pattern=rf'static const struct alpha_pll_config video_cc_pll{index}_config = \{{(.*?)\n\}};'
        body=re.search(pattern,text,re.S).group(1)
        fields=dict((name,int(value,0)) for name,value in re.findall(r'\.(\w+)\s*=\s*(0[xX][0-9a-fA-F]+|\d+)\s*,',body))
        configs.append(fields)
        assertions.append(f'auto c{index}=ZornVideoPll::configuration<ZornGen7Clock::NativePll1Configuration>({index});')
        assertions.extend(f'assert(c{index}.{name}=={value}u);' for name,value in fields.items())
    fixture=host/'board-config.cpp';fixture.write_text('#include "PllTestRuntime.h"\n#include "ZornGen7GmuPll1Prepare.h"\n#include "ZornVideoPllConfiguration.h"\nint main(){'+''.join(assertions)+'}\n')
    binary=host/'board-config'
    commands.append(run(['clang++','-std=c++17','-Wall','-Wextra','-Werror','-I',str(modified),'-I',str(host),
        '-I',str(repo/'native/video/board'),str(fixture),'-o',str(binary)],repo,host/'board-config-build.log'))
    commands.append(run([str(binary)],repo,host/'board-config-run.log'))
    configuration=check_configuration(repo,out,modified,run,pin)
    receipt=dict(passed=True,case_count=514,original_trace=pin(host/'original-gpu.trace'),
                 modified_gpu_trace=pin(host/'modified-gpu.trace'),video_trace=pin(host/'modified-video.trace'),
                 board_configurations=configs,commands=commands,configuration=configuration,
                 limits='Synthetic MMIO/VDD boundaries; no regulator, physical clock, CCF registration or hardware qualification.')
    (out/'pll-host.json').write_text(json.dumps(receipt,indent=2)+'\n')
    return receipt
