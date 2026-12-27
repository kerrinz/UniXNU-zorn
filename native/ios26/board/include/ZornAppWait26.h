// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// Test-only comparison on the existing unlocked NativeRing IRQ wait.
// The caller still owns the timeout and the only reads of the real fence.
struct ZornAppWait26 {
    enum Field { Calls, Blocks, Timers, Extended, TimerReady, WallUs, Fields };
    static constexpr unsigned Groups = 2;
    static constexpr uint32_t ShortNs = 200000, LongNs = 800000;
    bool adaptive;
    uint32_t streak = 0, blocks = 0, timers = 0, extended = 0;
    bool lastTimer = false, ready = false;

    // Mix consecutive fence IDs so alternating two-submit frames don't
    // systematically assign all first or last jobs to the same group.
    static bool group(uint32_t fence)
    {
        fence ^= fence >> 16;
        fence *= 0x7feb352du;
        fence ^= fence >> 15;
        fence *= 0x846ca68bu;
        return (fence ^ (fence >> 16)) & 1u;
    }

    uint32_t step(uint64_t remainingNs) const
    {
        const uint32_t limit = adaptive && streak >= 2 ? LongNs : ShortNs;
        return remainingNs < limit ? uint32_t(remainingNs) : limit;
    }

    void woke(uint32_t ns, bool timer)
    {
        ++blocks;
        extended += ns > ShortNs;
        timers += timer;
        lastTimer = timer;
        streak = timer ? (streak < 2 ? streak + 1 : 2) : 0;
    }

    void read(bool complete)
    {
        if (lastTimer && complete) ready = true;
        lastTimer = false;
    }

    void publish(uint32_t *out, uint64_t elapsedNs) const
    {
        if (!blocks) return;
        const uint32_t values[Fields] = {1, blocks, timers, extended, uint32_t(ready),
                                         uint32_t(elapsedNs / 1000)};
        for (unsigned i = 0; i < Fields; ++i)
            __atomic_fetch_add(&out[unsigned(adaptive) * Fields + i], values[i], __ATOMIC_RELAXED);
    }
};
