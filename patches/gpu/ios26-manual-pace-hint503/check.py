#!/usr/bin/env python3
"""Exercise the real software pacing and manual hint boundary."""
from pathlib import Path
import subprocess
import sys

source, output = (Path(arg).resolve() for arg in sys.argv[1:])
output.mkdir(parents=True, exist_ok=True)
native = (source/'MiniIOMobileFramebuffer.cpp').read_text()
start = native.index('uint64_t\nIOMobileFramebuffer::paceSwap(')
end = native.index('\n/* The run is about to end', start)
function = native[start:end]
assert 'IOLockTryLock' not in function and 'fZornLiveScanout348' not in function
assert native.index('fb->fZornLiveScanout348 = &s;') < native.index('&fb->fZornManualPaceDeadline503, s.deadline')
assert native.index('&fb->fZornManualPaceDeadline503, 0') < native.index('fb->fZornLiveScanout348 = nullptr;')
assert native.count('__atomic_store_n(&fZornManualPaceDeadline503, 0') == 4
unit=output/'manual-pace.cpp'
unit.write_text('''#include <cassert>
#include <cstdint>
#include <cstdio>
#define ZORN_IOS26 1
constexpr uint64_t NSEC_PER_SEC = 1000;
static bool gOnTheBeat = true;
static uint64_t sleepUntil = 0;
void nanoseconds_to_absolutetime(uint64_t us, uint64_t *out) { *out = us; }
void clock_delay_until(uint64_t timestamp) { sleepUntil = timestamp; }
uint64_t mach_absolute_time() { return sleepUntil; }
struct IOMobileFramebuffer {
    uint64_t fZornManualPaceDeadline503 = 0, fBeat = 0, fReady = 0;
    uint64_t fStatOnBeat = 0, fStatBeatWait = 0;
    bool fScan = false;
    uint32_t refreshHz() { return 100; }
    uint64_t paceSwap(uint64_t);
};
''' + function + '''
int main() {
    IOMobileFramebuffer fb;
    fb.fBeat = fb.fReady = 10;
    __atomic_store_n(&fb.fZornManualPaceDeadline503, 100, __ATOMIC_RELEASE);
    assert(fb.paceSwap(11) == 11 && fb.fBeat == 0 && !sleepUntil);
    assert(fb.paceSwap(99) == 99 && fb.fBeat == 0);
    assert(fb.paceSwap(100) == 100 && fb.fBeat == 100);
    assert(fb.paceSwap(101) > 101 && fb.fStatOnBeat == 1);
    __atomic_store_n(&fb.fZornManualPaceDeadline503, 0, __ATOMIC_RELEASE);
    assert(fb.paceSwap(111) >= 111 && fb.fStatOnBeat == 2);
    std::puts("PASS v503 manual deadline, software phase restart, ordinary pacing");
}
''')
binary = output/'manual-pace'
subprocess.run(['clang++', '-std=c++17', '-O1', '-fsanitize=address,undefined',
                str(unit), '-o', str(binary)], check=True)
subprocess.run([str(binary)], check=True)
