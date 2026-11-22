// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornLongPresentGap483.h"
#include <cassert>
#include <cstdio>

int main()
{
    using ZornScaledStageTrace408::GapPending;
    using ZornLongPresentGap483::Trace;
    static_assert(sizeof(Trace) == 56);
    Trace trace;
    trace.note({}, 2000000, 2200000);
    trace.note(GapPending{100, {0, 0, 0, 0}}, 105, 500000);
    trace.note(GapPending{100, {1500000, 0, 0, 0}}, 1000200, 2000200);
    assert(!trace.longest[0].previousDoneUs);

    trace.note(GapPending{100, {1900000, 40000, 0, 0}}, 1950100, 2000100);
    trace.note(GapPending{2000100, {0, 2900000, 0, 0}}, 4950100, 5000100);
    trace.note(GapPending{5000100, {900000, 900000, 0, 0}}, 6950100, 7000100);
    assert(trace.longest[0].previousDoneUs == 2000100);
    assert(trace.longest[0].partUs[ZornScaledStageTrace408::GpuProgressSleep] == 2900000);
    assert(trace.longest[1].previousDoneUs == 100);
    assert(trace.longest[1].partUs[ZornScaledStageTrace408::QueueSleep] == 1900000);
    std::puts("PASS chronological inputs, long-gap ranking, ties and measured parts");
}
