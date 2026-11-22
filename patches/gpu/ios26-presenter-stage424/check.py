#!/usr/bin/env python3
"""Exercise ordinary and live present using the actual staged-source and worker lifetime code."""
import argparse
import hashlib
import json
from pathlib import Path
import runpy
import subprocess


HERE = Path(__file__).resolve().parent


def section(text, start, end):
    begin = text.index(start)
    return text[begin:text.index(end, begin)]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--previous', type=Path, required=True)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    out = args.out.resolve()
    out.mkdir(parents=True)
    source = args.source.resolve()/'MiniIOMobileFramebuffer.cpp'
    text = source.read_text()
    prior = (args.previous/'MiniIOMobileFramebuffer.cpp').read_text()
    parts = [section(text, 'static bool houji26SurfaceStorage(', '\n#if defined(ZORN_IOS26)\nstruct ZornSurfaceCache423'),
             section(text, 'struct ZornCacheRows {', 'static bool zorn26AcquireRows421('),
             section(text, 'struct ZornStagedLayer420', '\n#endif'),
             section(text, 'static constexpr size_t ZornScaledStageBytes407', '\nstatic TUNABLE')]
    (out/'snapshot.inc').write_text('\n'.join(parts))
    start = section(text, '    uint8_t *stage = nullptr;\n    if (gFilter', '    ZornPresentCost278 cost278')
    finish = section(text, '    if (stage) {\n        // Every show', '\n#endif')
    (out/'owner-start.inc').write_text(start)
    (out/'owner-finish.inc').write_text(finish)
    assert text.count('IONewData(uint8_t, ZornScaledStageBytes407)')==1
    assert text.count('IODeleteData(stage, uint8_t, ZornScaledStageBytes407)')==1
    scope = section(text, 'IOMobileFramebuffer::presenter(void)', 'bool\nIOMobileFramebuffer::scanout')
    assert scope.index(start) < scope.index('for (;;)') < scope.index('if(terminal)') < scope.index(finish)
    assert scope.index('break; // Keep queued surfaces') < scope.index('MiniIOSurfaceDrop(surfaces[layer]);')
    assert 'fb->fZornScaledStageTrace408.capacity = fb->fZornScaledStage407 ? ZornScaledStageBytes407 : 0;' in text
    for role, code in (('stage',text),('prior-stage',prior)):
        (out/f'{role}.inc').write_text(section(code, '    ZornStagedLayer420 stagedSources[',
                                                    '    // Invalidate the CPU-copy view'))
    (out/'source-selection.inc').write_text(section(text, 'job.pixels = sourceOverride', '\n\tjob.sw'))
    extractor=runpy.run_path(str(HERE.with_name('ios26-atomic-row-claims382')/'check.py'))['extract']
    extractor(source,out)
    checks={}
    for name, sanitizer in [('benchmark',None),('bounds','address,undefined'),('threads','thread')]:
        exe=out/name
        command=['xcrun','clang++','-std=c++17','-O2','-g','-Wall','-Wextra','-Werror','-Wno-unused-variable',
                 '-fno-strict-aliasing','-mno-implicit-float','-DZORN_IOS26=1','-I'+str(out),'-I'+str(source.parent)]
        if sanitizer:
            command+=['-fsanitize='+sanitizer,'-fno-sanitize-recover=all']
        command += [str(HERE/'check.cpp'),'-o',str(exe)]
        subprocess.run(command,check=True)
        run=[str(exe)] + (['--check-only'] if sanitizer else [])
        messages=subprocess.check_output(run,text=True,timeout=30).splitlines()
        print('\n'.join(messages))
        checks[name]=dict(command=command,invocation=run,output=messages)
    result=dict(passed=True,source=str(source),sha256=hashlib.sha256(source.read_bytes()).hexdigest(),
                exact_pixels=True,one_allocation_and_free_per_worker=True,
                ordinary_and_live_share_the_same_scratch=True,synthetic_models=True,checks=checks,
                phone_access=False,physical_screen_fps=None)
    (out/'result.json').write_text(json.dumps(result,indent=2)+'\n')


if __name__=='__main__':
    main()
