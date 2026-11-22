// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <cassert>
#include <cstdio>
#include "ZornScreenProbeState448.inc"

int main()
{
    const char *const reasons[] = {
        "registry_url_conflict", "registry_bundle_unverified",
        "registry_mount_unverified", "registry_rebuild_unavailable",
        "registry_rebuild_refused", "registry_lookup_after_rebuild_failed",
    };
    unsigned index = 0;
    for (const char *reason : reasons) {
        char line[96];
        const unsigned status = 12 + index++;
        int length = std::snprintf(line, sizeof(line), "K80 ScreenProbe opener %s status=%u\n",
                                   reason, status);
        assert(length > 0 && unsigned(length) < sizeof(line));
        assert(zorn_screen_probe_result448(line, unsigned(length)) == status + 1);
        assert(!zorn_screen_probe_result448(line, unsigned(length - 1)));
        ++line[length - 2];
        assert(!zorn_screen_probe_result448(line, unsigned(length)));
    }

    zorn26_screen_probe_exec448(1, 23, ZornScreenExecStarted448);
    planEvent448(23, ZornScreenPlanWaiting448);
    zorn26_screen_probe_stderr448(24, ZORN_SCREEN_RESULT_LIMIT454);
    zorn26_screen_probe_stderr448(23, ZORN_SCREEN_RESULT_LIMIT454 + 1);
    unsigned opener, app, result;
    zorn26_screen_probe_snapshot448(&opener, &app, &result);
    assert(opener == 9 && !app && !result);
    zorn26_screen_probe_stderr448(23, ZORN_SCREEN_RESULT_LIMIT454);
    zorn26_screen_probe_snapshot448(&opener, &app, &result);
    assert(result == ZORN_SCREEN_RESULT_LIMIT454);
    screenDisplayStage449(ZornScreenDisplayPlanPublished449);
    assert(zorn26_screen_display_stage449() == ZornScreenDisplayPlanPublished449);
}
