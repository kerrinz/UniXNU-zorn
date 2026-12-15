// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornBenchScan26.h"
#include <cassert>
#include <thread>

int main()
{
    using B = ZornBenchScan26;
    B b{};
    const uint64_t t = UINT32_MAX - 20u;
    b.job(1, 8, t, 40, true, 1, 10);
    b.waitOk(7, 40, t + 27, 10); // wrong fence
    b.waitOk(8, 41, t + 28, 10); // wrong client
    b.observed(8, t + 25);
    b.waitOk(8, 40, t + 30, 12);
    b.waitOk(8, 40, t + 40, 10); // duplicate poll
    b.job(1, 9, t + 60, 40, false, 1, 12);
    assert(b.totals[B::NoCapture] == 1 && !b.totals[B::NoCaptureThread]);
    assert(b.totals[B::NoCaptureWait] == 1 && b.totals[B::NoCaptureWorker] == 1);
    assert(b.totals[B::NoCaptureToWait] == 5 && b.totals[B::NoCaptureAfterWait] == 30);
    assert(b.totals[B::NoCaptureGap] == 35);
    b.captured(9);
    b.observed(9, t + 65);
    b.waitOk(9, 40, t + 80, 13);
    b.job(1, 10, t + 95, 40, false, 1, 12);
    assert(b.totals[B::Captured] == 1 && b.totals[B::CapturedThread] == 1);
    assert(b.totals[B::CapturedWait] == 1 && !b.totals[B::CapturedWorker]);
    assert(b.totals[B::CapturedToWait] == 15 && b.totals[B::CapturedAfterWait] == 15);
    assert(b.totals[B::CapturedGap] == 30);
    b.observed(10, t + 110);
    b.waitOk(10, 40, t + 108, 12); // CP not yet observed
    b.job(1, 11, t + 120, 40, false, 1, 12);
    b.observed(11, t + 121);
    b.waitOk(11, 40, t + 125, 12);
    b.job(1, 12, t + 123, 40, false, 1, 12); // after pair
    b.observed(12, t + 124);
    b.waitOk(12, 40, t + 125, 12);
    b.job(1, 13, t + 130, 40, true, 1, 12); // new attach
    b.observed(13, t + 132);
    b.waitOk(13, 40, t + 135, 12);
    b.job(3, 14, t + 150, 40, false, 1, 12); // new gesture
    assert(b.totals[B::NoCapture] == 3 && b.totals[B::NoCaptureWait] == 1);
    assert(b.totals[B::NoCaptureGap] + b.totals[B::CapturedGap] == b.totals[B::SameGap]);

    B raced{};
    std::thread late([&] {
        for (unsigned i = 1; i <= 30000; ++i) raced.captured(i);
    });
    for (unsigned i = 1; i <= 30000; ++i) {
        raced.job(1, i, t + 10 * i, 42, false, 1, 1);
        raced.observed(i, t + 10 * i + 1);
        raced.captured(i);
    }
    late.join();
    raced.captured(30000 - 64);
    assert(raced.captures[30000 % 64] == 30000);
    assert(raced.totals[B::SameSeen] == 29999 && raced.totals[B::SameGap] == 29999 * 9);
    assert(raced.totals[B::Captured] + raced.totals[B::NoCapture] == 29999);
    assert(raced.totals[B::CapturedGap] + raced.totals[B::NoCaptureGap] == 29999 * 9);
}
