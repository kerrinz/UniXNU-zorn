// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornHandover26.h"
#include <cassert>
#include <mutex>
#include <thread>
#include <cstdio>

int main()
{
    using H = ZornHandover26;
    H::Window w{3, UINT32_MAX, 100};
    assert(w.left(100, 3, UINT32_MAX, false)==8000);
    assert(w.left(8099, 3, UINT32_MAX, false)==1);
    assert(!w.left(8100, 3, UINT32_MAX, false));
    assert(!w.left(99, 3, UINT32_MAX, false));
    assert(!w.left(101, 3, 0, false)); // interrupt raced probe, wrapped
    assert(!w.left(101, 4, UINT32_MAX, false));
    assert(!w.left(101, 3, UINT32_MAX, true));
    w.slept=true;
    assert(!w.left(101, 3, UINT32_MAX, false));
    uint32_t budget=3000000;
    assert(w.charge(8200,budget) && budget==2991900);
    assert(!w.charge(99,budget) && budget==2991900);
    assert(!w.charge(2992000,budget) && budget==2991900);
    // Model an arriving presenter. It takes the real issuer and reads
    // the authoritative tail, even when the window marker is absent.
    std::mutex issuer;
    H h{};
    unsigned tail=0, got=0;
    for (unsigned i=1;i<=512;++i) {
        std::unique_lock<std::mutex> owner(issuer);
        h.windowEpoch=3;
        tail=i;
        std::thread presenter([&]{
            std::lock_guard<std::mutex> capture(issuer);
            h.captured(i%2 ? 3 : 5);
            got=tail;
        });
        owner.unlock();
        presenter.join();
        owner.lock();
        assert(got==i);
        w.timer=i%4==0;
        h.closed(w,w.start+10);
        h.captured(3);
    }
    uint32_t out[H::Fields]{};
    h.snapshot(out);
    assert(!h.windowEpoch && out[H::Windows]==512 && out[H::WindowUs]==5120);
    assert(out[H::WindowCaptures]==256 && out[H::WindowSleeps]==512 && out[H::WindowTimers]==128);
    std::puts("PASS issuer handoff, lost-wake check, deadline, 512 competing captures");
}
