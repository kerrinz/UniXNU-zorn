#!/usr/bin/env python3
"""Test the exact candidate's logical seed and per-second CDC accounting."""

import base64
from pathlib import Path
import runpy
import subprocess
import sys


source, output = map(Path, sys.argv[1:3])
output.mkdir(parents=True, exist_ok=True)


def extract(path, signature):
    code = path.read_text()
    start = code.index(signature)
    return code[start:code.index('\n}\n', start)+3]


span = extract(source/'ZornGopLiveSession348.h', 'inline void copySeedPixels(')
seed = extract(source/'MiniIOMobileFramebuffer.cpp', 'static void\nseedLogical482(')
target = output/'check.cpp'
target.write_text('''#include "ZornLogicalScanout480.h"
#include "ZornScanoutSeconds482.h"
#include <cassert>
#include <cstdio>
#include <vector>
namespace Live348 {
'''+span+'\n}\n'+seed+'''
int main()
{
    namespace L = ZornLogicalScanout480;
    namespace S = ZornScanoutSeconds482;
    const unsigned pitch = L::StridePixels;
    std::vector<uint32_t> previous(L::Height * pitch, 0x01020304);
    std::vector<uint32_t> next(previous.size(), 0xfeedface);
    auto *destination = reinterpret_cast<uint8_t *>(next.data());
    const auto *visible = reinterpret_cast<const uint8_t *>(previous.data());
    seedLogical482(destination, visible, 43, 7, 1123, 2419);
    for (unsigned y = 0; y < L::Height; ++y)
        for (unsigned x = 0; x < pitch; ++x) {
            const bool copied = x < L::Width && (y < 7 || y >= 2419 || x < 43 || x >= 1123);
            assert(next[y*pitch+x] == (copied ? 0x01020304u : 0xfeedfaceu));
        }
    seedLogical482(destination, visible, 0, 0, 0, 0);
    for (unsigned y = 0; y < L::Height; ++y)
        for (unsigned x = 0; x < pitch; ++x)
            assert(next[y*pitch+x] == (x < L::Width ? 0x01020304u : 0xfeedfaceu));
    S::Trace trace;
    trace.note(10, 10, false);
    trace.note(10, 1000009, true);
    trace.note(10, 1000010, true);
    trace.note(10, 36000010, true);
    assert(!trace.invalid && trace.bins[0].completed == 2 && trace.bins[0].changed == 1);
    assert(trace.bins[1].changed == 1 && trace.bins[36].changed == 1);
    trace.note(10, 37000010, true);
    assert(trace.invalid);
    S::Trace overflow;
    for (unsigned i = 0; i < 256; ++i) overflow.note(10, 11, true);
    assert(overflow.invalid && overflow.bins[0].changed == 255);
    std::puts("PASS logical seed, odd bounds, row padding, cadence boundaries and saturation");
}
''')
binary = output/'check'
subprocess.run(['clang++', '-std=c++17', '-O1', '-Wall', '-Wextra', '-Werror',
                '-fsanitize=address,undefined', '-I', str(source), str(target), '-o', str(binary)], check=True)
subprocess.run([str(binary.resolve())], check=True)

api = runpy.run_path(str(Path(__file__).with_name('inspect-seconds.py')))
tag = '0'*32
packed = bytes([2,1,1,0]+[0]*70)
line = ('K80 GPU PROGRESS '+tag+' seq=0,ls400=a,rgb453=b').encode()
wire = line + b',pc482=' + base64.b64encode(packed) + b'\r\n'
report, clean = api['inspect'](wire, tag)
assert clean == line + b'\r\n'
metadata = dict(start_us=100, stop_us=2000100, completed=3,
                first_DSI_completion_us=100, last_DSI_completion_us=1000100)
rgb = dict(start_us=100, changed_rgb_grid=1, first_changed_us=100, last_changed_us=100)
assert len(api['bind'](report, metadata, rgb)['bins']) == 2
try:
    api['bind'](report, dict(metadata, completed=4), rgb)
except ValueError:
    pass
else:
    raise AssertionError('Accepted mismatched cadence totals')
print('PASS cadence wire stripping, exact totals and first-to-last frame bounds')
