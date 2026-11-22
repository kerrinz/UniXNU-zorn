// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornSustainedScanout400.h"
#include <cassert>
#include <cstdio>

int main()
{
    namespace L = ZornSustainedScanout400;
    L::ManualLinkTiming stages{};
    stages.note(100, 140, 3, 31, 36);
    stages.note(200, 250, 1, 42, 41);
    assert(stages.count == 2 && !stages.invalid);
    assert(stages.latchUs == 2 && stages.ctlUs == 71 && stages.dsiUs == 75 && stages.afterDsiUs == 15);
    stages.note(250, 290, 1, 0, 1);
    assert(stages.invalid && stages.count == 2);
    stages.note(300, 301, 1, 1, 1);
    assert(stages.count == 2);
    L::ManualLinkTiming late{};
    late.note(10, 20, 1, 1, 12);
    assert(late.invalid && !late.count);
    L::ManualLinkTiming cap{};
    for (unsigned i = 0; i < L::MaxAttempts; ++i) cap.note(1, 50001, 1, 50001, 50001);
    assert(!cap.invalid && cap.count == L::MaxAttempts && cap.dsiUs == 50000u * L::MaxAttempts);
    cap.note(1, 2, 1, 1, 1);
    assert(cap.invalid && cap.count == L::MaxAttempts);
    std::puts("PASS manual link timing, one-based events, missing observations and attempt cap");
}
