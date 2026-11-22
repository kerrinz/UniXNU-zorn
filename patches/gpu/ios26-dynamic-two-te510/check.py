#!/usr/bin/env python3
"""Run the actual 2-TE ownership and transition code against register fixtures."""
from pathlib import Path
import runpy
import subprocess
import sys

source, output = (Path(arg).resolve() for arg in sys.argv[1:])
output.mkdir(parents=True, exist_ok=False)
scene = (source/'ZornUiSceneService269.cpp').read_text()
start = scene.index('struct TwoTeLive510 {')
stop = scene.index('bool ordinaryWindow474(', start)
fixture = output/'dynamic-two-te.cpp'
fixture.write_text('''
#include "ZornK80AutorefreshPeriod347.h"
#include "ZornScanoutLive348.h"
#include <cassert>
#include <cstdio>
namespace P = ZornK80AutorefreshPeriod347;
namespace A = ZornDpuAutoRefreshTransfer340;
namespace C = ZornDpuCommandTransfer339;
using ZornScanoutFlipOwnership348::Ownership;

struct Port {
    uint32_t config = P::Manual, vsync = P::ExternalTe, source = ZORN_SCANOUT_BACK;
    uint64_t time = 180000000;
    unsigned writes = 0;
    bool qualify = true, unexpectedPipe = false, failEntry = false, failExit = false;
    bool emitTearEdges = true;
    bool lease() { return true; }
    uint64_t nowUs() { return time; }
    void delayMs(unsigned ms) { time += ms * 1000u; }
    bool readMdp(uint32_t reg, uint32_t &out) {
        out = reg == C::Vig1Source && unexpectedPipe ? ZORN_SCANOUT_FRONT : source;
        return true;
    }
    bool readIntf(uint32_t reg, uint32_t &out) {
        out = 0;
        if (reg == P::TearSyncVsync) out = vsync;
        if (reg == C::AutoRefreshConfig) out = config;
        if (reg == A::TearCounterInit) out = 1000;
        if (reg == A::TearReadCounter && emitTearEdges)
            out = (uint32_t(time / 8000) << 16) | (1000 + (time % 8000) / 2);
        return true;
    }
    bool readTear(uint32_t, uint32_t &out) { out = qualify ? 0 : A::TearDoneMask; return true; }
    bool readDsi(uint32_t, uint32_t &out) { out = 0; return true; }
    bool writeIntf(uint32_t reg, uint32_t value) {
        ++writes;
        if (reg == P::TearSyncVsync) vsync = value;
        if (reg == C::AutoRefreshConfig) {
            if ((failEntry && value == P::Comparison) || (failExit && value == P::Manual))
                return false;
            config = value;
        }
        return true;
    }
};
''' + scene[start:stop] + '''
int main() {
    Ownership buffers;
    assert(buffers.stage(1, 99, ZORN_SCANOUT_BACK, 100, 101));
    assert(buffers.program(1, 102));
    assert(buffers.complete(1, ZORN_SCANOUT_BACK, ZORN_SCANOUT_BACK, 1, true, 103));
    Port normal;
    TwoTeLive510 live;
    assert(P::change(normal, P::Manual, P::Comparison).state == P::State::NotQualified);
    assert(normal.writes == 0);
    assert(live.start(normal, buffers, 181000000));
    assert(live.active && normal.config == P::Comparison && live.arm.safeLines > 0);
    live.note(180020000, false);
    live.note(0, false);
    live.note(180040000, false);
    assert(live.attempts == 3 && live.completed == 2 && live.refused == 1);
    assert(live.firstUs == 180020000 && live.lastUs == 180040000);
    assert(live.stop(normal, buffers));
    assert(!live.active && normal.config == P::Manual && live.exit == uint32_t(P::State::Applied));
    Port shortWindow;
    TwoTeLive510 noTime;
    assert(noTime.start(shortWindow, buffers, 180100000));
    assert(!noTime.active && shortWindow.writes == 0);
    Port conflict;
    conflict.unexpectedPipe = true;
    TwoTeLive510 unowned;
    assert(!unowned.start(conflict, buffers, 181000000));
    assert(conflict.writes == 0);
    Port blocked;
    blocked.qualify = false;
    TwoTeLive510 safeRefusal;
    assert(safeRefusal.start(blocked, buffers, 181000000));
    assert(!safeRefusal.active && blocked.writes == 0);
    Port partial;
    partial.failEntry = true;
    TwoTeLive510 entryFailure;
    assert(!entryFailure.start(partial, buffers, 181000000));
    assert(entryFailure.entry == uint32_t(P::State::TeRestored));
    Port noEdges;
    noEdges.emitTearEdges = false;
    TwoTeLive510 fallback;
    assert(fallback.start(noEdges, buffers, 181000000));
    assert(!fallback.active && !fallback.arm.safeLines && noEdges.config == P::Manual);
    Port failExit;
    TwoTeLive510 stopFailure;
    assert(stopFailure.start(failExit, buffers, 181000000));
    failExit.failExit = true;
    assert(!stopFailure.stop(failExit, buffers) && stopFailure.active);
    std::puts("PASS 2-TE writer ownership, transition, phase fallback and restore refusal");
}
''')
binary = output/'dynamic-two-te'
subprocess.run(('/usr/bin/clang++', '-std=c++17', '-O1', '-fsanitize=address,undefined',
                '-I', str(source), str(fixture), '-o', str(binary)), check=True)
subprocess.run((binary,), check=True)

api = runpy.run_path(Path(__file__).with_name('inspect.py'))
tag = '5' * 32
prefix = b'K80 GPU PROGRESS ' + tag.encode() + b' seq=28,state=3'
words = (6, 6, 2048, 10, 9, 1, 180020000, 180040000)
wire = b',tl510=' + '/'.join(f'{word:x}' for word in words).encode()
report, clean = api['inspect'](prefix+wire+b'\r\n', tag)
assert clean == prefix+b'\r\n'
session = dict(attempts=11, completed=10, refused=1, result='restored',
               first_DSI_completion_us=180000000, last_DSI_completion_us=180040000)
assert api['bind'](report, session) == report
try:
    api['bind'](report, session | {'last_DSI_completion_us': 180050000})
except ValueError:
    print('PASS 2-TE CDC binding to the exact session completion')
else:
    raise AssertionError('Accepted a cadence result from a different scanout window')
