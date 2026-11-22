#!/usr/bin/env python3
"""Run the established row-dispatch fixture with the real resized scratch buffers."""
import argparse
import hashlib
import json
from pathlib import Path
import runpy
import subprocess


HERE = Path(__file__).resolve().parent


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--sanitizer', choices=('address,undefined', 'thread'), required=True)
    args = parser.parse_args()
    root = args.source.resolve()
    out = args.out.resolve()
    out.mkdir()
    previous = HERE.with_name('ios26-panel-sampling-cache383')
    base = HERE.with_name('ios26-atomic-row-claims382')
    tools = runpy.run_path(str(previous / 'check.py'))
    replace = tools['replace']
    native = root / 'MiniIOMobileFramebuffer.cpp'
    runpy.run_path(str(base / 'check.py'))['extract'](native, out)
    fixture = tools['framebuffer_fixture']((base / 'check.cpp.in').read_text(), native, out)
    fixture = replace(fixture, '    uint32_t *fBlendRow = nullptr, *fHelperBlend[7]{};', '''
    uint32_t *fBlendRow = nullptr, *fHelperBlend[7]{};
    uint32_t fBlendRowSize = 0;
    size_t fBlendAllocationElements = 0;
    bool ensureBlendRows(uint32_t);
    void prepareScratch(RowJob &);''')
    fixture = replace(fixture, '#include "dispatch.inc"', '''
#define IONew(type, count) new type[count]
#define IODelete(pointer, type, count) do { assert(count); delete[] pointer; } while (false)
#include "dispatch.inc"
#include "scratch-prep.inc"''')
    fixture = replace(fixture, '''    uint32_t presenter[SourcePitch]{}, helper0[SourcePitch]{}, helper1[SourcePitch]{};
    fb.fBlendRow = presenter;
    fb.fHelperBlend[0] = helper0;
    fb.fHelperBlend[1] = helper1;''', '    uint32_t presenter[SourcePitch]{};')
    fixture = replace(fixture, '        fb.prepareSampling(job);', '''        fb.prepareScratch(job);
        assert(job.filter == filter);
        fb.prepareSampling(job);''')
    fixture = replace(fixture, '''    fb.stallOneHelper = false;
    const auto liveLayers''', '''    fb.stallOneHelper = false;
    auto *previousScratch = fb.fBlendRow;
    assert(!fb.fHelpersBusy && !fb.fHelperJob && fb.ensureBlendRows(33));
    assert(fb.fBlendRow != previousScratch && fb.fBlendRowSize == 48);
    const auto liveLayers''')
    fixture = replace(fixture, '    h1.join();', '''    h1.join();
    IODelete(fb.fBlendRow, uint32_t, fb.fBlendAllocationElements);''')
    code = native.read_text()
    start = code.index('    const bool needsBlendRows =')
    end = code.index('#else', start)
    (out / 'scratch-prep.inc').write_text('''
void IOMobileFramebuffer::prepareScratch(RowJob &job)
{
    const int32_t sw = job.sw, sh = job.sh, py0 = job.py0, py1 = job.py1;
    bool filter = job.filter;
''' + code[start:end] + '''    job.filter = filter;
}
''')
    conformance = out / 'framebuffer.cpp'
    conformance.write_text(fixture)
    command = ['xcrun', 'clang++', '-std=c++17', '-O2', '-g', '-pthread', '-DZORN_IOS26=1',
               '-DCANDIDATE=1', '-I'+str(root), '-I'+str(out), '-fsanitize='+args.sanitizer,
               '-fno-sanitize-recover=all', str(conformance), '-o', str(out / 'framebuffer')]
    subprocess.run(command, check=True)
    result = subprocess.check_output([out / 'framebuffer'], timeout=60, text=True).strip()
    assert result == 'full_frame_presenter_lock_acquisitions=2'
    (out / 'result.json').write_text(json.dumps(dict(passed=True, sanitizer=args.sanitizer, command=command,
         stdout=result, source_sha256=hashlib.sha256(native.read_bytes()).hexdigest(),
         resize_after_helper_drain=True, exact_clipped_bilinear_and_nearest_pixels=True, phone_access=False),
         indent=2)+'\n')
    print('PASS exact row output, resized scratch, and joined helpers')


if __name__ == '__main__':
    main()
