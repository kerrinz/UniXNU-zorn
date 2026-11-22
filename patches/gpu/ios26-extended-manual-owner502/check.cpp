// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornScanoutSeconds482.h"
#include "ZornSustainedScanout400.h"

#include <cassert>
#include <cstdio>

int main()
{
    namespace Duration = ZornSustainedScanout400;
    namespace Seconds = ZornScanoutSeconds482;
    constexpr uint32_t start = 135000000;
    constexpr uint32_t end = start + Duration::DurationUs;
    static_assert(Duration::DurationUs == 72000000 && Duration::OwnerExtensionMs == 72000);
    static_assert(Duration::WatchReserveUs == 7000000 && Duration::MaxAttempts == 1536);

    Duration::Summary summary{};
    assert(summary.canAttempt(end - 1, end));
    assert(!summary.canAttempt(end, end));
    summary.attempts = Duration::MaxAttempts;
    assert(!summary.canAttempt(start + 1, end));

    Seconds::Trace trace{};
    trace.note(start, end - 1, true);
    trace.note(start, end, false);
    assert(trace.bins[71].completed == 1 && trace.bins[71].changed == 1);
    assert(trace.bins[72].completed == 1 && trace.bins[72].changed == 0);
    Seconds::Bin last{};
    assert(trace.previousSecond(start, end, last));
    assert(last.completed == 1 && last.changed == 1);
    trace.note(start, end + Seconds::SecondUs, true);
    assert(trace.invalid);
    std::puts("PASS v502 bounded manual owner, attempt cap, readback reserve, final in-flight bin");
}
