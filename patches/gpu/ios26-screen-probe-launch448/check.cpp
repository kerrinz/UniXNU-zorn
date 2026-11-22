// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <cassert>
#include <cstdio>
#include <cstring>
#include <sys/types.h>
#include "ZornScreenProbeState448.inc"

struct ZornJournalVector248 { user_addr_t address; user_size_t bytes; };
static unsigned copies;
static int copyin(user_addr_t from, char *to, size_t size)
{
    ++copies;
    if (!from) return 14;
    std::memcpy(to, reinterpret_cast<const void *>(from), size);
    return 0;
}
#include "ZornScreenProbeStderr448.inc"

int main()
{
    assert(zorn_screen_probe_role448(ZORN_SCREEN_OPENER_PATH448) == 1);
    assert(zorn_screen_probe_role448(ZORN_SCREEN_APP_PATH448) == 2);
    assert(!zorn_screen_probe_role448(ZORN_SCREEN_OPENER_PATH448 ".extra"));
    assert(!zorn_screen_probe_role448(nullptr));
    const char good[] = "K80 ScreenProbe opener foreground_request_refused status=10\n";
    const char bad[] = "K80 ScreenProbe opener foreground_request_refused status=11\n";
    assert(zorn_screen_probe_result448(good, sizeof(good) - 1) == 11);
    assert(!zorn_screen_probe_result448(bad, sizeof(bad) - 1));
    assert(!zorn_screen_probe_result448(good, sizeof(good) - 2));
    assert(!zorn_screen_probe_result448(good + 4, sizeof(good) - 5));

    constexpr uint64_t opener = 31, application = 32;
    unsigned first, second, result;
    zorn26_screen_probe_snapshot448(&first, &second, &result);
    assert(!first && !second && !result);
    zorn26_screen_probe_exec448(1, opener, ZornScreenExecStarted448);
    zorn26_screen_probe_exec448(1, 90, ZornScreenExecStarted448);
    zorn26_screen_probe_exec448(1, 90, ZornScreenExecFailed448);
    zorn26_screen_probe_exec448(1, opener, ZornScreenExecSucceeded448);
    assert(zorn26_screen_probe_is_opener448(opener) && !zorn26_screen_probe_is_opener448(90));
    planEvent448(opener, ZornScreenPlanWaiting448);
    planEvent448(opener, ZornScreenPlanDelivered448);
    zorn26_screen_probe_exec448(2, application, ZornScreenExecStarted448);
    zorn26_screen_probe_exec448(2, application, ZornScreenExecFailed448);
    planEvent448(77, ZornScreenPlanCopyFailed448);
    zorn26_screen_probe_stderr448(application, 1);
    zorn26_screen_probe_snapshot448(&first, &second, &result);
    assert(first == 27 && second == 5 && !result);

    constexpr size_t split = 20, length = sizeof(good) - 1;
    const ZornJournalVector248 vectors[] = {{reinterpret_cast<uintptr_t>(good), split},
                                          {reinterpret_cast<uintptr_t>(good) + split, length - split}};
    zorn_screen_probe_capture448(opener, vectors, 2, length, 1, 0);
    zorn_screen_probe_capture448(opener, vectors, 2, length, 0, 1);
    assert(!copies);
    zorn_screen_probe_capture448(opener, vectors, 2, length - 1, 0, 0);
    zorn26_screen_probe_snapshot448(&first, &second, &result);
    assert(copies == 1 && !result);
    const ZornJournalVector248 invalid[] = {{UINT64_MAX - 1, length}};
    zorn_screen_probe_capture448(opener, invalid, 1, length, 0, 0);
    assert(copies == 1);
    zorn_screen_probe_capture448(opener, vectors, 2, length, 0, 0);
    zorn26_screen_probe_stderr448(opener, 1);
    zorn26_screen_probe_snapshot448(&first, &second, &result);
    assert(copies == 3 && result == 11);
    std::puts("PASS exact exec paths, process identity, plan state, bounded writev, and terminal result");
}
