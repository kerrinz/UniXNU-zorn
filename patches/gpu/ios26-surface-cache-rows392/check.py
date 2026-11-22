#!/usr/bin/env python3
"""Exercise the K80 presenter cache range using the production source and headers."""

import argparse
import hashlib
import json
from pathlib import Path
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    args = parser.parse_args()
    build = args.build.resolve()
    path = build / 'source/MiniIOMobileFramebuffer.cpp'
    source = path.read_text()
    dep, = (build / 'objects').glob('*-MiniIOMobileFramebuffer.d')
    dependencies = list(map(Path, dep.read_text().split()))
    present, = (p for p in dependencies if p.name == 'HoujiPresent26.h')
    acquire, = (p for p in dependencies if p.name == 'HoujiSurfaceAcquire.h')
    assert present.parent == acquire.parent

    def section(first, last):
        begin = source.index(first)
        return source[begin:source.index(last, begin)]

    def macro(name):
        line, = (line for line in source.splitlines() if line.startswith('#define ' + name))
        return line

    output = build / 'host-tests/surface-cache-rows'
    output.mkdir(parents=True)
    fixture = Path(__file__).with_name('check.cpp')
    (output / 'source.inc').write_text('\n'.join((
        macro('SWAP_LAYERS '), macro('SWAP_SOURCE('),
        section('struct Zorn26PixelSpan {', '\n#endif\n\nstatic bool houji26AcquireSurface'),
        section('static bool houji26AcquireSurface(', '\n#endif\n\nextern "C" void redwood_tl'),
        section('struct ZornCacheRows {', '\n#endif\n\nvoid\nIOMobileFramebuffer::presenter'),
    )))
    (output / 'attempt.inc').write_text(section('        MiniIOSurface *synchronized[SWAP_LAYERS]',
                                                '        const ZornPresenterOutcome298 outcome298'))
    callback = section('            [&](MiniIOSurface *s) {\n                // References',
                       ',\n            [](uint32_t *t, uint32_t *r)')
    (output / 'callback.inc').write_text('auto acquire = ' + callback + ';\n')
    binary = output / 'cache-rows'
    command = ['xcrun', 'clang++', '-std=c++17', '-DZORN_IOS26=1', '-g', '-O1',
               '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
               '-I', str(output), '-I', str(present.parent), str(fixture), '-o', str(binary)]
    subprocess.run(command, check=True)
    measurements = json.loads(subprocess.check_output([str(binary)], text=True, timeout=30))
    inputs = [path, fixture, dep, present, acquire, *sorted(output.glob('*.inc'))]
    result = dict(passed=True, phone_access=False, mock_arm_cache_ops=True,
                  measurements=measurements, command=command, inputs={
                      str(p): hashlib.sha256(p.read_bytes()).hexdigest() for p in inputs
                  })
    (output / 'result.json').write_text(json.dumps(result, indent=2, sort_keys=True) + '\n')
    print(json.dumps(measurements, sort_keys=True))


if __name__ == '__main__':
    main()
