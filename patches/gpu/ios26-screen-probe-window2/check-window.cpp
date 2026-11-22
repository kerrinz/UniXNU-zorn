// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ScreenProbeWindow.h"
#include <cassert>
#include <cstdio>

using ScreenProbe::Phase;
using ScreenProbe::Window;

int main()
{
    Window window;
    assert(window.phase(0, false) == Phase::Warmup);
    assert(window.phase(1.999, false) == Phase::Warmup);
    assert(!window.mayCommit(Phase::Warmup, 2));
    assert(window.phase(2, false) == Phase::Measure);
    assert(window.mayCommit(Phase::Measure, 11.999));
    assert(!window.mayCommit(Phase::Measure, 12));
    assert(!window.mayCommit(Phase::Measure, 13));

    // Consecutive full in-flight queues leave the marker eligible.
    assert(window.phase(12, false) == Phase::SubmitEnd);
    assert(window.phase(12.016, false) == Phase::SubmitEnd);
    assert(window.phase(12.032, false) == Phase::SubmitEnd);
    assert(window.mayCommit(Phase::SubmitEnd, 12.041));
    assert(window.phase(12.041, true) == Phase::SubmitEnd);
    window.markEndCommitted();
    assert(window.endCommitted());
    assert(!window.mayCommit(Phase::SubmitEnd, 12.042));
    assert(window.phase(12.100, false) == Phase::AwaitEnd);
    assert(window.phase(12.300, true) == Phase::PresentEnd);
    assert(window.phase(14, true) == Phase::PresentEnd); // Receipt already met the deadline.
    assert(window.phase(14, false) == Phase::Expire);

    Window unavailable;
    assert(!unavailable.mayCommit(Phase::SubmitEnd, 11.999));
    assert(unavailable.phase(13, false) == Phase::SubmitEnd);
    assert(unavailable.phase(13.001, false) == Phase::AwaitEnd);
    assert(unavailable.mayCommit(Phase::SubmitEnd, 13.999)); // Already admitted.
    assert(!unavailable.mayCommit(Phase::SubmitEnd, 14));
    assert(unavailable.phase(14, false) == Phase::Expire);
    assert(!unavailable.endCommitted());

    assert(!Window::markerPresentedInTime(11.999, 5));
    assert(!Window::markerPresentedInTime(12.01, 0));
    assert(Window::markerPresentedInTime(12.01, 5));
    assert(!Window::markerPresentedInTime(14, 5));
    std::puts("PASS fixed measurement, saturated queue, one end submission, and bounded callback");
}
