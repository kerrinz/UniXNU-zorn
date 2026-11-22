#!/usr/bin/env python3
"""Exercise the native fallback, mode timing, VSync deadlines and pacing on the host."""

import argparse
import hashlib
import json
from pathlib import Path
import subprocess


STUBS = r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#define TUNABLE(type, name, key, value) type name = value
constexpr uint64_t NSEC_PER_SEC = 1000000000;
static uint64_t now = 0, delayedUntil = 0;
static bool gotLock = true;
uint64_t mach_absolute_time() { return now; }
bool IOLockTryLock(void *) { return gotLock; }
void IOLockUnlock(void *) {}
void nanoseconds_to_absolutetime(uint64_t ns, uint64_t *ticks) { *ticks = ns; }
void clock_delay_until(uint64_t next) { now = delayedUntil = next; }
void thread_call_enter_delayed(void *, uint64_t next) { delayedUntil = next; }
void IOLog(const char *, ...) {}
namespace Trace348 { constexpr unsigned Attempts = 0, MaxFlips = 32; }
struct Session {
    uint64_t deadline;
    struct { bool retained; bool uncertain() const { return retained; } } buffers;
    uint32_t out[1]{};
};
struct IOMobileFramebuffer {
    Session *fZornLiveScanout348 = nullptr;
    void *fLock = nullptr;
    bool fScan = false;
    uint64_t fBeat = 0, fReady = 0, fStatOnBeat = 0, fStatBeatWait = 0;
    uint64_t paceSwap(uint64_t);
};
struct IOMobileFramebufferUserClient {
    uint64_t fVSyncTime = 0;
    void *fVSyncCall = nullptr;
    void armVSync();
};
'''

ASSERTIONS = r'''
int main()
{
    assert(refreshHz() == EXPECTED_HZ);
    const uint64_t period = NSEC_PER_SEC / EXPECTED_HZ;
    assert(modeAndProperties(EXPECTED_HZ) == period);
    gRefreshHz = 90;
    assert(refreshHz() == 90 && modeAndProperties(90) == NSEC_PER_SEC / 90);
    for (uint32_t invalid : {0u, 241u, UINT32_MAX}) {
        gRefreshHz = invalid;
        assert(refreshHz() == EXPECTED_HZ);
    }
    gRefreshHz = EXPECTED_HZ;
    IOMobileFramebufferUserClient client;
    now = NSEC_PER_SEC;
    client.armVSync();
    assert(delayedUntil == now + period);
    now += period;
    client.armVSync();
    assert(delayedUntil == now + period);
    now += 4 * period;
    client.armVSync();
    assert(delayedUntil == now + period);

    IOMobileFramebuffer fb;
    uint64_t first = now;
    assert(fb.paceSwap(first) == first);
    assert(fb.fBeat == first && fb.fStatOnBeat == 0);
    now += period / 4;
    uint64_t thisFrame = now;
    const uint64_t aim = period * 3 / 8;
    const uint64_t expected = first + period - (first + period - thisFrame - aim) / 8;
    assert(fb.paceSwap(thisFrame) == expected);
    assert(fb.fStatOnBeat == 1 && fb.fStatBeatWait == expected - thisFrame);
#ifdef ZORN_IOS26
    Session live{now + 3 * period, {false}, {0}};
    fb.fZornLiveScanout348 = &live;
    now += period / 4;
    const auto liveBegan = now;
    assert(fb.paceSwap(liveBegan) == liveBegan && fb.fBeat == 0 && fb.fStatOnBeat == 1);
    live.out[Trace348::Attempts] = Trace348::MaxFlips;
    assert(fb.paceSwap(liveBegan) == liveBegan && fb.fBeat == liveBegan);
#endif
    std::printf("default_hz=%u period_ns=%llu\n", unsigned(EXPECTED_HZ),
                static_cast<unsigned long long>(period));
}
'''


def extract(path):
    txt = path.read_text()

    def between(first, last):
        start = txt.index(first)
        return txt[start:txt.index(last, start)]

    definitions = between('#define kFBNotifyTypes', '#define FRAME_TIMES')
    tunables = between('static TUNABLE(uint32_t, gRefreshHz', '#if UNIXNU_IOS26')
    fallback = between('static inline uint32_t\nrefreshHz(', 'static inline uint32_t\nrecStep(')
    pace = between('uint64_t\nIOMobileFramebuffer::paceSwap(', '/* The run is about to end')
    timer = between('void\nIOMobileFramebufferUserClient::armVSync(', '/*\n * One refresh:')
    mode = between('const uint32_t hz = refreshHz();', '\tuint8_t colorData')
    properties = between('nanoseconds_to_absolutetime(NSEC_PER_SEC / hz, &frameTicks);', '\tOSSafeReleaseNULL(timings);')
    return '\n'.join((
        '#include <initializer_list>\n' + STUBS,
        definitions, tunables, fallback, pace, timer,
        '''
uint64_t modeAndProperties(unsigned expected) {
    const uint32_t fWidth = 1125, fHeight = 2436;
    uint64_t frameTicks = 0;
    void *refresh = nullptr;
    unsigned machValues = 0, fixedPointValues = 0;
    auto setNumber = [&](void *, const char *key, uint64_t value) {
        if (!std::strcmp(key, "displayMinRefreshIntervalMachTime") ||
            !std::strcmp(key, "displayMaxRefreshIntervalMachTime")) {
            assert(value == NSEC_PER_SEC / expected);
            ++machValues;
        } else if (!std::strcmp(key, "displayMinRefreshInterval") ||
                   !std::strcmp(key, "displayMaxRefreshInterval")) {
            assert(value == (1ULL << 32) / expected);
            ++fixedPointValues;
        }
    };
    auto setProperty = [&](const char *key, void *) {
        assert(!std::strcmp(key, "IOMFBDisplayRefresh") && machValues == 2 && fixedPointValues == 2);
    };
''',
        mode, properties,
        '''
    assert(hz == expected && timingData[14] == (expected << 16));
    assert(pixelClock == uint64_t(hTotal) * vTotal * expected);
    return frameTicks;
}
''', ASSERTIONS))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--baseline', required=True, type=Path)
    parser.add_argument('--candidate', required=True, type=Path)
    parser.add_argument('--out', required=True, type=Path)
    args = parser.parse_args()
    args.out.mkdir()
    cases = (
        ('baseline', args.baseline, 60, ('-DZORN_IOS26=1',)),
        ('candidate', args.candidate, 120, ('-DZORN_IOS26=1', '-DZORN_IOS26_FB_DEFAULT_HZ=120')),
        ('no_board_option', args.candidate, 60, ('-DZORN_IOS26=1',)),
        ('non_zorn', args.candidate, 60, ('-DZORN_IOS26_FB_DEFAULT_HZ=120',)),
    )
    results = {}
    for name, source, hz, flags in cases:
        fixture = args.out / (name + '.cpp')
        fixture.write_text(extract(source))
        binary = args.out / name
        command = ['xcrun', 'clang++', '-std=c++17', '-O1', '-fsanitize=address,undefined',
                   '-fno-sanitize-recover=all', *flags, f'-DEXPECTED_HZ={hz}', str(fixture), '-o', str(binary)]
        subprocess.run(command, check=True, timeout=30)
        message = subprocess.check_output([binary.resolve()], text=True, timeout=10).strip()
        results[name] = dict(command=command, result=message,
                             source_sha256=hashlib.sha256(source.read_bytes()).hexdigest())
        print(name, message)
    (args.out / 'result.json').write_text(json.dumps(dict(passed=True, cases=results, phone_access=False,
                                                      hardware_qualified=False), indent=2)+'\n')


if __name__ == '__main__':
    main()
