#!/usr/bin/env python3
"""Run actual native NULL-table callbacks without a voltage/MMIO success fixture.

The selected full build stays immutable. This is an additional host-only check;
it does not relabel that build's original tests or produce a new native kernel.
"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess


def pin(path):
    return dict(path=str(path.resolve()),sha256=hashlib.sha256(path.read_bytes()).hexdigest())


def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--build',type=Path,required=True)
    ap.add_argument('--out',type=Path,required=True)
    args=ap.parse_args();repo=Path(__file__).resolve().parents[1]
    build=args.build.resolve();out=args.out.resolve();out.mkdir(parents=True,exist_ok=False)
    spec=json.loads((repo/'native/ios26-video/CCF-SOURCES.json').read_text())
    declarations=next(x for x in spec['host_headers'] if x['path'].endswith('/ZornGen7ClockVddPrepare.h'))
    header=Path(declarations['path']);assert pin(header)['sha256']==declarations['sha256']
    interface=json.loads((repo/'native/ios26-video/INTERFACE-SOURCES.json').read_text())
    base=Path(interface['native_files'][0]['path']).parent
    # Existing native functions are fixed sources, not reconstructed binaries.
    prepare=repo.parent/'out/zorn/ios26-feasibility-20261107/source/os/ios26/k80-gpu-clock-closure-candidate/k80/runtime/startup/ZornGen7ClockVddPrepare.cpp'
    unprepare=base/'ZornGen7ClockVddUnprepare.cpp'
    unprepare_h=base/'ZornGen7ClockVddUnprepare.h'
    for path,digest in [(prepare,'6bb04f638c6d200469159d4a140c45681f51804164c4ea418b4624d84c2a0d94'),
                        (unprepare,'78a702ca0dd85ecd906ba99269dd59f4d73cbf8e56661553beb64798aab3f29d'),
                        (unprepare_h,'630363cb635bfe5c58921926cc964a2bfd44e32a54fc71be63b3f6ab3436ac80')]:
        assert pin(path)['sha256']==digest,path
    native=(build/'clocks');host=native/'ccf-host'
    (out/'PllTestRuntime.h').write_bytes((host/'PllTestRuntime.h').read_bytes())
    h=header.read_text();body=h[h.index('struct ActualVddClassFields {'):h.rindex('\n}')]
    (out/header.name).write_text('''#pragma once
#include "PllTestRuntime.h"
struct IOLock {};
namespace ZornGen7Clock {class NativeGpuccProxyVote;class NativeGccGpuPrefix;class NativeCcfPrepare;class GmuPll1Prepare;class NativeCcfUnprepare;}
namespace ZornGen7Rpmh {class NativeVddRail;struct CoreVoltageResult {};struct CoreEnableResult {};
'''+body+'\n}\n')
    text=prepare.read_text();helpers=text[text.index('namespace {'):text.index('NativeVddRail::NativeVddRail')]
    methods=text[text.index('ClockVddPrepare::ClockVddPrepare'):]
    (out/prepare.name).write_text('#include "ZornGen7ClockVddPrepare.h"\nnamespace ZornGen7Rpmh {\n'+helpers+methods)
    (out/unprepare.name).write_bytes(unprepare.read_bytes())
    (out/unprepare_h.name).write_bytes(unprepare_h.read_bytes())
    (out/'ZornGen7ClockVddRateChange.h').write_bytes((host/'ZornGen7ClockVddRateChange.h').read_bytes())
    commands=[];inputs=[header,prepare,unprepare,unprepare_h,host/'PllTestRuntime.h',
        host/'ZornGen7ClockVddRateChange.h',repo/'native/clock/Test/interface-null-vdd.cpp',Path(__file__).resolve()]
    def run(cmd,log):
        p=subprocess.run(cmd,cwd=repo,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
        log.write_bytes(p.stdout);commands.append(dict(command=cmd,exit_code=p.returncode,log=pin(log)))
        if p.returncode:raise RuntimeError(f'check failed; see {log}')
    # The complete build also contains concrete MMCX/VDD headers. This host
    # suite intentionally isolates class calls (abort) and compiles the actual
    # NULL-table method bodies, so its declared fixture takes include priority.
    extra=[]
    for label in ('original','modified'):
        source=native/label;binary=out/label
        callback=source/'ZornGen7ClockVddRateChange.cpp'
        inputs.extend([source/'ZornGen7NativeClockRound.h',callback])
        cmd=['clang++','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
             '-fno-omit-frame-pointer','-include',str(out/'PllTestRuntime.h'),'-I',str(out),'-I',str(source),'-I',str(host)]
        if label=='modified':
            cmd.append('-DTEST_VIDEO_INTERFACE=1')
            if 'MiCodeVideoAhbRcg2' in (source/'ZornGen7NativeClockRound.h').read_text():
                cmd.append('-DTEST_VIDEO_RCG=1');extra=['video-ahb','video-xo']
            if 'MiCodeVideoBranch2' in (source/'ZornGen7NativeClockRound.h').read_text():
                cmd.append('-DTEST_VIDEO_BRANCH=1');extra.append('video-branches')
        cmd += [str(repo/'native/clock/Test/interface-null-vdd.cpp'),str(out/prepare.name),
                str(out/unprepare.name),str(callback),'-o',str(binary)]
        run(cmd,out/(label+'-build.log'));run([str(binary)],out/(label+'.trace'))
        if label=='modified':
            for i,name in enumerate(extra,1):
                run([str(binary),str(i)],out/(name+'.trace'))
                assert (out/'original.trace').read_bytes()==(out/(name+'.trace')).read_bytes()
    assert (out/'original.trace').read_bytes()==(out/'modified.trace').read_bytes()
    result=dict(passed=True,inputs=[pin(p) for p in inputs],commands=commands,
        exact_build_result=pin(build/'result.json'),old_cxo_video_traces_identical=True,
        scope='Actual prepare methods extracted verbatim; full unprepare and PRE/POST sources. Synthetic locks/DAIF; voltage class calls abort.',
        additional_video_rcg_null_tables=extra,
        hardware_qualified=False,native_build_repeated=False)
    # Keep the test inputs after future repository edits.
    archive=out/'source-inputs';archive.mkdir()
    for i,p in enumerate(inputs):
        target=archive/(f'{i:02d}-'+p.name);target.write_bytes(p.read_bytes());result['inputs'][i]['archive']=pin(target)
    (out/'result.json').write_text(json.dumps(result,indent=2)+'\n')
    print('PASS: actual NULL-table callbacks and unchanged old CXO trace; no hardware access')


if __name__=='__main__':main()
