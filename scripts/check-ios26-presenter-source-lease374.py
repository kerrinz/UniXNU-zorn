#!/usr/bin/env python3
"""Exercise the native presenter scope and its framebuffer lease boundaries."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess


FIXTURE = r'''
#include "ZornGen7Present26.h"
#include "ZornPresenterScope298.h"
#include "ZornPresentCost278.h"
#include <cassert>
#include <future>
#include <mutex>
#include <thread>

static std::mutex registry, issuer;
static unsigned releases;
static int mode = 2;
static bool registryHeld;

extern "C" int zorn_gen7_present_begin_frame26(uint32_t fence)
{
    assert(fence == (mode == 1 ? 0u : 7u));
    if (mode > 0) {
        registry.lock();
        registryHeld = true;
        if (mode == 2) issuer.lock();
    }
    return mode;
}
extern "C" void zorn_gen7_present_end26()
{
    assert(registryHeld);
    if (mode == 2) issuer.unlock();
    registryHeld = false;
    registry.unlock();
    ++releases;
}
static bool canSubmit()
{
    bool allowed = false;
    std::thread other([&] {
        if (issuer.try_lock()) {
            allowed = true;
            issuer.unlock();
        }
    });
    other.join();
    return allowed;
}

struct Clock {
    uint64_t ticks = 0;
    uint64_t now() { return ++ticks; }
    uint64_t toMicros(uint64_t delta) { return delta; }
};
static uint64_t mach_absolute_time() { return 10; }
static bool IOLockTryLock(std::mutex *lock) { return lock->try_lock(); }
static void IOLockUnlock(std::mutex *lock) { lock->unlock(); }

struct Surface { uint32_t sid = 42; };
struct Fixture {
    std::mutex writer;
    std::mutex *fLock = &writer;
    struct Request {
        bool reserved = false;
        bool writerShouldYield(uint64_t) const { return reserved; }
    } fZornWriterRequest350;
    unsigned sourceReads = 0, transfers = 0, recordedFrames = 0, dequeued = 0;
    bool recording = false, earlyReturn = false, acquireFails = false;
    bool fRecDone = false, stopped339 = false;
    void *fRecBase = nullptr;

    bool show(const void *, Surface **surfaces, const ZornSwapPhases349 *,
              ZornGen7PresentLease26 *gpuReadLease = nullptr)
    {
        if (!gpuReadLease) writer.lock();
        if (mode == 2) assert(!canSubmit());
        assert(registryHeld);
        ++dequeued;
        if (earlyReturn) { writer.unlock(); return false; }
        ++sourceReads;
        auto *recorded = surfaces[0];
        fRecBase = recording ? this : nullptr;
        BEFORE_TRANSFER
        ++transfers; // This boundary reads the completed panel buffer.
        if (mode == 2) assert(canSubmit() == !(recording && !fRecDone));
        if (recording && !fRecDone) {
            assert(registryHeld && (mode != 2 || !canSubmit()));
            ++recordedFrames; // The real recorder reads the IOSurface.
        }
        AFTER_RECORD
        writer.unlock();
        return true;
    }

    ZornPresenterOutcome298 run()
    {
        Clock clock;
        ZornPresentCost278 cost;
        uint64_t observed = 0;
        Surface pixels;
        Surface *surfaces[1]{&pixels};
        const void *swap = nullptr;
        ZornSwapPhases349 phase349;
        return zorn26_present_frame298<1, ZornGen7PresentLease26>(
            1, mode == 1 ? 0 : 7, 10, 20, surfaces, observed, clock, cost,
            [&](Surface *) { assert(registryHeld && !canSubmit()); return !acquireFails; },
            [](uint32_t *tail, uint32_t *done) { *tail = *done = 7; return true; },
            [](uint32_t) { return 7; },
            [&] { return uint64_t(transfers); },
            SHOW_CALLBACK, &phase349);
    }
};

int main()
{
    for (unsigned test = 0; test < 9; ++test) {
        mode = test == 5 ? 1 : test == 6 ? 0 : test == 7 ? -1 : 2;
        Fixture fb;
        fb.recording = test == 1 || test == 2;
        fb.fRecDone = test == 2;
        fb.earlyReturn = test == 8;
        fb.fZornWriterRequest350.reserved = test == 4;
        releases = 0;
        // The other thread holds the framebuffer writer during attempt 3.
        std::promise<void> writerHeld, retryFinished;
        auto entered = writerHeld.get_future();
        auto done = retryFinished.get_future();
        std::thread blocker;
        if (test == 3) {
            blocker = std::thread([&] {
                std::lock_guard<std::mutex> hold(fb.writer);
                writerHeld.set_value();
                done.wait();
            });
            entered.wait();
        }
        const auto out = fb.run();
        retryFinished.set_value();
        if (blocker.joinable()) blocker.join();
        assert(!registryHeld && releases == unsigned(mode > 0) && canSubmit());
        if (test == 4 || test == 3 || test == 6) {
            assert(!out.readable && !out.completed && !out.terminal &&
                   !fb.dequeued && !fb.sourceReads && !fb.transfers);
        } else if (test == 7) {
            assert(!out.completed && out.terminal && !fb.dequeued);
        } else if (test == 8) {
            assert(out.completed && fb.stopped339 && fb.dequeued == 1 && !fb.sourceReads);
        } else {
            assert(out.readable && out.completed && !out.terminal && out.copied);
            assert(fb.dequeued == 1 && fb.sourceReads == 1 && fb.transfers == 1);
            assert(fb.recordedFrames == unsigned(test == 1));
        }
    }
    Fixture fb;
    mode = 2;
    releases = 0;
    fb.acquireFails = true;
    const auto refused = fb.run();
    assert(refused.terminal && !refused.completed && !fb.dequeued && releases == 1 && canSubmit());
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--lease-header', type=Path)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--sanitizer', choices=('address,undefined', 'thread'), required=True)
    args = parser.parse_args()
    args.out.mkdir()
    framebuffer = args.source / 'MiniIOMobileFramebuffer.cpp'
    source = framebuffer.read_text()
    # Use the production callback and the exact release sites in show().
    if args.lease_header:
        lease_header = args.lease_header
        code = FIXTURE.replace('BEFORE_TRANSFER', '(void)recorded;').replace('AFTER_RECORD', '')
        code = code.replace('SHOW_CALLBACK', '[&]() { stopped339 = !show(swap, surfaces, &phase349); }')
    else:
        lease_header = args.source / 'ZornGen7Present26.h'
        lo = source.index('[&](ZornGen7PresentLease26 *gpuReadLease)')
        hi = source.index('}, &phase349);', lo)
        callback = source[lo:hi + 1]
        lo = source.index('const bool recorderReadsSource = ')
        hi = source.index('#endif', lo)
        early = source[lo:hi]
        late = next(line for line in source.splitlines()
                    if 'gpuReadLease && recorderReadsSource' in line)
        assert source.count('gpuReadLease->release()') == 2
        assert source.index('drawLayer(s, src, dst, target, wrotePixels') < lo
        assert hi < source.index('wrotePixels = live->transfer(')
        assert source.index('record(recorded);') < source.index(late)
        code = FIXTURE.replace('BEFORE_TRANSFER', early).replace('AFTER_RECORD', late)
        code = code.replace('SHOW_CALLBACK', callback)
    fixture = args.out / 'fixture.cpp'
    fixture.write_text(code.replace('"ZornGen7Present26.h"', json.dumps(str(lease_header.resolve()))))
    binary = args.out / 'fixture'
    command = ['xcrun', 'clang++', '-g', '-std=c++17', '-pthread', '-fsanitize=' + args.sanitizer,
               '-I' + str(args.source.resolve()), str(fixture), '-o', str(binary)]
    env = os.environ | dict(ASAN_OPTIONS='symbolize=0', UBSAN_OPTIONS='symbolize=0:halt_on_error=1',
                            TSAN_OPTIONS='symbolize=0:halt_on_error=1')
    runs = []
    for argv in (command, [str(binary)]):
        run = subprocess.run(argv, env=env, capture_output=True, text=True, timeout=120)
        runs.append(dict(command=argv, exit=run.returncode, stderr=run.stderr, stdout=run.stdout))
        (args.out / 'commands.json').write_text(json.dumps(runs, indent=2) + '\n')
        if run.returncode:
            raise SystemExit(run.stderr or run.returncode)
    sources = (framebuffer, args.source / 'ZornPresenterScope298.h', lease_header, Path(__file__))
    result = dict(passed=True, controls=10, sanitizer=args.sanitizer, phone_access=False,
                  sources={str(p.resolve()): hashlib.sha256(p.read_bytes()).hexdigest() for p in sources})
    (args.out / 'result.json').write_text(json.dumps(result, indent=2) + '\n')
    print('PASS presenter IOSurface read lease, DSI overlap, writer deferral, recorder, and error paths')


if __name__ == '__main__':
    main()
