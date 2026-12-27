// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// Test only. A change of client predicts a possible context handover.
// The tag is neither an object reference nor an authorization token.
// Reuse/collisions can only suppress a hint. A stale fence is rechecked by
// the normal IRQ waiter. Its result never satisfies the actual handover.
struct ZornHandover26 {
    enum Field { Hints, HintUs, HintOver200, Drains, DrainUs, DrainOver200,
                 AppUs, RuntimeUs, IdleUs, OtherUs, SubmitCalls, SubmitUs,
                 MapCalls, MapUs, OtherCalls, OtherOpUs, RingCalls, RingUs, DelayCalls,
                 DelayUs, FirstReady, ReleaseCalls, ReleaseUs,
                 Selected, Entered, Invalid, InvalidAppUs, IrqSleeps, Timers, Extended, Windows, WindowUs, WindowSleeps, WindowTimers, WindowCaptures, Fields };
    enum class Operation { Submit, Map, Other };
    struct Drain {
        uint64_t app = 0, runtime = 0, idle = 0;
        uint64_t ringUs = 0, delayUs = 0, releaseUs = 0;
        uint32_t ringCalls = 0, delayCalls = 0, firstReady = 0, releaseCalls = 0;

        bool selected = false, entered = false;
        uint32_t sleeps = 0, timers = 0, extended = 0;
        uint32_t streak = 0, budgetUs = 0;
        uint64_t beganUs = 0;

        // The budget is the original per-fence remainder. Start the bound
        // before the actual wait so instrumentation cannot extend it.
        uint32_t step(uint64_t now) const
        {
            if (now < beganUs || now - beganUs >= budgetUs) return 0;
            const uint32_t left = budgetUs - uint32_t(now - beganUs);
            const uint32_t limit = streak >= 2 ? 400u : 100u;
            return left < limit ? left : limit;
        }

        void woke(uint32_t us, bool timer)
        {
            ++sleeps;
            timers += timer;
            extended += us > 100;
            streak = timer ? (streak < 2 ? streak + 1 : 2) : 0;
        }

        template<class Now, class Call>
        auto delay(Now now, Call call) -> decltype(call())
        {
            const auto start = now();
            const auto result = call();
            delayUs += now() - start;
            ++delayCalls;
            return result;
        }

        template<class Now, class Call>
        auto ring(Now now, Call call, uint32_t timeoutUs = 0) -> decltype(call())
        {
            const auto prior = delayCalls;
            streak = 0;
            budgetUs = timeoutUs;
            const auto start = beganUs = now();
            const auto result = call();
            ringUs += now() - start;
            budgetUs = 0;
            ++ringCalls;
            if (!result && prior == delayCalls) ++firstReady;
            return result;
        }

        template<class Now, class Call>
        auto release(Now now, Call call) -> decltype(call())
        {
            const auto start = now();
            const auto result = call();
            releaseUs += now() - start;
            ++releaseCalls;
            return result;
        }

        template<class Now, class Call>
        auto measure(bool active, uint64_t &us, Now now, Call call) -> decltype(call())
        {
            if (!active) return call();
            const auto start = now();
            const auto result = call();
            us = now() - start;
            return result;
        }
    };
    // Only the issuer touches the marker. It lets a real capture count
    // competition during a released interval, never supplies its fence.
    uint32_t windowEpoch;
    void captured(uint32_t epoch)
    {
        if ((epoch & 1u) && epoch == windowEpoch)
            __atomic_fetch_add(&counts[WindowCaptures], 1u, __ATOMIC_RELAXED);
    }

    struct Window {
        uint32_t epoch = 0, sequence = 0;
        uint64_t start = 0;
        bool slept = false, timer = false;
        static constexpr unsigned LimitUs = 8000;
        unsigned left(uint64_t now, uint32_t current, uint32_t interrupts, bool stopped) const
        {
            if (!(epoch & 1u) || current != epoch || interrupts != sequence ||
                stopped || slept || now < start || now - start >= LimitUs) return 0;
            return LimitUs - unsigned(now - start);
        }
        bool charge(uint64_t now, uint32_t &budget) const
        {
            if (now < start || now - start >= budget) return false;
            budget -= uint32_t(now - start);
            return true;
        }
    };

    void closed(const Window &w, uint64_t now)
    {
        windowEpoch = 0;
        if (now < w.start || now - w.start > UINT32_MAX) return;
        __atomic_fetch_add(&counts[Windows], 1u, __ATOMIC_RELAXED);
        __atomic_fetch_add(&counts[WindowUs], uint32_t(now - w.start), __ATOMIC_RELAXED);
        if (w.slept) __atomic_fetch_add(&counts[WindowSleeps], 1u, __ATOMIC_RELAXED);
        if (w.timer) __atomic_fetch_add(&counts[WindowTimers], 1u, __ATOMIC_RELAXED);
    }

    static constexpr uint64_t BudgetNs = 8000000;
    uint64_t last;
    uint32_t counts[Fields];

    // One writer at a time, inside the submit issuer after success.
    void submitted(uintptr_t client, uint32_t fence)
    {
        if (client && fence)
            __atomic_store_n(&last, (uint64_t(fence) << 32) | uint32_t(client), __ATOMIC_RELEASE);
    }

    void record(Field offset, uint64_t elapsed)
    {
        __atomic_fetch_add(&counts[offset], 1u, __ATOMIC_RELAXED);
        __atomic_fetch_add(&counts[offset+1], uint32_t(elapsed), __ATOMIC_RELAXED);
        if (elapsed > 200) __atomic_fetch_add(&counts[offset+2], 1u, __ATOMIC_RELAXED);
    }

    // Single drain writer under the issuer. Phase and caller totals each
    // partition the same elapsed time, including failed operations.
    void drained(Operation op, const Drain &d, uint64_t us)
    {
        if (us > UINT32_MAX || d.app > us || d.runtime > us - d.app ||
            d.idle > us - d.app - d.runtime) return;
        // Keep valid parent samples even if the synchronous child probe
        // failed to attach or its nested durations are inconsistent.
        record(Drains, us);
        const bool valid = d.selected == d.entered && d.ringUs <= d.app &&
            d.releaseUs <= d.app - d.ringUs && d.delayUs <= d.ringUs &&
            (!d.delayCalls || d.ringCalls) && (!d.ringCalls || d.entered);
        const uint32_t detail[] = {d.ringCalls, uint32_t(d.ringUs), d.delayCalls, uint32_t(d.delayUs),
                                   d.firstReady, d.releaseCalls, uint32_t(d.releaseUs)};
        static_assert(sizeof(detail)/sizeof(detail[0]) == Selected - RingCalls);
        if (valid) {
            __atomic_fetch_add(&counts[IrqSleeps], d.sleeps, __ATOMIC_RELAXED);
            __atomic_fetch_add(&counts[Timers], d.timers, __ATOMIC_RELAXED);
            __atomic_fetch_add(&counts[Extended], d.extended, __ATOMIC_RELAXED);
            for (unsigned i = 0; i < Selected - RingCalls; ++i)
                __atomic_fetch_add(&counts[RingCalls+i], detail[i], __ATOMIC_RELAXED);
        } else {
            __atomic_fetch_add(&counts[Invalid], 1u, __ATOMIC_RELAXED);
            __atomic_fetch_add(&counts[InvalidAppUs], uint32_t(d.app), __ATOMIC_RELAXED);
        }
        __atomic_fetch_add(&counts[Selected], uint32_t(d.selected), __ATOMIC_RELAXED);
        __atomic_fetch_add(&counts[Entered], uint32_t(d.entered), __ATOMIC_RELAXED);
        const auto field = op == Operation::Submit ? SubmitCalls :
                           op == Operation::Map ? MapCalls : OtherCalls;
        __atomic_fetch_add(&counts[field], 1u, __ATOMIC_RELAXED);
        __atomic_fetch_add(&counts[field+1], uint32_t(us), __ATOMIC_RELAXED);
        __atomic_fetch_add(&counts[AppUs], uint32_t(d.app), __ATOMIC_RELAXED);
        __atomic_fetch_add(&counts[RuntimeUs], uint32_t(d.runtime), __ATOMIC_RELAXED);
        __atomic_fetch_add(&counts[IdleUs], uint32_t(d.idle), __ATOMIC_RELAXED);
        __atomic_fetch_add(&counts[OtherUs], uint32_t(us-d.app-d.runtime-d.idle), __ATOMIC_RELAXED);
    }

    template<class Epoch, class Now, class Wait>
    void beforeSubmit(uintptr_t client, Epoch epoch, Now now, Wait wait)
    {
        const uint32_t e = epoch();
        if (!(e & 1u) || !client) return;
        const uint64_t sample = __atomic_load_n(&last, __ATOMIC_ACQUIRE);
        const auto fence = uint32_t(sample >> 32);
        if (!fence || uint32_t(sample) == uint32_t(client)) return;
        const uint64_t began = now();
        wait(fence, BudgetNs);
        const uint64_t end = now();
        if (e == epoch() && end >= began) record(Hints, end - began);
    }

    void snapshot(uint32_t (&out)[Fields]) const
    {
        for (unsigned i = 0; i < Fields; ++i)
            out[i] = __atomic_load_n(&counts[i], __ATOMIC_RELAXED);
    }
};
extern ZornHandover26 zornHandover26;
