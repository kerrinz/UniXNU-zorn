#!/usr/bin/env python3
"""Compare the native framebuffer row scheduler and pixel output on host buffers."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def extract(path, out):
    text = path.read_text()
    blend = text.index('static inline uint32_t\nblend(')
    panel_axis = text.index('#if defined(ZORN_IOS26)\nstruct Zorn26PanelAxis', blend)
    rows = text.index('struct RowJob {', panel_axis)
    method = text.index('void\nIOMobileFramebuffer::drawClaimedRows355(', rows)
    dynamic_section = text.rindex('#if defined(ZORN_IOS26)', rows, method)
    layer = text.index('/*\n * Put a rectangle', method)
    dispatch = text.index('job.dynamicRows = true;', layer)
    live = text.rindex('    if (', layer, dispatch)
    end = text.index('#endif\n\tif (fThreads <= 1', dispatch)
    row_code = text[blend:panel_axis] + text[rows:dynamic_section]
    (out/'rows.inc').write_text(row_code.replace('IOMobileFramebuffer::drawRows(', 'IOMobileFramebuffer::drawRowsImpl('))
    (out/'dispatch.inc').write_text(text[dynamic_section:layer] +
        'bool IOMobileFramebuffer::dispatch(RowJob &job, int32_t cy0, int32_t cy1) {\n' +
        text[live:end] + '    return false;\n}\n')
    return row_code


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--previous', type=Path, required=True)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--sanitizer', choices=('address,undefined', 'thread'), required=True)
    args = parser.parse_args()
    args.out.mkdir()
    fixture = Path(__file__).with_name('check.cpp.in')
    outcomes, extracted_rows = {}, []
    for candidate, tree in enumerate((args.previous, args.source)):
        label = 'v382' if candidate else 'v381'
        case = args.out/label
        case.mkdir()
        native = tree/'MiniIOMobileFramebuffer.cpp'
        extracted_rows.append(extract(native, case))
        binary = (case/'check').resolve()
        command = ['xcrun', 'clang++', '-x', 'c++', '-std=c++17', '-O2', '-g', '-pthread',
                   '-DZORN_IOS26=1', f'-DCANDIDATE={candidate}', '-I'+str(tree.resolve()),
                   '-I'+str(case.resolve()), '-fsanitize='+args.sanitizer, '-fno-sanitize-recover=all',
                   str(fixture), '-o', str(binary)]
        subprocess.run(command, check=True)
        result = subprocess.run([binary], timeout=60, check=True, capture_output=True, text=True,
                                env=os.environ | dict(UBSAN_OPTIONS='halt_on_error=1',
                                                      TSAN_OPTIONS='halt_on_error=1'))
        key, count = result.stdout.strip().split('=')
        assert key == 'full_frame_presenter_lock_acquisitions'
        outcomes[label] = dict(command=command, full_frame_presenter_lock_acquisitions=int(count),
            native_CPP=str(native.resolve()), native_CPP_sha256=sha(native),
            live_header_sha256=sha(tree/'ZornGopLiveSession348.h'))
    assert extracted_rows[0] == extracted_rows[1]
    assert outcomes['v381']['full_frame_presenter_lock_acquisitions'] == 26
    assert outcomes['v382']['full_frame_presenter_lock_acquisitions'] == 2
    (args.out/'result.json').write_text(json.dumps(dict(
        passed=True, host_fixture_sha256=sha(fixture), sanitizer=args.sanitizer, cases=outcomes,
        checked=['exact-once rows', 'byte-identical clipped bilinear, nearest and unscaled pixels',
                 'late and active helpers', 'empty and partial atomic ranges',
                 'ordinary and live dispatch', 'lock acquisition count on 3200 rows without a helper'],
        hardware_qualified=False, phone_access=False), indent=2)+'\n')
    print('PASS native row dispatch, exact pixels and 26-to-2 presenter lock acquisitions')


if __name__ == '__main__':
    main()
