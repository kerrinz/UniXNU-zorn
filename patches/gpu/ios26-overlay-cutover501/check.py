#!/usr/bin/env python3
"""Run the linked overlay removal and restore code on host fixtures."""
from pathlib import Path
import runpy
import subprocess
import sys

source, output = (Path(arg).resolve() for arg in sys.argv[1:])
output.mkdir(parents=True, exist_ok=True)
native = (source / 'MiniIOMobileFramebuffer.cpp').read_text()
base = native.index('static ZornOpticalPresentMarkers486::Overlay optical486[2];')
restore = native[base:native.index('\nstatic ZornScanoutSeconds482', base)]
begin = native.index('        if (cleanLogical) {')
prepare = native[begin:native.index('\n    }', begin)]
assert native.index('if (logical && !cleanLogical) {', begin) < native.index('wrotePixels = live->transfer', begin)
assert native.index('zornOverlay501.cleanAddress = shown.to;', begin) > native.index('wrotePixels = live->transfer', begin)

test = output/'overlay-cutover.cpp'
test.write_text('''#include "ZornOpticalPresentMarkers486.h"
#include "ZornSustainedScanout400.h"
#include <cassert>
#include <cstdio>
#include <vector>
namespace Logical = ZornLogicalScanout480;
''' + restore + '''
void clean(uint8_t *target, uint32_t targetAddress, bool cleanLogical) {
''' + prepare + '''
}
int main() {
    const unsigned pixels = Logical::StridePixels * Logical::Height;
    std::vector<uint32_t> pristine(pixels), painted(pixels);
    for (unsigned i = 0; i < pixels; ++i) pristine[i] = i * 3313;
    painted = pristine;
    auto *mem = reinterpret_cast<uint8_t *>(painted.data());
    constexpr auto front = ZORN_SCANOUT_FRONT;
    constexpr auto back = ZORN_SCANOUT_BACK;
    opticalSlot486(front).draw(mem, 4, 0x13244, true);
    clean(mem, front, false);
    assert(painted != pristine && opticalSlot486(front).valid);
    std::vector<uint32_t> expanded(ZORN_SCANOUT_BYTES / 4);
    auto *target = reinterpret_cast<uint8_t *>(expanded.data());
    assert(zorn26_restore_optical486(target, mem, front));
    const auto expected = expanded;
    clean(mem, front, true);
    assert(painted == pristine && !opticalSlot486(front).valid);
    assert(!zorn26_restore_optical486(target, mem, front));
    zornOverlay501.cleanAddress = front;
    assert(!zorn26_restore_optical486(target, mem, back));
    assert(zorn26_restore_optical486(target, mem, front));
    assert(expanded == expected);
    std::puts("PASS v501 clean first frame, unchanged pixels, confirmed address and restore");
}
''')
binary = output/'overlay-cutover'
subprocess.run(['clang++', '-std=c++17', '-O1', '-fsanitize=address,undefined',
                '-I', str(source), str(test), '-o', str(binary)], check=True)
subprocess.run([str(binary)], check=True)
api = runpy.run_path(Path(__file__).with_name('inspect-cutover.py'))
tag = '1'*32
stem = b'K80 GPU PROGRESS ' + tag.encode() + b' seq=6,state=4'
legacy = stem + b',ls400=x\r\n'
session = dict(start_us=137_000_000, stop_us=185_000_100, nominal_duration_us=48_000_000,
               first_DSI_completion_us=137_000_500, last_DSI_completion_us=185_000_000,
               result='restored', completed=500)
restored = dict(start_us=188_000_000)
target, first = 173_000_000, 173_125_000
cutover, clean = api['inspect'](stem + f',ov501={target:x}/{first:x}/190'.encode() + b',ls400=x\r\n', tag)
assert clean == legacy
assert api['bind'](cutover, session, restored)['clean_completions'] == 100
for invalid in (dict(cutover, target_us=target-100), dict(cutover, first_clean_completion_us=185_001_000),
                dict(cutover, marked_completions=500)):
    try:
        api['bind'](invalid, session, restored)
    except ValueError:
        continue
    raise AssertionError('Accepted an invalid manual cutoff')
print('PASS v501 exact time, legacy wire, and out-of-session cutoff rejection')
