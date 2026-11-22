#!/usr/bin/env python3
"""Exercise the paired cadence transaction against a register-backed fake."""
from pathlib import Path
import runpy
import subprocess
import sys

source, work = (Path(arg).resolve() for arg in sys.argv[1:])
work.mkdir(parents=True, exist_ok=True)
text = (source/'ZornUiSceneService269.cpp').read_text()
start = text.index('template<class Port, class Wait, class Copy, class OwnsFront>\nbool compareOrdinaryCadence524')
end = text.index('struct TwoTeLive510', start)
test = work/'native-cadence-pair.cpp'
test.write_text('''#include "ZornK80AutorefreshPeriod347.h"
#include "ZornPostAutoRefresh479.h"
#include <cassert>
#include <cstdio>
namespace P = ZornK80AutorefreshPeriod347;
namespace C = P::Cmd;
struct Port {
    uint32_t config = P::Inherited, vsync = P::ExternalTe, frames = 0;
    uint64_t time = 180000000;
    unsigned writes = 0;
    bool failRestore = false, failFastSample = false, refuse = false;
    bool lease() { return true; }
    uint64_t nowUs() { return time; }
    void delayMs(unsigned ms) {
        time += ms * 1000u;
        if (ms == 1000) frames += config == P::Comparison ? 60 : 2;
    }
    bool readIntf(uint32_t reg, uint32_t &out) {
        if (reg == P::TearSyncVsync) out = vsync;
        else if (reg == C::AutoRefreshConfig) out = config;
        else if (reg == C::InterfaceFrames || reg == 0xa4) {
            if (config == P::Comparison && failFastSample) return false;
            out = frames;
        } else out = 0;
        return true;
    }
    bool readDsi(uint32_t, uint32_t &out) { out = 0; return true; }
    bool readTear(uint32_t, uint32_t &out) { out = refuse ? 1 : 0; return true; }
    bool writeIntf(uint32_t reg, uint32_t value) {
        ++writes;
        if (reg == C::AutoRefreshConfig) {
            if (failRestore && value == P::Inherited) return false;
            config = value;
        } else vsync = value;
        return true;
    }
};
''' + text[start:end] + '''
bool observe(Port &port, uint64_t deadline, uint32_t (&out)[12], unsigned lostAt = 0) {
    unsigned waits = 0, copies = 10;
    auto wait = [&](unsigned ms) {
        assert(ms && ms <= 1000);
        ++waits;
        copies += 25;
        port.delayMs(ms);
    };
    return compareOrdinaryCadence524(port, deadline, wait, [&]{ return copies; },
        [&]{ return !lostAt || waits < lostAt; }, out);
}
int main() {
    uint32_t out[12]{};
    Port normal;
    assert(observe(normal,190000000,out));
    assert(normal.config == P::Inherited && out[2] == 2 && out[6] == 300 && out[5]-out[4] >= 5400000 && out[5] <= 186500000);
    uint32_t empty[12]{};
    assert(out[8]==10 && out[9]==35 && out[10]==35 && out[11]==185);
    Port lost;
    assert(!observe(lost,190000000,empty,2));
    assert(lost.config==P::Comparison && empty[4]==0);
    Port lostBeforeChange;
    assert(!observe(lostBeforeChange,190000000,empty,1) && !lostBeforeChange.writes);
    Port shortWindow;
    assert(observe(shortWindow,182000000,empty));
    assert(shortWindow.writes == 0 && empty[4] == 0);
    Port refused;
    refused.refuse = true;
    assert(observe(refused,190000000,empty));
    assert(refused.writes == 0 && empty[4] == 0);
    Port failedSample;
    failedSample.failFastSample = true;
    assert(observe(failedSample,190000000,empty));
    assert(failedSample.config == P::Inherited && failedSample.writes > 0 && empty[4] == 0);
    Port failedRestore;
    failedRestore.failRestore = true;
    assert(!observe(failedRestore,190000000,empty));
    assert(empty[4] == 0);
    std::puts("PASS v526 same-layout counters, no-write refusal, bounded admission and verified restore");
}
''')
binary = work/'native-cadence-pair'
subprocess.run(['clang++','-std=c++17','-O1','-fsanitize=address,undefined','-I',str(source),
                str(test),'-o',str(binary)],check=True)
subprocess.run([str(binary)],check=True)
api = runpy.run_path(Path(__file__).with_name('inspect.py'))
tag = '2'*32
prefix = b'K80 GPU PROGRESS ' + tag.encode() + b' seq=0,state=4'
words = (180000000,181000000,2,3,181005000,182005000,60,61)
wire = b',ar526=' + '/'.join(f'{word:x}' for word in words).encode() + b',cp524=a/23/23/3c'
pair, clean = api['inspect'](prefix+wire+b'\r\n',tag)
assert clean == prefix+b'\r\n' and pair['two_te']['copied_delta'] == 25
assert api['bind'](pair,{'result':'restored','stop_us':179000000},{'start_us':183000000}) == pair
try:
    api['bind'](pair,{'result':'restored','stop_us':179000000},{'start_us':182000000})
except ValueError:
    print('PASS v526 archive decode and non-overlapping restore windows')
else:
    raise AssertionError('Accepted overlapping post-restore sample')
