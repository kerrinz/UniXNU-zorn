#!/usr/bin/env python3
"""Check exact K80 panel coordinates and reuse the native row-output fixture."""
import argparse
import hashlib
import json
from pathlib import Path
import runpy
import subprocess


HERE = Path(__file__).resolve().parent
PRIOR = HERE.with_name('ios26-atomic-row-claims382')


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def replace(text, old, new):
    assert text.count(old) == 1, old
    return text.replace(old, new)


def framebuffer_fixture(prior, path, work):
    fixture = prior
    fixture = replace(fixture, '#include "ZornGopLiveSession348.h"',
                      '#include "ZornGopLiveSession348.h"\n#include "ZornPanelSampling383.h"')
    fixture = replace(fixture, '    uint32_t fColumn[Width]{};', '''
    uint32_t fPanelWidth = Width;
    ZornPanelSampling383::Cache fZornColumns383, fZornRows383;
    int64_t fZornRowMemory[Height]{};
    int64_t *fZornRowOffsets383 = fZornRowMemory;
    void prepareSampling(RowJob &);
    uint32_t fColumn[Width]{};''')
    text = path.read_text()
    start = text.index('job.unscaled = px1 - px0')
    end = text.index('#else', start)
    code = text[start:end].replace('#if defined(ZORN_IOS26)\n', '')
    (work/'prepare.inc').write_text('''
void IOMobileFramebuffer::prepareSampling(RowJob &job)
{
    const int32_t px0 = job.px0, px1 = job.px1, py0 = job.py0, py1 = job.py1;
    const int32_t cx0 = job.cx0, cx1 = job.cx1, cy0 = job.visibleRowFirst, cy1 = job.visibleRowEnd;
    const int32_t sw = job.sw, sh = job.sh, sx = job.sx;
    const bool filter = job.filter;
    ''' + code + '}\n')
    fixture = replace(fixture, '#include "rows.inc"', '#include "rows.inc"\n#include "prepare.inc"')
    fixture = replace(fixture, '    IOMobileFramebuffer fb{&lock, &live};',
                      '    IOMobileFramebuffer fb{&lock, &live}, reference{&lock, &live};')
    begin = fixture.index('        for (int x = job.cx0;')
    end = fixture.index('        job.target = reinterpret_cast<uint8_t *>(actual.data());', begin)
    fixture = fixture[:begin] + fixture[begin:end].replace('fb.', 'reference.') + fixture[end:]
    fixture = replace(fixture, '        job.target = reinterpret_cast<uint8_t *>(actual.data());', '''
        // The reference run above used the original per-row calculation.
        // The real drawLayer preparation below may reuse geometry tables.
        auto *offsets = fb.fZornRowOffsets383;
        if (first % 7 == 1) fb.fZornRowOffsets383 = nullptr;
        fb.prepareSampling(job);
        assert(bool(job.rowOffsets) == (!unscaled && first % 7 != 1));
        fb.fZornRowOffsets383 = offsets;
        job.target = reinterpret_cast<uint8_t *>(actual.data());''')
    return fixture


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--source', type=Path, required=True)
    ap.add_argument('--out', type=Path, required=True)
    ap.add_argument('--sanitizer', choices=('address,undefined', 'thread'), required=True)
    args = ap.parse_args()
    args.out.mkdir()
    base_fixture = PRIOR/'check.cpp.in'
    extract = runpy.run_path(str(PRIOR/'check.py'))['extract']
    native = args.source/'MiniIOMobileFramebuffer.cpp'
    extract(native, args.out)
    conformance = args.out/'framebuffer.cpp'
    conformance.write_text(framebuffer_fixture(base_fixture.read_text(), native, args.out))
    checks = {}
    for name, fixture in (('columns_and_rows', HERE/'sampling.cpp'), ('framebuffer', conformance)):
        artifact = (args.out/name).resolve()
        command = ['xcrun', 'clang++', '-std=c++17', '-g', '-O2', '-pthread',
                   '-DZORN_IOS26=1', '-DCANDIDATE=1', '-I'+str(args.source.resolve()),
                   '-I'+str(args.out.resolve()), '-fsanitize='+args.sanitizer, '-fno-sanitize-recover=all',
                   str(fixture), '-o', str(artifact)]
        subprocess.run(command, check=True)
        result = subprocess.run([artifact], timeout=60, check=True, capture_output=True, text=True)
        checks[name] = dict(command=command, stdout=result.stdout.strip(), fixture_sha256=sha(fixture))
    assert checks['columns_and_rows']['stdout'] == 'column_and_row_coordinates_cold=4640 warm=0'
    assert checks['framebuffer']['stdout'] == 'full_frame_presenter_lock_acquisitions=2'
    (args.out/'result.json').write_text(json.dumps(dict(
        passed=True, sanitizer=args.sanitizer, checks=checks, source_sha256=sha(native),
        sampling_header_sha256=sha(args.source/'ZornPanelSampling383.h'),
        base_fixture_sha256=sha(base_fixture), phone_access=False, hardware_qualified=False), indent=2)+'\n')
    print('PASS 4640 cold / zero warm coordinates, exact filtered, nearest and fallback output')


if __name__ == '__main__':
    main()
