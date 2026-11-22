#!/usr/bin/env python3
"""Replay the older DSI checks with v406's additional completion callback."""

import argparse
import hashlib
from pathlib import Path
import subprocess
import sys


HERE = Path(__file__).resolve().parent


def adapt(path, digest, edits):
    data = path.read_bytes()
    if hashlib.sha256(data).hexdigest() != digest:
        raise ValueError(f'The retained input differs: {path}')
    text = data.decode()
    for old, new in edits.items():
        if text.count(old) != 1:
            raise ValueError(f'The retained edit point differs: {old}')
        text = text.replace(old,new)
    return text


def invoke(script, *arguments):
    subprocess.run([sys.executable, '-B', str(script), *map(str, arguments)], check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    args = parser.parse_args()
    build = args.build.resolve()
    tests = build/'host-tests'
    inputs = tests/'v406-regression-inputs'
    inputs.mkdir(parents=True)
    probe, = build.parent.glob('k80-gpu-v340-*/host-autorefresh/probe.cpp')
    original = HERE.with_name('ios26-dsi-queued-successor396')
    queue = inputs/'queue.py'
    queue.write_text(adapt(original/'check.py', '8e4cbd8d7a37adeef86ffae3d7c6e96380011cace309545a5244b8ed2d0e5a87', {
        'HERE = Path(__file__).resolve().parent': f'HERE = Path({str(original)!r})',
        "assert 'liveMode, notice, noticeContext);' in scene.read_text()":
            r"assert 'liveMode, notice, noticeContext,\n                [](uint32_t us) { IODelay(us); });' in scene.read_text()",
    }))
    invoke(queue, '--source', build/'source', '--reference-fixture', probe, '--out', tests/'dsi-queue-v406')
    original = HERE.with_name('ios26-sustained-scanout400')
    sustained = inputs/'sustained.py'
    fixture = inputs/'sustained.cpp'
    fixture.write_text(adapt(original/'check.cpp', 'dc9ddecdff3fcb0000e9a00e8898074077a8a0e61fcf90b5e5988cfc6741c2f5', {
        '             Dpu::PendingFlushNotice notice, void *context)':
            '             Dpu::PendingFlushNotice notice, void *context, void (*)(uint32_t))',
        'static const auto transfer': '''// This fixture injects the wire result. The actual DPU polling is checked
// through the separate cadence regression.
static void IODelay(uint32_t) { assert(false); }
static const auto transfer''',
    }))
    sustained.write_text(adapt(original/'check.py', '466ffff03955b4656e300e0b6bf7c086ad78f14a634afe5f12bb507f0b8f83d7', {
        'HERE = Path(__file__).resolve().parent': f'HERE = Path({str(original)!r})',
        "str(HERE/'check.cpp')": f'{str(fixture)!r}',
    }))
    if not (tests/'swap-admission/synthetic-v397.raw').exists():
        invoke(HERE.with_name('ios26-swap-admission-timing397')/'check.py', build)
    invoke(sustained, build, '--out', tests/'sustained-v406')


if __name__ == '__main__':
    main()
