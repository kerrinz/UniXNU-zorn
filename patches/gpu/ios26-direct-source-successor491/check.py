#!/usr/bin/env python3
"""Exercise the actual early successor gate with the existing queue and lease."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys

source, out = (Path(arg).resolve() for arg in sys.argv[1:3])
out.mkdir(parents=True, exist_ok=True)
native = source.read_text()
start = native.index('void IOMobileFramebuffer::admitLiveSuccessor396()')
end = native.index('\n#endif', start)
queue = native[start:end]
start = native.index('        if (deferLiveSwap(drawn)) return retryAfterRestore();')
end = native.index('        const unsigned index', start)
gate = native[start:end]
assert native.index('if (gpuReadLease && !recorderReadsSource) gpuReadLease->release();') < start
program = native.index('wrotePixels = live->transfer', end)
assert '->admitLiveSuccessor396(); }, this);' in native[program:program+500]
owner_uncertain = native.index('if (live->buffers.uncertain())', program)
assert native.index('closeLiveSuccessor473();', owner_uncertain) < native.index('retireQueueHead();', owner_uncertain)

unit = out/'direct-source-successor.cpp'
unit.write_text('''#include "ZornGen7Present26.h"
#include <cassert>
#include <cstdio>
constexpr unsigned SWAP_QUEUE = 2;
static unsigned queueDepth = 1;
static unsigned swapQueue() { return queueDepth; }
extern "C" int zorn_gen7_present_begin_frame26(uint32_t fence) { return fence ? 2 : -1; }
extern "C" void zorn_gen7_present_end26() {}
struct Lock { bool held = false; unsigned wakes = 0; };
static void IOLockLock(Lock *lock) { assert(!lock->held); lock->held = true; }
static void IOLockUnlock(Lock *lock) { assert(lock->held); lock->held = false; }
static void IOLockWakeup(Lock *lock, const unsigned *, bool one) { assert(lock->held && one); ++lock->wakes; }
struct IOMobileFramebuffer {
    Lock queue;
    Lock *fSwapLock = &queue;
    bool fZornPresenterStopped = false, fZornSuccessorSlot396 = false;
    unsigned fSwapsWaiting = 1;
    bool expired = false;
    bool deferLiveSwap(unsigned) const { return expired; }
    bool retryAfterRestore() { closeLiveSuccessor473(); return false; }
    void admitLiveSuccessor396();
    void closeLiveSuccessor473();
    bool check(bool logical, ZornGen7PresentLease26 *gpuReadLease, bool recorderReadsSource) {
        const unsigned drawn = 1;
''' + gate + '''
        return true;
    }
};
''' + queue + '''
int main() {
    IOMobileFramebuffer fb;
    ZornGen7PresentLease26 lease{2};
    assert(fb.check(true, &lease, false) && !fb.fZornSuccessorSlot396);
    lease.release();
    assert(fb.check(false, &lease, false) && !fb.fZornSuccessorSlot396);
    assert(fb.check(true, nullptr, false) && !fb.fZornSuccessorSlot396);
    assert(fb.check(true, &lease, true) && !fb.fZornSuccessorSlot396);
    fb.fZornPresenterStopped = true;
    assert(fb.check(true, &lease, false) && !fb.fZornSuccessorSlot396);
    fb.fZornPresenterStopped = false;
    assert(fb.check(true, &lease, false) && fb.fZornSuccessorSlot396 && fb.queue.wakes == 1);
    assert(fb.check(true, &lease, false) && fb.fSwapsWaiting == 1 && fb.queue.wakes == 1);
    fb.expired = true;
    assert(!fb.check(true, &lease, false) && !fb.fZornSuccessorSlot396);
    fb.expired = false;
    queueDepth = SWAP_QUEUE;
    assert(fb.check(true, &lease, false) && !fb.fZornSuccessorSlot396 && fb.queue.wakes == 1);
    std::puts("PASS early direct successor only after release, expiry cleanup and one-slot wake");
}
''')
binary = out/'direct-source-successor'
cmd = ['xcrun','clang++','-std=c++17','-O1','-g','-fsanitize=address,undefined',
       '-fno-sanitize-recover=all','-I'+str(source.parent),str(unit),'-o',str(binary)]
subprocess.run(cmd,check=True,timeout=30)
result = subprocess.check_output([binary],text=True,timeout=10).strip()
print(result)
(out/'result.json').write_text(json.dumps(dict(passed=True, command=cmd, result=result,
    source_sha256=hashlib.sha256(source.read_bytes()).hexdigest()),indent=2)+'\n')
