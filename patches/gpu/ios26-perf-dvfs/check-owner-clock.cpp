// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <cassert>
#include <initializer_list>
#include <stdint.h>
struct NativeAdrenoRingClock {
    void *cookie;
    uint64_t (*now_us)(void *);
    int (*idle)(void *);
};
#ifndef ZORN_OWNER_CLOCK_PEER
#define ZORN_OWNER_CLOCK_IMPLEMENTATION
#endif
#include "ZornOwnerClock26.h"
#ifdef ZORN_OWNER_CLOCK_PEER
ZornHandover26::Drain *peerLookup(const NativeAdrenoRingClock *c)
{
    return ZornOwnerClock26::get(c);
}
#else
#ifdef ZORN_OWNER_CLOCK_DUAL
extern ZornHandover26::Drain *peerLookup(const NativeAdrenoRingClock *);
#endif

int main()
{
    struct State { uint64_t us; int status, calls; } state{100, 0, 0};
    auto now = [](void *p) { return static_cast<State *>(p)->us; };
    auto idle = [](void *p) {
        auto &s = *static_cast<State *>(p);
        ++s.calls;
        s.us += 105;
        return s.status;
    };
    NativeAdrenoRingClock clock{&state, now, idle};
    ZornHandover26::Drain d{};
    ZornOwnerClock26 adapted{&clock, &d};
    NativeAdrenoRingClock trace{&adapted, ZornOwnerClock26::now, ZornOwnerClock26::idle};
    assert(!ZornOwnerClock26::get(nullptr) && !ZornOwnerClock26::get(&clock));
    assert(ZornOwnerClock26::get(&trace) == &d);
#ifdef ZORN_OWNER_CLOCK_DUAL
    assert(peerLookup(&trace) == &d && !peerLookup(&clock));
#endif
    auto wrong = trace;
    wrong.idle = idle;
    assert(!ZornOwnerClock26::get(&wrong));
    wrong = trace;
    wrong.now_us = now;
    assert(!ZornOwnerClock26::get(&wrong));
    d.selected = d.entered = true;
    auto stamp = [&] { return trace.now_us(trace.cookie); };
    assert(stamp() == 100);
    assert(!d.ring(stamp, [&] { state.us += 2; return 0; }));
    assert(d.firstReady == 1 && !state.calls);
    assert(!d.ring(stamp, [&] { return trace.idle(trace.cookie); }));
    assert(!d.release(stamp, [&] { state.us += 30; return 0; }));
    state.status = 1;
    assert(d.ring(stamp, [&] { return trace.idle(trace.cookie); }) == 1);
    assert(d.ring(stamp, [] { return 2; }) == 2);
    assert(d.firstReady == 1 && d.ringCalls == 4 && d.delayCalls == 2 && state.calls == 2);
    assert(d.ringUs == 212 && d.delayUs == 210 && d.releaseCalls == 1 && d.releaseUs == 30);
    ZornHandover26 h{};
    d.app = 260;
    h.drained(ZornHandover26::Operation::Submit, d, 270);
    uint32_t out[ZornHandover26::Fields]{};
    h.snapshot(out);
    assert(out[ZornHandover26::RingCalls] == 4 && out[ZornHandover26::DelayUs] == 210);
    assert(out[ZornHandover26::FirstReady] == 1 && out[ZornHandover26::ReleaseUs] == 30);
    using H = ZornHandover26;
    assert(out[H::Selected] == 1 && out[H::Entered] == 1 && !out[H::Invalid]);
    d.entered = false;
    h.drained(H::Operation::Map, d, 270);
    d.entered = true;
    d.delayUs = d.ringUs + 1;
    h.drained(H::Operation::Other, d, 270);
    d.delayUs = 0;
    d.releaseUs = d.app;
    h.drained(H::Operation::Submit, d, 270);
    h.snapshot(out);
    assert(out[H::Drains] == 4 && out[H::DrainUs] == 1080 && out[H::AppUs] == 1040);
    assert(out[H::RingCalls] == 4 && out[H::DelayUs] == 210);
    assert(out[H::Selected] == 4 && out[H::Entered] == 3);
    assert(out[H::Invalid] == 3 && out[H::InvalidAppUs] == 780);

    H::Drain paced{};
    paced.selected = paced.entered = true;
    adapted.profile = &paced;
    adapted.adaptiveIdle = [](void *ptr, H::Drain &job) -> int {
        auto &s = *static_cast<State *>(ptr);
        const unsigned us = job.step(s.us);
        if (!us) return 1;
        s.us += us;
        job.woke(us, s.status != 0);
        return 0;
    };
    assert(!paced.step(state.us));
    state.status = 1;
    auto loop = [&] {
        assert(!paced.step(state.us - 1));
        for (unsigned expected : {100u, 100u, 400u, 400u}) {
            assert(paced.step(state.us) == expected);
            assert(!trace.idle(trace.cookie));
        }
        state.status = 0;
        assert(paced.step(state.us) == 400);
        assert(!trace.idle(trace.cookie)); // IRQ resets the timer streak.
        assert(paced.step(state.us) == 100);
        assert(!trace.idle(trace.cookie));
        assert(paced.step(state.us) == 37);
        assert(!trace.idle(trace.cookie));
        assert(!paced.step(state.us));
        return 0;
    };
    assert(!paced.ring(stamp, loop, 1537));
    assert(paced.ringUs == 1537 && paced.delayUs == 1537 && paced.sleeps == 7);
    assert(paced.timers == 4 && paced.extended == 3 && !paced.firstReady);
    paced.streak = 2;
    assert(!paced.ring(stamp, [&] { assert(paced.step(state.us) == 100); return 0; }, 500));
    assert(!paced.step(state.us) && paced.firstReady == 1);
    paced.app = 1600;
    H summary{};
    summary.drained(H::Operation::Submit, paced, 1630);
    summary.snapshot(out);
    assert(out[H::IrqSleeps] == 7 && out[H::Timers] == 4 && out[H::Extended] == 3);
}
#endif
