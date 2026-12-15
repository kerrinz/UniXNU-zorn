// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornAppWait26.h"
#include <cassert>
#include <initializer_list>
int main()
{
    using W = ZornAppWait26;
    uint32_t totals[W::Fields * W::Groups]{};
    unsigned count[2][2]{};
    for (unsigned f = 1; f <= 4096; ++f) ++count[f & 1][W::group(f)];
    for (auto &row : count) for (unsigned n : row) assert(n > 900 && n < 1150);
    for (bool adaptive : {false, true}) {
        W w{adaptive};
        w.publish(totals, 9999);
        assert(w.step(UINT64_MAX) == W::ShortNs);
        w.woke(w.step(900000), true);
        w.read(false);
        assert(w.step(900000) == W::ShortNs);
        w.woke(W::ShortNs, true);
        w.read(false);
        assert(w.step(UINT64_MAX) == (adaptive ? W::LongNs : W::ShortNs));
        for (unsigned n : {0u, 1u, 199999u, 200000u, 200001u, 799999u, 800000u, 800001u})
            assert(w.step(n) <= n && w.step(n) <= W::LongNs);
        w.woke(w.step(500000), false);
        w.read(false);
        assert(w.step(900000) == W::ShortNs && !w.ready);
        w.woke(123, true);
        w.read(true);
        w.publish(totals, 1234567);
        const auto *p = totals + unsigned(adaptive) * W::Fields;
        assert(p[W::Calls] == 1 && p[W::Blocks] == 4 && p[W::Timers] == 3);
        assert(p[W::Extended] == unsigned(adaptive) && p[W::TimerReady] == 1);
        assert(p[W::WallUs] == 1234);
    }
}
