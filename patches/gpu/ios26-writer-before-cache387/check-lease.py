#!/usr/bin/env python3
"""Replay the existing presenter lease fixture with the new native writer callbacks."""

import argparse
import hashlib
import json
from pathlib import Path
import runpy
import subprocess


HERE = Path(__file__).resolve().parent
PRIOR = HERE.parents[2] / 'scripts/check-ios26-presenter-source-lease374.py'


def replace(text, old, new):
    assert text.count(old) == 1, old
    return text.replace(old, new)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', required=True, type=Path)
    parser.add_argument('--out', required=True, type=Path)
    parser.add_argument('--sanitizer', required=True, choices=('address,undefined', 'thread'))
    args = parser.parse_args()
    args.out.mkdir()
    frame = args.source / 'MiniIOMobileFramebuffer.cpp'
    native = frame.read_text()
    start = native.index('            [&] {\n                // Try once under the issuer.')
    stop = native.index('            [](MiniIOSurface *s)', start)
    writer_callbacks = native[start:stop]
    start = native.index('[&](ZornGen7PresentLease26 *gpuReadLease)')
    stop = native.index('}, &phase349);', start)
    show_callback = native[start:stop + 1]
    start = native.index('const bool recorderReadsSource = ')
    stop = native.index('#endif', start)
    before_transfer = native[start:stop]
    after_record = next(line for line in native.splitlines() if 'gpuReadLease && recorderReadsSource' in line)
    assert native.count('gpuReadLease->release()') == 2
    assert native.index('drawLayer(s, src, dst, target, wrotePixels') < start
    assert stop < native.index('wrotePixels = live->transfer(')
    assert native.index('record(recorded);') < native.index(after_record)
    code = runpy.run_path(str(PRIOR))['FIXTURE']
    code = code.replace('BEFORE_TRANSFER', before_transfer).replace('AFTER_RECORD', after_record)
    code = replace(code, 'SHOW_CALLBACK', show_callback)
    code = replace(code, 'unsigned sourceReads = 0,', 'unsigned cacheCalls = 0, sourceReads = 0,')
    lookup = '            [&](Surface *) { assert(registryHeld && !canSubmit()); return !acquireFails; },'
    code = replace(code, lookup, writer_callbacks + lookup.replace('return !acquireFails;',
                                                                  '++cacheCalls; return !acquireFails;'))
    code = replace(code, '        const auto out = fb.run();', '''        const auto out = fb.run();
        assert(out.waitingOnProducer == (test == 6));
        assert(fb.cacheCalls == unsigned(test < 3 || test == 8));''')
    code = replace(code, '    assert(refused.terminal', '''    assert(fb.writer.try_lock());
    fb.writer.unlock();
    assert(refused.terminal''')
    fixture = args.out / 'fixture.cpp'
    fixture.write_text(code)
    binary = (args.out / 'fixture').resolve()
    command = ['xcrun', 'clang++', '-g', '-std=c++17', '-pthread',
               '-fsanitize=' + args.sanitizer, '-fno-sanitize-recover=all',
               '-I' + str(args.source.resolve()), str(fixture), '-o', str(binary)]
    subprocess.run(command, check=True, timeout=30)
    subprocess.run([binary], check=True, timeout=30)
    inputs = (PRIOR, frame, args.source / 'ZornPresenterScope298.h', args.source / 'ZornGen7Present26.h')
    result = dict(passed=True, sanitizer=args.sanitizer, command=command,
                  sources={str(path.resolve()): hashlib.sha256(path.read_bytes()).hexdigest() for path in inputs},
                  hardware_qualified=False, phone_access=False)
    (args.out / 'result.json').write_text(json.dumps(result, indent=2) + '\n')
    print('PASS native writer deferral, producer pending, recorder and DSI issuer release')


if __name__ == '__main__':
    main()
