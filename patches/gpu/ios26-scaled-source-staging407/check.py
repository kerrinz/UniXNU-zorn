#!/usr/bin/env python3
"""Exercise the actual staged-source branch and compare held CPU time."""

import argparse
import hashlib
import json
from pathlib import Path
import runpy
import subprocess


HERE=Path(__file__).resolve().parent


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source',type=Path,required=True)
    parser.add_argument('--out',type=Path,required=True)
    args=parser.parse_args()
    source,out=args.source.resolve(),args.out.resolve()
    out.mkdir(parents=True)
    framebuffer=source/'MiniIOMobileFramebuffer.cpp'
    text=framebuffer.read_text()
    parts=[('static bool houji26SurfaceStorage(', '\nstatic bool houji26AcquireSurface('),
           ('static bool zorn26FullRect407(', '\n#endif'),
           ('static constexpr size_t ZornScaledStageBytes407', '\n\n')]
    fragments=[]
    for begin,end in parts:
        start=text.index(begin)
        fragment=text[start:text.index(end,start)]
        fragments.append(fragment)
    (out/'source.inc').write_text('\n'.join(fragments)+'\n')
    stage=text.index('    const uint8_t *stagedSource = nullptr;')
    (out/'stage.inc').write_text(text[stage:text.index('    // Invalidate the CPU-copy view',stage)])
    assert text.count('job.pixels = sourceOverride ? sourceOverride : s->pixels();')==1
    assert text.count('layer == 0 ? stagedSource : nullptr')==1
    assert text.index('fb->fZornScaledStage407 = nullptr;')<text.index('if (input.stage) IODeleteData(')
    extract=runpy.run_path(str(HERE.with_name('ios26-atomic-row-claims382')/'check.py'))['extract']
    extract(framebuffer,out)
    results={}
    for label,sanitizer in (('benchmark',None),('bounds','address,undefined'),('threads','thread')):
        binary=out/label
        command=['xcrun','clang++','-std=c++17','-O2','-g','-mno-implicit-float','-fno-strict-aliasing',
                 '-DZORN_IOS26=1','-I',str(out),'-I',str(source)]
        if sanitizer:
            command+=['-fsanitize='+sanitizer,'-fno-sanitize-recover=all']
        command += [str(HERE/'check.cpp'),'-o',str(binary)]
        subprocess.run(command,check=True)
        invocation=[str(binary)]+(['--check-only'] if sanitizer else [])
        observed=subprocess.check_output(invocation,text=True,timeout=20).strip()
        values=tuple(map(float,observed.split()))
        assert len(values)==3
        results[label]=dict(command=command,invocation=invocation)
        if not sanitizer:
            results[label].update(medians_ms=dict(zip(('v406_issuer_held','v407_issuer_held','v407_total_cpu'),
                                                      values,strict=True)),trials=21,warmup=3)
            assert values[1] < values[0]
    record=dict(passed=True,source=str(framebuffer),sha256=hashlib.sha256(framebuffer.read_bytes()).hexdigest(),
                all_pixels_equal=True,concurrent_producer_mutation=True,refusal_and_expiry=True,**results)
    (out/'result.json').write_text(json.dumps(record,indent=2,sort_keys=True)+'\n')
    print(json.dumps(results['benchmark']['medians_ms']))


if __name__=='__main__':
    main()
