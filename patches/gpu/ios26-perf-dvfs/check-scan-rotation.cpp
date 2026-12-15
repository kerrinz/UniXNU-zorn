// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornBenchScan26.h"
#include <cassert>
#include <initializer_list>
int main()
{
    using B = ZornBenchScan26;
    B b{};
    for (unsigned g : {1, 2, 1, 1, 0, 1, 3, 4, 1, 5, 6, 7, 8, 9, 1})
        b.rotate(1, g, g == 3, g == 4);
    assert(b.totals[B::Outside] == 9 && b.totals[B::Immediate] == 1);
    assert(b.totals[B::Two] == 2 && b.totals[B::Three] == 1);
    assert(b.totals[B::FourToSix] == 1 && b.totals[B::NoGeneration] == 1);
    assert(b.totals[B::Wrapped] == 1 && b.totals[B::Prohibited] == 1);
    b.rotate(2, 1, true, true);
    b.rotate(3, 1, false, false);
    assert(b.totals[B::Outside] == 10 && b.totals[B::Immediate] == 1);
    const uint64_t start = UINT32_MAX - 50u;
    b.job(1, 10, start, 1, true, 2);
    b.observed(10, start + 60);
    b.job(1, 11, start + 90, 1, false, 1);
    b.observed(11, start + 120);
    b.job(1, 12, start + 130, 1, true, 1); // storage recycled
    b.observed(12, start + 250); // after next submit
    b.job(1, 13, start + 200, 2, false, 1);
    b.job(1, 14, start + 300, 2, false, 1); // no completion sample
    b.job(1, 16, start + 400, 2, false, 1); // skipped fence
    b.job(2, 17, start + 450, 2, false, 2); // outside gesture
    b.job(3, 18, start + 500, 2, false, 2);
    assert(b.totals[B::FirstJob] == 3 && b.totals[B::Batch] == 2);
    assert(b.totals[B::SameClient] == 2 && b.totals[B::OtherClient] == 2);
    assert(b.totals[B::SameSeen] == 1 && b.totals[B::SameGap] == 30);
    assert(b.totals[B::OtherSeen] == 1 && b.totals[B::OtherGap] == 10);
}
