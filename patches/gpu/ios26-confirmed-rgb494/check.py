#!/usr/bin/env python3
"""Exercise confirmed RGB accounting using snippets extracted from the linked source."""
from pathlib import Path
import subprocess
import sys

source, output = map(Path, sys.argv[1:])
native = (source / 'MiniIOMobileFramebuffer.cpp').read_text()
scene = (source / 'ZornUiSceneService269.cpp').read_text()

def extract(start, end, after=0):
    first = native.index(start, after)
    return native[first:native.index(end, first)]

state = extract('struct ZornRgbScanout453 {', '// Only the live GOP writer')
reset = extract('zornRgbActive453 = {', '\n')
visible = extract('auto &rgb = zornRgbActive453;', '        if (deferLiveSwap')
transfer = native.index('wrotePixels = live->transfer(')
completed = native.index('if (wrotePixels) {', transfer)
accounting = extract('if (logical) rgb.confirmedSignature', '\n        }\n        if (sample)', completed)
assert native.count('rgb.confirmedSignature =') == 1
assert 'if (transferred) s.logicalPresented = true;' in scene
assert 'bool logical = false, logicalPresented = false;' in (source / 'ZornGopLiveSession348.h').read_text()
output.mkdir(parents=True, exist_ok=True)
unit = output / 'confirmed-rgb.cpp'
unit.write_text('''#include <cassert>
#include <cstdint>
#include <cstdio>
''' + state + '''
struct RuntimeFrame341 {
    static uint32_t signature(const uint32_t *pixels, uint32_t stride) {
        assert(pixels && stride == 4);
        return *pixels;
    }
};
struct Live { bool logicalPresented = false; };
struct Seconds {
    void note(uint32_t, uint64_t, bool) {}
} zornActiveSeconds482;
static void begin() {
    struct { struct { uint32_t startUs; } sustained; } s{{100}};
    ''' + reset + '''
}
static uint32_t sample(Live *live, bool logical, bool wrotePixels,
                       uint32_t readyRgb, const uint32_t *previousPixels) {
    const uint32_t fRowBytes = 4;
    ''' + visible + '''
    if (logical && wrotePixels) live->logicalPresented = true;
    if (wrotePixels) {
        const struct { uint64_t completed; } shown{200};
        ''' + accounting + '''
    }
    return visibleRgb;
}
int main() {
    Live live;
    begin();
    assert(sample(&live, true, true, 0, nullptr) == 0);
    assert(sample(&live, true, true, 32, nullptr) == 0);
    assert(sample(&live, true, false, 80, nullptr) == 32);
    assert(zornRgbActive453.confirmedSignature == 32);
    assert(sample(&live, true, true, 64, nullptr) == 32);
    assert(zornRgbActive453.confirmedSignature == 64);
    assert(zornRgbActive453.sampled == 3 && zornRgbActive453.changed == 2);
    const uint32_t ordinary = 25;
    assert(sample(&live, false, true, 31, &ordinary) == ordinary);
    assert(zornRgbActive453.confirmedSignature == 64);
    zornRgbPublished453 = zornRgbActive453;
    begin();
    Live newSession;
    assert(zornRgbActive453.confirmedSignature == 0);
    assert(sample(&newSession, true, false, 99, nullptr) == 99);
    assert(zornRgbActive453.sampled == 0 && zornRgbPublished453.sampled == 4);
    std::puts("PASS confirmed RGB source guards, first frame, zero hash, failed transfer, ordinary mode and reset");
}
''')
binary = output / 'confirmed-rgb'
subprocess.run(['clang++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                str(unit), '-o', str(binary)], check=True)
subprocess.run([str(binary.resolve())], check=True)
