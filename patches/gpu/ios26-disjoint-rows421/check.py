#!/usr/bin/env python3
"""Exercise the real multilayer snapshot and drawing source selection."""
import argparse
import hashlib
import json
from pathlib import Path
import runpy
import subprocess


HERE = Path(__file__).resolve().parent


def slice_text(text, first, last):
    start = text.index(first)
    return text[start:text.index(last, start)]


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
    original = (args.previous/'MiniIOMobileFramebuffer.cpp').read_text()
    stages = [slice_text(text, 'static bool houji26SurfaceStorage(', '\n#if defined(ZORN_IOS26)\nstruct ZornCacheProbe421'),
              slice_text(text, 'struct ZornCacheRows', '\n#endif'),
              slice_text(text, 'static constexpr size_t ZornScaledStageBytes407', '\nstatic TUNABLE')]
    (out/'snapshot.inc').write_text('\n'.join(stages).replace(
        slice_text(text, 'static bool zorn26AcquireRows421(', 'struct ZornStagedLayer420'), ''))
    base = 'struct LegacyCacheRows { uint32_t first, end; };\n' + slice_text(
        original, 'static ZornCacheRows zorn26CacheRows(', 'struct ZornStagedLayer420')
    base += slice_text(original, 'static size_t zorn26StageScaledLayers420(', '\n#endif')
    (out/'baseline.inc').write_text(base.replace('ZornCacheRows', 'LegacyCacheRows')
                              .replace('zorn26StageScaledLayers420', 'baselineLayerStage'))
    dep, = (args.previous.parent/'objects').glob('*-MiniIOMobileFramebuffer.d')
    present, = [Path(word) for word in dep.read_text().split() if word.endswith('/HoujiPresent26.h')]
    acquire = slice_text(text, 'struct Zorn26PixelSpan {', '\n#endif\n\nextern "C" void redwood_tl')
    planner = slice_text(text, 'struct ZornCacheRows {', 'struct ZornStagedLayer420')
    macros = [line for line in text.splitlines() if line.startswith(('#define SWAP_LAYERS ', '#define SWAP_SOURCE('))]
    assert len(macros) == 2
    (out/'cache.inc').write_text('\n'.join((*macros, '#define ZORN_IOS26 1', '#if defined(ZORN_IOS26)',
                                         acquire, planner)))
    stage = slice_text(text, '    ZornStagedLayer420 stagedSources[', '    // Invalidate the CPU-copy view')
    assert stage.index('if (bytes)') < stage.index('gpuReadLease->release();') < stage.index('if (deferLiveSwap')
    assert 'stagedSources[layer].pixels, stagedSources[layer].firstRow' in text
    assert 'const auto rows = zorn26CacheRows(source, swap, surfaces, false);' in original
    (out/'stage.inc').write_text(stage)
    (out/'source-selection.inc').write_text(slice_text(text, 'job.pixels = sourceOverride', '\n\tjob.sw'))
    extract = runpy.run_path(str(HERE.with_name('ios26-atomic-row-claims382')/'check.py'))['extract']
    extract(source, out)
    commands = {}
    for label, sanitizer in [('benchmark', None), ('bounds','address,undefined'), ('threads','thread')]:
        exe = out/label
        command = ['xcrun','clang++','-std=c++17','-O2','-g','-Wall','-Wextra','-Werror','-Wno-unused-variable',
                   '-fno-strict-aliasing','-mno-implicit-float','-DZORN_IOS26=1','-I'+str(out),'-I'+str(source.parent)]
        if sanitizer:
            command += ['-fsanitize='+sanitizer,'-fno-sanitize-recover=all']
        command += [str(HERE/'check.cpp'),'-o',str(exe)]
        subprocess.run(command,check=True)
        invocation = [str(exe)] + (['--check-only'] if sanitizer else [])
        results = subprocess.check_output(invocation,text=True,timeout=30).splitlines()
        commands[label] = dict(command=command, invocation=invocation, output=results)
        print('\n'.join(results))
    cache_binary = out/'cache-fixture'
    cache_command = ['xcrun','clang++','-std=c++17','-O1','-g','-Wall','-Wextra','-Werror',
                     '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                     '-I'+str(out),'-I'+str(present.parent),str(HERE/'check-cache.cpp'),'-o',str(cache_binary)]
    subprocess.run(cache_command,check=True)
    cache_result = subprocess.check_output([str(cache_binary)],text=True,timeout=30).strip()
    print(cache_result)
    commands['cache'] = dict(command=cache_command, output=json.loads(cache_result))
    result = dict(passed=True, source=str(source), sha256=hashlib.sha256(source.read_bytes()).hexdigest(),
                  exact_pixels=True, concurrent_mutation=True, no_copy_on_capacity_or_validation_failure=True,
                  commands=commands, phone_access=False, physical_screen_fps=None)
    (out/'result.json').write_text(json.dumps(result,indent=2)+'\n')


if __name__ == '__main__':
    main()
