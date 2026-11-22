// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <cassert>
#include "ZornScreenProbeState448.inc"

int main()
{
    constexpr uint64_t opener = 21, application = 22, unrelated = 23;
    unsigned first = 0, second = 0, result = 0;
    assert(zorn26_screen_display_stage449() == 0);

    zorn26_screen_probe_exec_stage449(opener, ZornScreenSignatureChecking449);
    zorn26_screen_probe_exec448(1, opener, ZornScreenExecStarted448);
    zorn26_screen_probe_exec448(2, application, ZornScreenExecStarted448);
    zorn26_screen_probe_exec_stage449(unrelated, ZornScreenThreadReleased449);
    zorn26_screen_probe_exec_stage449(opener, ZornScreenPlanDelivered448);
    zorn26_screen_probe_exec_stage449(opener, ZornScreenSignatureChecking449);
    zorn26_screen_probe_exec_stage449(opener, ZornScreenSignaturePassed449);
    zorn26_screen_probe_exec_stage449(opener, ZornScreenThreadReleased449);
    zorn26_screen_probe_exec_stage449(application, ZornScreenSignatureChecking449);
    zorn26_screen_probe_exec_stage449(application, ZornScreenSignatureFailed449);
    planEvent448(opener, ZornScreenPlanWaiting448);

    zorn26_screen_probe_snapshot448(&first, &second, &result);
    assert(first == (ZornScreenExecStarted448 | ZornScreenPlanWaiting448 | ZornScreenSignatureChecking449 |
                     ZornScreenSignaturePassed449 | ZornScreenThreadReleased449));
    assert(second == (ZornScreenExecStarted448 | ZornScreenSignatureChecking449 |
                      ZornScreenSignatureFailed449));
    assert(!result);
    screenDisplayStage449(ZornScreenDisplayWaiting449);
    assert(zorn26_screen_display_stage449() == ZornScreenDisplayWaiting449);
    screenDisplayStage449(ZornScreenDisplayPlanPublished449);
    assert(zorn26_screen_display_stage449() == ZornScreenDisplayPlanPublished449);
    screenDisplayStage449(ZornScreenDisplayWindowAdmitted449);
    assert(zorn26_screen_display_stage449() == ZornScreenDisplayWindowAdmitted449);
}
