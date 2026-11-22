#!/usr/bin/env python3
"""Verify deferred live scrubbing preserves zero-before-reuse and the old worker."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys

source, out = (Path(arg).resolve() for arg in sys.argv[1:3])
out.mkdir(parents=True, exist_ok=True)
fb = source/'MiniIOMobileFramebuffer.cpp'
surface = source/'MiniIOSurface.cpp'
native = fb.read_text()
a = native.index('#if defined(ZORN_IOS26)\n        // Live scanout keeps the presenter')
b = native.index('MiniIOSurfaceClearKept();', a) + len('MiniIOSurfaceClearKept();')
gate = native[a:b]
cache = surface.read_text()
a = cache.index('void\nMiniIOSurfaceClearKept(void)')
b = cache.index('\nvoid\nMiniIOSurface::free(void)',a)
logic = cache[a:b]
assert 'thread_call_enter_delayed(gSurfaceClearing, deadline)' in logic
assert 'surfaceMemoryWriteBack(memory->getBytesNoCopy(), gSurfaceClear ? bytes : PAGE_SIZE);' in logic
unit = out/'kept-clear.cpp'
unit.write_text('''#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <strings.h>
#include <vector>
#ifndef __unused
#define __unused __attribute__((unused))
#endif
using vm_size_t = size_t;
using AbsoluteTime = uint64_t;
using thread_call_param_t = void *;
constexpr size_t SURFACE_KEEP_FROM = 32, SURFACE_KEPT = 4, PAGE_SIZE = 16;
constexpr unsigned SURFACE_CLEAR_MS = 40, kMillisecondScale = 1;
constexpr int kernel_task = 0, kIODirectionInOut = 1, kIOMemoryKernelUserShared = 2;
static unsigned callCount, writeBacks;
struct IOLock { bool held = false; };
static IOLock keptLock, *gSurfaceKeptLock = &keptLock;
static void IOLockLock(IOLock *lock) { assert(!lock->held); lock->held = true; }
static void IOLockUnlock(IOLock *lock) { assert(lock->held); lock->held = false; }
static void surfaceMemoryWriteBack(const void *, vm_size_t) { assert(!keptLock.held); ++writeBacks; }
static void OSIncrementAtomic(uint32_t *count) { ++*count; }
static uint64_t mach_absolute_time() { return 1; }
static void clock_interval_to_deadline(unsigned ms, unsigned, AbsoluteTime *deadline) { *deadline = ms; }
static unsigned gSurfaceClearing;
static void thread_call_enter_delayed(unsigned, AbsoluteTime deadline) {
    assert(deadline == SURFACE_CLEAR_MS);
    assert(!keptLock.held);
    ++callCount;
}
struct IOBufferMemoryDescriptor {
    std::vector<uint8_t> bytes;
    explicit IOBufferMemoryDescriptor(size_t size) : bytes(size) {}
    static IOBufferMemoryDescriptor *inTaskWithOptions(int, int, size_t size, size_t) {
        return new IOBufferMemoryDescriptor(size);
    }
    uint8_t *getBytesNoCopy() { return bytes.data(); }
    size_t getCapacity() const { return bytes.size(); }
    unsigned getRetainCount() const { return 1; }
    void release() { delete this; }
};
static struct {
    IOBufferMemoryDescriptor *memory;
    bool clear, busy;
    uint64_t since;
} gSurfaceKept[SURFACE_KEPT]{};
static uint32_t gSurfacesNotKept[2], gSurfacesGivenAgain, gSurfaceClear = 1;
''' + logic + '''
static void afterPresent(bool live) {
    [[maybe_unused]] const struct { uint64_t previousDoneUs; } fZornGap470{live ? 1u : 0u};
''' + gate + '''
}
static void fill(IOBufferMemoryDescriptor *m) { std::fill(m->bytes.begin(),m->bytes.end(),0xca); }
static bool zero(const IOBufferMemoryDescriptor *m) {
    return std::all_of(m->bytes.begin(),m->bytes.end(),[](uint8_t c) { return c == 0; });
}
int main() {
    auto *m = new IOBufferMemoryDescriptor(64);
    fill(m);
    surfaceMemoryBack(m);
    assert(callCount == 1);
    afterPresent(true);
    assert(!zero(m) && writeBacks == 0);
    assert(surfaceMemory(64) == m && zero(m) && writeBacks == 1);
    fill(m);
    surfaceMemoryBack(m);
    afterPresent(false);
    assert(zero(m) && writeBacks == 2);
    assert(surfaceMemory(64) == m && writeBacks == 2);
    fill(m);
    surfaceMemoryBack(m);
    afterPresent(true);
    assert(!zero(m));
    surfaceMemoryClear(nullptr,nullptr);
    assert(zero(m) && writeBacks == 3 && callCount == 3);
    assert(surfaceMemory(64) == m && writeBacks == 3);
    m->release();
    std::puts("PASS live presenter deferral, worker scheduling and synchronous zero-before-reuse");
}
''')
binary = out/'check'
command = ['xcrun','clang++','-std=c++17','-O1','-g','-DZORN_IOS26=1',
           '-fsanitize=address,undefined','-fno-sanitize-recover=all',str(unit),'-o',str(binary)]
subprocess.run(command,check=True,timeout=30)
result = subprocess.check_output([binary],text=True,timeout=10).strip()
print(result)
(out/'result.json').write_text(json.dumps(dict(passed=True, result=result, command=command,
    inputs={str(p):hashlib.sha256(p.read_bytes()).hexdigest() for p in (fb,surface)}),indent=2)+'\n')
