// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornGpuLoad26.h"
#include "ZornTouchBoost26.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>

constexpr uint32_t khz[] = {0,231000,310000,366000,422000,500000,578000,629000,680000,720000,770000,834000,903000};
constexpr uint32_t top = sizeof(khz) / sizeof(khz[0]) - 1;

static unsigned step(ZornGpuLoad26 &load, unsigned level, unsigned cap, unsigned dt, unsigned work,
                     bool wait = true, unsigned queue = 0)
{
    unsigned reason = 0;
    load.sample(dt, work);
    const auto want = load.choose(khz, level, cap, dt, work != 0, wait, false, false, wait, queue, reason, true);
    assert(!load.finishDownVote(level, want, 0));
    return want;
}

int main()
{
    static_assert(ZornTouchBoost26::HoldUs == 250000);
    assert(ZornTouchBoost26::recent(249999999));
    assert(!ZornTouchBoost26::recent(250000000));
    assert(!ZornTouchBoost26::recent(UINT64_MAX));
    using L = ZornGpuLoad26;
    assert(L::demandDepth(52, 51, 52, 0) == 0);
    assert(L::demandDepth(52, 51, 52, 1) == 1);
    assert(L::demandDepth(52, 49, 51, 0) == 1);
    assert(L::demandDepth(52, 49, 53, 0) == 3);
    assert(L::demandDepth(52, 49, 48, 0) == 3);
    assert(L::demandDepth(UINT32_MAX, UINT32_MAX - 3, UINT32_MAX, 0) == 0);
    ZornGpuLoad26 load2{};
    for (int i = 0; i < 4; ++i) load2.sample(16000, 3200);
    assert(load2.average == 200);
    assert(step(load2, 8, top, 2000, 400) == 8);
    ZornGpuLoad26 load{};
    for (int i = 0; i < 4; ++i) load.sample(16000, 6000);
    assert(load.average == 375);
    assert(step(load, 8, top, 2000, 2000) == 10);
    assert(load.average == 393);
    for (int i = 0; i < 4; ++i) step(load, 8, top, 2000, 2000);
    assert(step(load, 8, top, 2000, 2000) == top);
    assert(step(load, top, 3, 20000, 20000) == 3);
    assert(step(load, 1, 1, 20000, 20000) == 1);
    for (int i = 0; i < 32; ++i) load.sample(2000, 1250);
    assert(load.average == 625);
    assert(step(load, 8, top, 2000, 1250, true, 2) == top);
    unsigned level = top;
    for (int i = 0; i < 15; ++i) level = step(load, level, top, 20000, 0, false);
    assert(level == 1);
    for (unsigned cap = 1; cap <= top; ++cap)
        for (unsigned cur = 1; cur <= top; ++cur)
            for (unsigned work = 0; work <= 20000; work += 500) {
                auto result = step(load, cur, cap, 20000, work);
                assert(result >= 1 && result <= cap);
            }
    // Repeated small display submissions must not hold the 150 ms bus boost.
    ZornGpuLoad26 light{};
    unsigned reason = 0;
    level = top;
    for (int i = 0; i < 400; ++i) {
        const unsigned work = i % 5 == 0 ? 500u : 0u;
        light.sample(20000, work);
        level = light.choose(khz, level, top, 20000, work != 0, false, false, false, true, 0, reason, true);
        if (i >= 15) {
            assert(level == 1 && reason == 4);
            assert(!light.boostBus(level, true, false, work != 0, reason));
        }
    }
    // Model the 10 Hz display fence wake observed on r308. A single small
    // sample per update may accumulate idle time even before retirement.
    ZornGpuLoad26 queued{};
    level = top;
    for (unsigned i = 1; i <= 100; ++i) {
        const bool update = i % 5 == 0;
        queued.sample(20000, update ? 500 : 0);
        level = queued.choose(khz, level, top, 20000, update, false, false, false, true, update, reason, true);
    }
    uint32_t counts[ZornGpuLoad26::ResetCount]{};
    queued.takeResets(counts);
    assert(level == 1 && reason == 4 && !L::boostBus(level, true, false, true, reason));
    for (auto n : counts) assert(!n);
    // Another queued observation, regardless of the interval, restores demand.
    queued.sample(2000, 50);
    assert(queued.choose(khz, 1, top, 2000, true, false, false, false, true, 1, reason, true) >= 8);
    queued.takeResets(counts);
    assert(counts[0] == 1 && counts[4] == 1 && !counts[1] && !counts[2] && !counts[3]);
    for (unsigned test = 0; test < 8; ++test) {
        auto probe = light;
        unsigned dt = test == 6 ? 26000 : 2000;
        probe.sample(dt, test == 7 ? 600 : 50);
        const auto vote = probe.choose(khz, 1, top, dt, true, test == 0, test == 1, test == 2,
                                       test != 3, test == 4 ? 2 : 1, reason, test != 5);
        assert(vote > 1 && reason != 4 && !probe.idleUs);
    }
    queued.takeResets(counts);
    for (auto n : counts) assert(!n);
    // 10 Hz, last job acknowledged by the presenter but awaiting the next
    // NativeRing sweep. Contrast with the genuinely outstanding case above.
    L retired{};
    level = top;
    for (unsigned i = 1; i <= 100; ++i) {
        const bool update = i % 5 == 0;
        const unsigned tail = 42 + i / 5;
        const auto depth = L::demandDepth(tail, tail - 1, tail, 0);
        retired.sample(20000, update ? 500 : 0);
        level = retired.choose(khz, level, top, 20000, update, false, false, false, true, depth, reason, true);
        if (i >= 15) assert(level == 1 && !L::boostBus(level, true, false, update, reason));
    }
    assert(step(retired, 1, top, 2000, 0, true, L::demandDepth(43, 41, 42, 0)) >= 8);
    auto demand = light;
    assert(step(demand, 1, top, 2000, 10, true) >= 8);
    demand = light;
    assert(step(demand, 1, top, 2000, 0, true, 2) >= 10);
    demand = light;
    assert(step(demand, 1, top, 20000, 19500, false) == top);
    demand = light;
    assert(step(demand, 1, 3, 20000, 19500, false) == 3);
    assert(light.boostBus(8, true, false, true, 8));

    // Drop attempts rejected as busy keep earned time. Other failures,
    // renewed demand, idle and thermal caps must not replay a stale vote.
    for (bool display : {false, true}) {
        L pending{};
        auto tick = [&](L &g, unsigned work, unsigned cap = top, bool waiting = false) {
            g.sample(20000, work);
            return g.choose(khz, top, cap, 20000, true, true, false, false,
                            waiting, 0, reason, true);
        };
        const unsigned ticks = display ? 12 : 6;
        for (unsigned i = 1; i < ticks; ++i)
            assert(tick(pending, 6000, top, display) == top);
        assert(tick(pending, 6000, top, display) == top - 1);
        for (int i = 0; i < 3; ++i) {
            assert(pending.finishDownVote(top, top - 1, 1));
            assert(tick(pending, 6000, top, display) == top - 1);
        }
        auto demandAgain = pending;
        assert(tick(demandAgain, 20000, top, display) == top && !demandAgain.lowUs);
        auto thermal = pending;
        assert(tick(thermal, 6000, 3, display) == 3 && !thermal.lowUs);
        assert(!thermal.finishDownVote(top, 3, 1));
        for (int rc : {-3, -1, 0}) {
            auto settled = pending;
            assert(!settled.finishDownVote(top, top - 1, rc) && !settled.lowUs);
            assert(tick(settled, 6000, top, display) == top);
        }
        auto idle = pending;
        idle.idleUs = 290000;
        idle.sample(20000, 0);
        assert(idle.choose(khz, top, top, 20000, false, false, false, false,
                           false, 0, reason, true) == 1 && !idle.lowUs);
    }

    ZornGpuLoad26 pulse{};
    level = top;
    for (int i = 0; i < 100; ++i) {
        level = step(pulse, level, top, 2000, 2000);
        level = step(pulse, level, top, 14000, 4000);
    }
    assert(pulse.average == 375 && khz[level] == 770000);
    std::printf("37.5%% load, 2+14 ms ticks: %u kHz; saturation, caps and idle passed\n", khz[level]);

    ZornGpuLoad26 ctl{};
    ctl.sample(20000, 9000);
    const unsigned ctlVote = ctl.choose(khz, 1, top, 20000, true, false, false, false, true, 1, reason, true);
    assert(ctl.average == 450 && khz[ctlVote] == 834000);
}
