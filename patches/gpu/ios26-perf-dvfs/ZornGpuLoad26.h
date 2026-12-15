// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// Borrow the elapsed-time window from caihong PadA750Dcvs.inc. A display
// wake can be only 2 ms, whereas a normal governor tick lasts 20 ms.
struct ZornGpuLoad26 {
    // NativeRing does not reuse sequence numbers. A successful fast WaitFence
    // can publish a later completion to the presenter before the next sweep.
    // This estimate is for clock voting only. Keep runtime jobs as a floor.
    static uint32_t demandDepth(uint32_t tail, uint32_t swept, uint32_t retired, uint32_t runtime)
    {
        if (retired > swept && retired <= tail) swept = retired;
        const uint32_t pending = tail > swept ? tail - swept : 0u;
        return pending > runtime ? pending : runtime;
    }

    struct Tick { uint32_t elapsed, busy; };
    Tick history[32]{};
    unsigned cursor = 0;
    uint32_t average = 0, saturatedUs = 0, lowUs = 0, idleUs = 0;
    bool lightTick = false, queuedLastTick = false;
    enum Reset { Single, Backlog, WakeOrTouch, Load, WithDisplayWait, ResetCount };
    uint32_t resets[ResetCount]{};

    void takeResets(uint32_t *out)
    {
        for (unsigned i = 0; i < ResetCount; ++i)
            out[i] = __atomic_exchange_n(&resets[i], 0u, __ATOMIC_RELAXED);
    }

    void sample(uint32_t elapsed, uint32_t busy)
    {
        if (busy > elapsed) busy = elapsed;
        history[cursor++ & 31u] = {elapsed, busy};
        uint32_t total = 0, work = 0;
        for (unsigned i = 0; i < 32 && total < 64000; ++i) {
            const auto &tick = history[(cursor - 1 - i) & 31u];
            if (!tick.elapsed) break;
            total += tick.elapsed;
            work += tick.busy;
        }
        average = total ? uint32_t(uint64_t(work) * 1000 / total) : 0;
        lightTick = elapsed && busy * 10u < elapsed;
        saturatedUs = busy * 100u >= elapsed * 95u ? advance(saturatedUs, elapsed) : 0;
    }

    static uint32_t advance(uint32_t prior, uint32_t dt)
    {
        return prior + dt < 1000000u ? prior + dt : 1000000u;
    }

    uint32_t choose(const uint32_t *khz, uint32_t cur, uint32_t cap, uint32_t elapsed,
                    bool active, bool touched, bool wake, bool touchWake, bool waiting,
                    uint32_t queued, uint32_t &reason, bool measured)
    {
        // A 10 Hz update can keep a 150 ms display hint fresh indefinitely.
        // Like PadA750Dcvs, allow low duty cycles to accumulate quiet time.
        // Exit at once on real demand, including a single expensive tick.
        const bool light = lightTick && average < (idleUs >= 300000u ? 60u : 30u);
        // A fence wake often samples a tiny 10 Hz update before retirement.
        // Tolerate only its first observation, never consecutive queued ticks.
        const bool transient = measured && elapsed <= 25000u && waiting && light &&
            queued == 1 && !queuedLastTick && !touched;
        queuedLastTick = queued != 0;
        const bool quiet = (!queued || transient) && !wake && !touchWake && (!active || (!touched && light));
        // Count interruptions of an accumulating idle period, not every busy
        // tick. Only isolate queue depth one when it was the sole blocker.
        if (idleUs && !quiet) {
            const Reset why = wake || touchWake || touched ? WakeOrTouch :
                queued >= 2 ? Backlog : queued && light ? Single : Load;
            __atomic_fetch_add(&resets[why], 1u, __ATOMIC_RELAXED);
            if (waiting) __atomic_fetch_add(&resets[WithDisplayWait], 1u, __ATOMIC_RELAXED);
        }
        idleUs = quiet ? advance(idleUs, elapsed) : 0;
        if (cur > cap) { lowUs = 0; reason = 6; return cap; }
        if (idleUs >= 300000u) { lowUs = 0; reason = 4; return 1; }

        const bool bound = waiting && (active || queued);
        const bool interaction = touched && (active || queued || waiting);
        uint32_t floor = active || queued ? 500000u : 0u;
        reason = 1;
        if (bound || interaction) {
            floor = average >= 400u || queued >= 2 ? 834000u :
                (average >= 250u ? 770000u : 680000u);
            reason = bound ? 8 : 2;
        }
        if (wake || touchWake) { floor = 770000u; reason = touchWake ? 7 : 3; }
        // Reserve the top bin for sustained pressure or real backlog.
        uint32_t need = uint32_t(uint64_t(khz[cur]) * average / 620u);
        if (average >= 820u || saturatedUs >= 12000u ||
            (queued >= 2u && average >= 550u)) {
            need = khz[cap];
            reason = 9;
        }
        if (need < floor) need = floor;
        uint32_t want = 1;
        while (want < cap && khz[want] < need) ++want;
        if (want >= cur) { lowUs = 0; return want; }
        lowUs = advance(lowUs, elapsed);
        if (lowUs < (bound ? 240000u : 120000u)) return cur;
        // The caller may lose a vote to a busy transport. Keep the elapsed
        // time through that outcome only. Re-evaluate demand on the next
        // sample, never resubmit an old level or skip thermal checks.
        return cur - 1u;
    }

    bool finishDownVote(uint32_t cur, uint32_t target, int result)
    {
        if (target >= cur || !lowUs) return false;
        if (result == 1) return true;
        lowUs = 0;
        return false;
    }

    static bool boostBus(uint32_t level, bool waiting, bool touched, bool active, uint32_t reason)
    {
        return reason != 4u && (level >= 7u || waiting || (touched && active));
    }
};
