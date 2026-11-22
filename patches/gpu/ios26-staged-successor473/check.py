#!/usr/bin/env python3
"""Run the native staged successor and queue operations with host locks."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess

HERE = Path(__file__).resolve().parent


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('out', type=Path)
    args = parser.parse_args()
    args.out.mkdir()
    source = args.source/'MiniIOMobileFramebuffer.cpp'
    native = source.read_text()

    def extract(name, first, last, after=0):
        start = native.index(first, after)
        path = args.out/(name+'.inc')
        path.write_text(native[start:native.index(last, start)]+'\n')
        return path

    fragments = [
        extract('admission','void IOMobileFramebuffer::admitLiveSuccessor396()', '\n#endif'),
        extract('queue-limit','    const auto queueLimit = [&] {', '\n\tfStatHeld'),
        extract('queue-slot','\tunsigned slot = (fSwapFirst + fSwapsWaiting)', '\n'),
        extract('retire','    const auto retireQueueHead =', '\n#if defined(ZORN_IOS26)\n    // GPU source'),
        extract('stage','    ZornStagedLayer420 stagedSources', '\n    // Invalidate the CPU-copy view before'),
    ]
    show = native.index('bool\nIOMobileFramebuffer::show(')
    fragments.append(extract('defer','    const auto retryAfterRestore = [&] {',
                             '\n    if (deferLiveSwap', show))
    unsure = native.index('        if (live->buffers.uncertain()) {', native.index('wrotePixels = live->transfer'))
    assert native[unsure:].startswith('        if (live->buffers.uncertain()) {\n            closeLiveSuccessor473();')
    fixture = HERE/'check.cpp'
    binary = args.out/'check'
    command = ['xcrun','clang++','-std=c++17','-O1','-g','-DZORN_IOS26=1',
               '-fsanitize=address,undefined','-fno-sanitize-recover=all',
               '-I'+str(args.out.resolve()),str(fixture),'-o',str(binary)]
    subprocess.run(command,check=True,timeout=30)
    result = subprocess.check_output([binary],timeout=10,text=True).strip()
    print(result)
    (args.out/'result.json').write_text(json.dumps(dict(
        passed=True, command=command, result=result,
        inputs={str(p):hashlib.sha256(p.read_bytes()).hexdigest() for p in [source,fixture,*fragments]}
    ),indent=2)+'\n')


if __name__ == '__main__':
    main()
