// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <cassert>
#include "ZornTsensGuard442.h"

namespace Guard = ZornTsensGuard442;

int main()
{
    ZornTsens441::Sample unavailable{}, cool{{19, 650}, {8, 550}};
    ZornTsens441::Sample partialHot{{1, 800}, {}};
    Guard::Policy policy{};
    assert(!Guard::fresh(policy.coolUntil, 10));
    assert(policy.observe(unavailable, 10, 1010, false) == Guard::Stop::None);
    assert(!Guard::fresh(policy.coolUntil, 10));
    assert(policy.observe(cool, 100, 1100, false) == Guard::Stop::None);
    assert(Guard::fresh(policy.coolUntil, 100));
    assert(policy.observe(unavailable, 350, 1350, true) == Guard::Stop::None);
    assert(policy.coolUntil == 1100 && Guard::fresh(policy.coolUntil, 1099));
    assert(policy.observe(cool, 600, 1600, true) == Guard::Stop::None);
    assert(Guard::fresh(policy.coolUntil, 1599));
    assert(!Guard::fresh(policy.coolUntil, 1600));
    assert(policy.observe(unavailable, 1600, 2600, true) == Guard::Stop::SensorsUnavailable);
    assert(policy.coolUntil == 0);
    assert(policy.observe(cool, 1700, 2700, false) == Guard::Stop::None);
    assert(policy.observe(cool, 2701, 3701, true) == Guard::Stop::SensorsUnavailable);
    assert(policy.coolUntil == 0);
    assert(policy.observe(partialHot, 2900, 3900, false) == Guard::Stop::Hot);
    assert(policy.coolUntil == 0);
    assert(policy.observe(cool, 3000, 4000, false) == Guard::Stop::None);
    assert(policy.observe(partialHot, 3950, 4950, true) == Guard::Stop::Hot);
    assert(policy.coolUntil == 0);
}
