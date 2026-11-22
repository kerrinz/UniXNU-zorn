#!/usr/bin/env python3
"""Exercise native issuer retirement notifications and presenter wait selection."""
import argparse
import hashlib
import json
from pathlib import Path
import runpy
import subprocess


HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--sanitizer', choices=('address,undefined', 'thread'), required=True)
    args = parser.parse_args()
    args.out.mkdir()
    ring = args.source/'ZornGen7HostRing26.cpp'
    framebuffer = args.source/'MiniIOMobileFramebuffer.cpp'
    native = ring.read_text()
    markers = {
        'notification-members': ('    uint32_t lastNotifiedRetirement384', '    ZornGen7DirectSubmit26 runtimeSubmit;'),
        'issuer-unlock': ('    void unlockIssuer()', '    bool issuerHeld()'),
        'wait-functions': ('extern "C" uint64_t zorn_gen7_present_progress_epoch384', 'extern "C" uint32_t zorn_gen7_present_capture_fence26'),
    }
    for name, (start, stop) in markers.items():
        begin = native.index(start)
        finish = native.index(stop, begin)
        (args.out/(name+'.inc')).write_text(native[begin:finish])
    frame = framebuffer.read_text()
    sample = frame.index('const uint64_t progressEpoch')
    assert sample < frame.index('zorn26_present_frame298<', sample) < frame.index('if (!completed) {', sample)
    assert frame.index('if(terminal){', sample) < frame.index('zorn_gen7_present_wait_progress384(progressEpoch)')
    test = REPO/'scripts/check-ios26-presenter-source-lease374.py'
    old_fixture = runpy.run_path(str(test))['FIXTURE']
    callback = frame.index('[&](ZornGen7PresentLease26 *gpuReadLease)')
    callback_end = frame.index('}, &phase349);', callback) + 1
    early = frame.index('const bool recorderReadsSource = ')
    early_end = frame.index('#endif', early)
    late = next(line for line in frame.splitlines() if 'gpuReadLease && recorderReadsSource' in line)
    scope = old_fixture.replace('BEFORE_TRANSFER', frame[early:early_end]).replace('AFTER_RECORD', late)
    scope = scope.replace('SHOW_CALLBACK', frame[callback:callback_end])
    scope = scope.replace('        const auto out = fb.run();',
                          '        const auto out = fb.run();\n        assert(out.waitingOnProducer == (test == 6));')
    scope = scope.replace('    assert(refused.terminal', '    assert(!refused.waitingOnProducer);\n    assert(refused.terminal')
    scope_path = args.out/'presenter-scope.cpp'
    scope_path.write_text(scope)

    receipts = {}
    for name, fixture in (('wake', HERE/'check.cpp.in'), ('scope', scope_path)):
        binary = (args.out/name).resolve()
        command = ['xcrun', 'clang++', '-x', 'c++', '-std=c++17', '-g', '-pthread',
                   '-fsanitize='+args.sanitizer, '-fno-sanitize-recover=all',
                   '-I'+str(args.source.resolve()), '-I'+str(args.out.resolve()), str(fixture), '-o', str(binary)]
        subprocess.run(command, check=True)
        subprocess.run([binary], check=True, timeout=30)
        receipts[name] = dict(command=command, fixture_sha256=sha(fixture))
    result = dict(passed=True, sanitizer=args.sanitizer, commands=receipts,
                  sources={str(p.resolve()): sha(p) for p in (
                      ring, framebuffer, args.source/'ZornGen7PresentWake384.h',
                      args.source/'ZornPresenterScope298.h', test)},
                  controls=['progress before arm', 'progress between arm and registration',
                            'progress between registration and block', 'concurrent wake',
                            'no-progress bounded wait', 'refused arm', 'original presenter lease controls',
                            'producer pending separated from writer and terminal refusal'],
                  hardware_qualified=False, phone_access=False)
    (args.out/'result.json').write_text(json.dumps(result, indent=2)+'\n')
    print('PASS native issuer wake, all arm races, bounded no-progress wait and real presenter lease scope')


if __name__ == '__main__':
    main()
