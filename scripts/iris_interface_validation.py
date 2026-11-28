"""Exercise source VIDEO_AXI callbacks and the production board power sequence."""
import json
from pathlib import Path
from iris_clock_validation import RUNTIME


def check_interface(repo,folder,original,modified,run,pin):
    out=folder/'interface-host';out.mkdir()
    spec=json.loads((repo/'native/ios26-video/INTERFACE-SOURCES.json').read_text())
    cpp=next(Path(x['path']) for x in spec['native_files'] if x['path'].endswith('ZornGen7GmuAuxClockBranch.cpp'))
    header=cpp.with_suffix('.h');(out/header.name).write_bytes(header.read_bytes())
    (out/'PllTestRuntime.h').write_text(RUNTIME.replace('8192','131072'))
    for name in ('kern/clock.h','libkern/OSAtomic.h','libkern/OSByteOrder.h'):
        p=out/name;p.parent.mkdir(parents=True,exist_ok=True);p.write_text('#include "PllTestRuntime.h"\n')
    test=repo/'native/clock/Test/video-interface-branch.cpp';commands=[]
    for label,source in (('original',original),('modified',modified)):
        binary=out/label
        cmd=['clang++','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
            '-fno-omit-frame-pointer','-include',str(out/'PllTestRuntime.h'),'-I',str(source),'-I',str(out)]
        if label=='modified':cmd+=['-DTEST_VIDEO_INTERFACE=1']
        cmd += [str(test),str(source/'ZornGen7GmuAuxClockBranch.cpp'),'-o',str(binary)]
        commands.append(run(cmd,repo,out/(label+'-build.log')))
        commands.append(run([str(binary),'0'],repo,out/(label+'-gpu.trace')))
        if label=='modified':commands.append(run([str(binary),'1'],repo,out/'modified-video.trace'))
    assert (out/'original-gpu.trace').read_bytes()==(out/'modified-gpu.trace').read_bytes()
    owner_test=repo/'native/ios26-video/Test/interface-owner.cpp';owner_binary=out/'owner-check'
    commands.append(run(['clang++','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
        '-fno-omit-frame-pointer',str(owner_test),'-o',str(owner_binary)],repo,out/'owner-build.log'))
    commands.append(run([str(owner_binary)],repo,out/'owner-run.log'))
    result=dict(passed=True,commands=commands,inputs=[pin(header),pin(test),pin(owner_test),
        pin(repo/'native/ios26-video/Test/resource-fixture.h'),pin(Path(__file__).resolve())],
        old_gpu_trace_identical=True,hardware_qualified=False,
        limits='Real branch leaf and MMIO sequencing under synthetic IRQ/MMIO; not full CCF/provider/device execution.')
    (out/'result.json').write_text(json.dumps(result,indent=2)+'\n')
    return result
