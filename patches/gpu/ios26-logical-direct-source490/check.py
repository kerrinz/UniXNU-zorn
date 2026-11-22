#!/usr/bin/env python3
"""Exercise the production source staging guard and common lease release."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys

source, out = (Path(arg).resolve() for arg in sys.argv[1:3])
out.mkdir(parents=True, exist_ok=True)
native = source.read_text()
start = native.index('    ZornStagedLayer420 stagedSources[SWAP_LAYERS]')
end = native.index('    // Invalidate the CPU-copy view before', start)
stage = native[start:end]
start = native.index('    const bool recorderReadsSource =', end)
end = native.index('\n#endif', start)
release = native[start:end]
program = native.index('wrotePixels = live->transfer', end)
assert end < program
assert '->admitLiveSuccessor396(); }, this);' in native[program:program + 500]
assert 'if (gpuReadLease && recorderReadsSource) gpuReadLease->release();' in native[program:]
assert native.index('stagedSources[layer].pixels, stagedSources[layer].firstRow, logical)',native.index(stage)) < start

unit = out/'present-lease.cpp'
unit.write_text('''#include "ZornGen7Present26.h"
#include <cassert>
#include <cstdint>
#include <cstdio>
constexpr unsigned SWAP_LAYERS = 4, ZornScaledStageBytes407 = 16;
struct ZornStagedLayer420 {};
static unsigned releases = 0;
extern "C" int zorn_gen7_present_begin_frame26(uint32_t fence) { return fence == 2 ? 2 : -1; }
extern "C" void zorn_gen7_present_end26() { ++releases; }
struct Trace {
    unsigned notes = 0;
    void noteCopy(unsigned, uint64_t) { ++notes; }
};
static uint64_t mach_absolute_time() { return 10; }
static uint64_t zornDisplayUptimeUs348(uint64_t value) { return value; }
static bool deferLiveSwap(uint64_t) { return false; }
static bool retryAfterRestore() { assert(false); return false; }
struct Exercise {
    bool logical, live, fRecBase, fRecDone, recorded;
    unsigned copied = 0, admitted = 0;
    bool fZornScaledStage407 = true;
    unsigned fPanelWidth = 1440, fWidth = 1125, fPanelHeight = 3200, fHeight = 2436;
    Trace fZornScaledStageTrace408;
    ZornGen7PresentLease26 lease{2};
    void admitLiveSuccessor396() { ++admitted; }
    unsigned zorn26StageScaledLayers420(bool, unsigned, unsigned, unsigned, ZornStagedLayer420 *) {
        ++copied;
        return 12;
    }
    bool run() {
        unsigned swap = 0, surfaces = 0;
        auto *gpuReadLease = &lease;
''' + stage + '''
        assert(stagedFrame == (!logical && (!fRecBase || fRecDone)));
        assert(lease.ready() == !stagedFrame);
''' + release + '''
        // Release is idempotent in the real lease; the direct path reaches it once.
        return recorderReadsSource;
    }
};
int main() {
    Exercise direct{true,true,false,false,true};
    assert(!direct.run() && direct.copied == 0 && direct.admitted == 0 && !direct.lease.ready() && releases == 1);
    Exercise physical{false,false,false,false,true};
    assert(!physical.run() && physical.copied == 1 && physical.admitted == 0 && releases == 2);
    Exercise stagedLive{false,true,false,false,true};
    assert(!stagedLive.run() && stagedLive.copied == 1 && stagedLive.admitted == 1 && releases == 3);
    Exercise recorder{true,true,true,false,true};
    assert(recorder.run() && recorder.copied == 0 && recorder.lease.ready() && releases == 3);
    std::puts("PASS production direct-source selection, retained lease and ordinary fallback");
}
''')
binary = out/'present-lease'
command = ['xcrun','clang++','-std=c++17','-O1','-g','-fsanitize=address,undefined',
           '-fno-sanitize-recover=all','-I'+str(source.parent),str(unit),'-o',str(binary)]
subprocess.run(command,check=True,timeout=30)
report = subprocess.check_output([binary],text=True,timeout=10).strip()
print(report)
(out/'result.json').write_text(json.dumps(dict(passed=True,source_sha256=hashlib.sha256(source.read_bytes()).hexdigest(),
                                              command=command,output=report),indent=2)+'\n')
