// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornFenceWindow26.h"
#include <cassert>

int main()
{
    using W = ZornFenceWindow26;
    W w{};
    unsigned n[W::Fields]{};
    auto observe = [&](unsigned f, uint64_t us, bool retry, bool copied) {
        w.observe(f, us, retry, copied, [&](W::Bin b) { ++n[b]; });
    };
    auto train = [&](unsigned f, uint64_t start) {
        assert(w.interval(f, start) == 2000);
        w.waited(W::Timeout);
        observe(f, start + 2000, true, false);
        assert(w.interval(f, start + 2000) == 2000);
        w.waited(W::Returned);
        observe(f, start + 3400, false, true);
    };
    train(1, 1000);
    assert(n[W::ShortRetry] == 1 && n[W::Woken] == 1 && w.trained);
    W fresh = w;
    assert(w.interval(2, 9000) == 4000);
    w.waited(W::Returned);
    observe(2, 12100, false, true);
    assert(w.trained && n[W::Extended] == 1);
    assert(w.interval(3, 18000) == 4000);
    w.waited(W::Timeout);
    observe(3, 22000, false, true);
    assert(!w.trained && n[W::LongCopy] == 1);
    train(4, 26000);
    assert(w.interval(5, 33000) == 4000);
    w.waited(W::Timeout);
    observe(5, 37000, true, false);
    assert(w.interval(5, 37000) == 2000 && n[W::LongRetry] == 1);
    w.waited(W::Timeout);
    observe(5, 39000, false, false);
    assert(!w.trained && n[W::OtherTimeout] == 1);
    assert(w.interval(6, 41000) == 2000);
    w.waited(W::Timeout);
    observe(6, 43000, false, true);
    assert(!w.trained && n[W::ShortCopy] == 1);
    w = fresh; assert(w.interval(0, 9000) == 2000);
    w = fresh; assert(w.interval(1, 9000) == 2000);
    w = fresh; assert(w.interval(2, 54400) == 2000);
    w = fresh; assert(w.interval(2, 4300) == 2000);
    w = fresh; observe(2, 8000, false, true); assert(!w.trained);
    w.waited(W::NoBlock);
    observe(3, 9000, false, true);
    assert(n[W::Immediate] == 1 && !w.trained);
}
