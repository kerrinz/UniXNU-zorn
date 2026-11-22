#!/usr/bin/env python3
"""Exercise the real framebuffer wait and notify methods against the existing scheduler fixture."""

import argparse
import hashlib
import json
from pathlib import Path
import subprocess


HERE = Path(__file__).resolve().parent


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    root, out = args.source.resolve(), args.out.resolve()
    out.mkdir(parents=True)
    framebuffer = root / 'MiniIOMobileFramebuffer.cpp'
    text = framebuffer.read_text()
    begin = text.index('void IOMobileFramebuffer::signalWriterProgress395()')
    end = text.index('void IOMobileFramebuffer::lockForPresent350()', begin)
    (out / 'writer-functions.inc').write_text(text[begin:end])
    owner = text.index('static bool zorn26_with_gop_writer350(')
    assert owner < text.index('fZornWriterRequest350.finish(deadline);', owner) < text.index(
        '        fb->signalWriterProgress395();', owner) < begin
    assert text.index('if (checked && body(cookie))', owner) < text.index(
        '    fb->unlockExternalWriter395();\n    return checked;', owner) < begin
    presenter = text.index('IOMobileFramebuffer::presenter(void)')
    sample = text.index('const uint64_t writerEpoch = fZornWriterProgress395.snapshot();', presenter)
    assert sample < text.index('zorn26_present_frame298<', sample) < text.index(
        'if (!IOLockTryLock(fLock)) return false;', sample)
    assert text.index('if(terminal){', sample) < text.index(
        'if (outcome298.waitingOnProducer) zorn_gen7_present_wait_progress384(progressEpoch);\n'
        '            else waitForWriterProgress395(writerEpoch);', sample)

    scheduler = HERE.with_name('ios26-present-progress-wake384') / 'check.cpp.in'
    upstream = scheduler.read_text().split('struct Storage {', 1)[0]
    upstream = upstream.replace('#include "ZornGen7Present26.h"\n', '')
    upstream = upstream.replace('static ZornPresentWake384::Event presentationWake384;\n', '')
    (out / 'scheduler.inc').write_text(upstream.replace('issuerLock', 'writerLock'))
    results = {}
    fixture = HERE / 'check.cpp'
    for label, flags in (('asan_ubsan', 'address,undefined'), ('tsan', 'thread')):
        binary = out / label
        command = ['xcrun', 'clang++', '-std=c++17', '-pthread', '-O1', '-g',
                   '-fsanitize='+flags, '-fno-sanitize-recover=all', '-I', str(out),
                   '-I', str(root), str(fixture), '-o', str(binary)]
        subprocess.run(command, check=True, timeout=30)
        subprocess.run([str(binary)], check=True, timeout=15)
        results[label] = command
    inputs = [fixture, framebuffer, scheduler, root/'ZornGen7PresentWake384.h',
              out/'writer-functions.inc', out/'scheduler.inc']
    (out/'result.json').write_text(json.dumps(dict(passed=True, phone_access=False,
        mocked_scheduler=True, bounded_fallback_ms=1, release_before_and_after_wait_arm=True,
        wake_after_writer_unlock=True, separate_producer_and_writer_events=True, commands=results,
        sha256={str(p):hashlib.sha256(p.read_bytes()).hexdigest() for p in inputs}),
        indent=2, sort_keys=True)+'\n')
    print('PASS writer release/arm races, reservation end and bounded fallback')


if __name__ == '__main__':
    main()
