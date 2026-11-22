#!/usr/bin/env python3
"""Check the linked logical path's overlay replacement against eager restore."""
from pathlib import Path
import subprocess
import sys

source, output = map(Path, sys.argv[1:])
native = (source / 'MiniIOMobileFramebuffer.cpp').read_text()
begin = native.index('static void\nseedLogical482(')
seed = native[begin:native.index('\nstatic inline void', begin)]
begin = native.index('    if (logical && seedFrom) {')
end = native.index('        } else if (!fDiff', begin)
branch = native[begin:end]
renderer = native.index('IOMobileFramebuffer::drawLayer(')
assert renderer < native.index('return false;', renderer) < begin
assert end < native.index('drawClaimedRows355(job, fBlendRow)', end)
assert 'if (logical && !live->logicalPresented) {' in native
assert 'if (logical) opticalSlot486(targetAddress).valid = false;' in native
output.mkdir(parents=True, exist_ok=True)
unit = output / 'discard-replaced-overlay.cpp'
unit.write_text('''#include "ZornOpticalPresentMarkers486.h"
#include "ZornGopLiveSession348.h"
#include <cassert>
#include <cstdio>
#include <memory>
#include <vector>
namespace Live348 = ZornGopLiveSession348;
namespace Optical = ZornOpticalPresentMarkers486;
namespace Logical = ZornLogicalScanout480;
''' + seed + '''
static auto slots = std::make_unique<Optical::Overlay[]>(2);
static auto &opticalSlot486(uint32_t address) { return slots[address]; }
struct Session {
    struct {
        uint32_t writableAddress() { return 0; }
        struct Shown { uint32_t to = 1; };
        Shown shown() { return {}; }
    } buffers;
};
static void drawFirst(uint8_t *target, const uint8_t *seedFrom, bool fDiff,
                      bool eager, int cx0, int cy0, int cx1, int cy1) {
    constexpr bool logical = true;
    constexpr unsigned presentWidth = Logical::Width, presentHeight = Logical::Height;
    constexpr unsigned fRowBytes = ZORN_SCANOUT_STRIDE;
    Session session;
    auto *fZornLiveScanout348 = &session;
    if (eager) opticalSlot486(0).repaint(target);
''' + branch + '''
        }
    }
    auto *pixels = reinterpret_cast<uint32_t *>(target);
    for (int y = cy0; y < cy1; ++y)
        for (int x = cx0; x < cx1; ++x)
            pixels[y * Logical::StridePixels + x] = 0xff005133 + unsigned(x ^ y);
}
int main() {
    const unsigned size = Logical::StridePixels * Logical::Height;
    std::vector<uint32_t> seed(size), base(size);
    for (unsigned i = 0; i < size; ++i) {
        seed[i] = i * 33013;
        base[i] = ~seed[i];
    }
    auto *seedBytes = reinterpret_cast<uint8_t *>(seed.data());
    opticalSlot486(1).draw(seedBytes, 100, 0x24524);
    auto run = [&](bool fDiff, int left, int top, int right, int bottom) {
        auto previous = base;
        auto candidate = base;
        auto *priorBytes = reinterpret_cast<uint8_t *>(previous.data());
        auto *newBytes = reinterpret_cast<uint8_t *>(candidate.data());
        opticalSlot486(0).draw(priorBytes, 92, 0x24524);
        drawFirst(priorBytes, seedBytes, fDiff, true, left, top, right, bottom);
        opticalSlot486(0).draw(newBytes, 92, 0x24524);
        drawFirst(newBytes, seedBytes, fDiff, false, left, top, right, bottom);
        assert(!opticalSlot486(0).valid);
        assert(previous == candidate);
    };
    for (bool fDiff : {false, true}) {
        run(fDiff, 0, 0, Logical::Width, Logical::Height);
        run(fDiff, 101, 220, 889, 1160);
        run(fDiff, 15, 4, 233, 6);
    }
    std::puts("PASS v496 logical full and partial replacement, odd geometry, difference fallback and slot invalidation");
}
''')
binary = output / 'discard-replaced-overlay'
subprocess.run(['clang++', '-std=c++17', '-fsanitize=address,undefined', '-I', str(source.resolve()),
                str(unit), '-o', str(binary)], check=True)
subprocess.run([str(binary.resolve())], check=True)
