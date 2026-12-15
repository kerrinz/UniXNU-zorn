// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornBenchScan26.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <random>
#include <thread>
#include <vector>

int main()
{
    using T = ZornSubmitPath26;
    using B = ZornBenchScan26;
    B b{};
    auto &t = b.paths;
    const uint64_t base = UINT32_MAX - 20;
    b.job(1, 10, base, 71, true, 1, 15);
    b.observed(10, base + 10);
    b.captured(10);
    b.waitOk(10, 71, base + 12, 13);
    b.stored(10, base + 18);
    b.stored(10, base + 23);
    {
        T::Scope submit(t, 15, base + 25);
        auto *path = t.find(15);
        assert(path && submit.owned && !t.find(79));
        path->request = base + 26;
        path->locked = base + 29;
        path->dispatch = base + 34;
        b.job(1, 11, base + 40, 71, false, 1, 15);
    }
    assert(!t.find(15));
    const uint32_t expected[] = {1, 0, 13, 1, 3, 5, 6, 0, 10, 1, 7};
    assert(std::equal(expected, expected + T::Width, b.totals + B::CapturedPath));
    b.observed(11, base + 46);
    b.waitOk(11, 71, base + 49, 15);
    {
        T::Scope submit(t, 15, base + 45);
        auto *p = t.find(15);
        p->request = base + 47;
        p->locked = base + 50;
        p->dispatch = base + 55;
        b.job(1, 12, base + 60, 71, false, 1, 15);
    }
    const uint32_t early[] = {1, 1, 0, 0, 1, 5, 5, 0, 6, 0, 0};
    assert(std::equal(early, early + T::Width, b.totals + B::UncapturedPath));
    b.observed(12, base + 65);
    b.job(1, 13, base + 80, 72, true, 1, 13);
    assert(b.totals[B::OtherPath + T::Unknown] == 15 && b.totals[B::OtherPath + T::ToCP] == 5);
    {
        T::Scope outer(t, 23, 100);
        T::Scope collision(t, 23 + 64, 101);
        assert(!collision.owned && t.find(23)->entry == 100);
        T::Scope nested(t, 23, 102);
        assert(!nested.owned && !t.find(23)->entry);
    }
    std::vector<std::thread> workers;
    for (unsigned n = 1; n <= 8; ++n) {
        workers.emplace_back([&, n] {
            const uint64_t tid = n * 64 + 3;
            for (unsigned i = 1; i <= 10000; ++i) {
                T::Scope sample(t, tid, i);
                auto *p = t.find(tid);
                if (sample.owned) {
                    assert(p && p->entry == i);
                    p->request = i + 1;
                    assert(t.find(tid)->request == i + 1);
                } else assert(!p);
            }
        });
    }
    for (auto &w : workers) w.join();
    B c{};
    c.notified(false, 100, 200);
    c.notified(true, 100, 8433);
    c.notified(true, 101, 8435);
    c.notified(true, 500, 501);
    assert(c.lastNotify == 8435 && c.totals[B::Sent] == 3 && c.totals[B::SendFailed] == 1);
    assert(c.totals[B::LateUs] == 16668 && c.totals[B::LatePeriod] == 1);
    std::thread first([&] { for (unsigned i = 1; i <= 10000; ++i) c.notified(true, i, i); });
    std::thread second([&] { for (unsigned i = 1; i <= 13000; ++i) c.notified(true, i, i); });
    first.join();
    second.join();
    assert(c.lastNotify == 13000 && c.totals[B::Sent] == 23003);
    c.lastJob = 91;
    std::mt19937 random(340);
    for (unsigned trial = 0; trial < 50000; ++trial) {
        uint64_t time[6];
        for (auto &v : time) v = base + random() % 2000000u;
        std::sort(time, time + 5);
        auto end = time[4], anchor = std::min(end, time[5]);
        T::Stamp v{time[0], time[1], time[2], time[3]};
        uint32_t totals[T::Width]{};
        const uint64_t store = base + random() % 2000000u;
        T::split(&v, anchor, end, 0, 91, (91ULL << 32) | uint32_t(store),
            [&](unsigned k, uint32_t us) { totals[k] += us; });
        assert(totals[T::Matched] == 1 && !totals[T::Unknown]);
        assert(totals[T::Early] == unsigned(time[0] < anchor));
        assert(totals[T::BeforeEntry] == time[0] - std::min(time[0], anchor));
        for (int i = 0; i < 4; ++i)
            assert(totals[T::Prelock+i] == time[i+1] - std::min(time[i+1], std::max(time[i], anchor)));
        assert(totals[T::StoredBeforeEntry] == unsigned(store <= time[0]));
        assert(totals[T::AfterStore] == time[0] - std::min(time[0], std::max(store, anchor)));
        auto out = c.totals;
        std::fill(out + B::NotifyBetween, out + B::Fields, 0);
        v.notify = base + random() % 2000000u;
        const uint64_t marker = (91ULL << 32) | uint32_t(store);
        c.clocks(B::CapturedPath, v, anchor, end, marker);
        assert(out[B::NotifyBetween] + out[B::NoNotify] == totals[T::StoredBeforeEntry]);
        assert(out[B::BeforeNotify] + out[B::AfterNotify] + out[B::NoNotifyUs] == totals[T::AfterStore]);
        assert(out[B::NotifyBetween] == unsigned(v.notify > std::max(store, anchor) && v.notify <= v.entry));
        if (out[B::NotifyBetween]) assert(out[B::AfterNotify] == v.entry - v.notify);
        uint64_t cut[4];
        for (auto &x : cut) x = v.locked + random() % (1 + v.dispatch - v.locked);
        std::sort(cut, cut + 4);
        v.gateRequest = cut[0]; v.gateHeld = cut[1]; v.selecting = cut[2]; v.restored = cut[3];
        c.clocks(B::OtherPath, v, anchor, end, marker);
        assert(out[B::GateSamples] == 1);
        assert(out[B::SetupUs] + out[B::GateUs] + out[B::CheckUs] +
               out[B::RestoreUs] + out[B::SelectUs] == totals[T::Context]);
        assert(out[B::GateUs] == cut[1] - std::min(cut[1], std::max(anchor, cut[0])));
        v.restored = end + 1;
        c.clocks(B::OtherPath, v, anchor, end, marker);
        assert(out[B::GateSamples] == 1);
        v.dispatch = end + 1;
        T::split(&v, anchor, end, 0, 0, 0, [&](unsigned k, uint32_t us) { totals[k] += us; });
        assert(totals[T::Unknown] == end - anchor);
    }
    std::puts("PASS exact CP, fast wait, copy store, 80000 colliding scopes and 50000 clipped timelines");
}
