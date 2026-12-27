// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornScreenProbeLaunch448.h"

namespace {
struct ZornLaunchSlot448 {
    uint64_t unique;
    unsigned bits;
};
ZornLaunchSlot448 zornLaunchSlots448[2];
unsigned zornLaunchResult448;
unsigned zornErrorState468;
ZornScreenError468 zornError468;
unsigned zornScreenDisplayStage449;

void screenDisplayStage449(unsigned stage)
{
    // This window is owned by the single board measurement worker.
    __atomic_store_n(&zornScreenDisplayStage449, stage, __ATOMIC_RELEASE);
}

bool watched448(const ZornLaunchSlot448 &slot, uint64_t unique)
{
    return unique && __atomic_load_n(&slot.unique, __ATOMIC_ACQUIRE) == unique;
}

void planEvent448(uint64_t unique, unsigned event)
{
    for (auto &slot : zornLaunchSlots448) {
        if (watched448(slot, unique))
            __atomic_fetch_or(&slot.bits, event, __ATOMIC_RELEASE);
    }
}
}

extern "C" void zorn26_screen_probe_exec448(unsigned role, uint64_t unique, unsigned event)
{
    if ((role != 1 && role != 2) || !unique) return;
    auto &slot = zornLaunchSlots448[role - 1];
    if (event == ZornScreenExecStarted448) {
        uint64_t empty = 0;
        if (!__atomic_compare_exchange_n(&slot.unique, &empty, unique, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
            return;
    } else if (event != ZornScreenExecSucceeded448 && event != ZornScreenExecFailed448) {
        return;
    }
    if (watched448(slot, unique))
        __atomic_fetch_or(&slot.bits, event, __ATOMIC_RELEASE);
}

extern "C" void zorn26_screen_probe_exec_stage449(uint64_t unique, unsigned event)
{
    if (event != ZornScreenSignatureChecking449 && event != ZornScreenSignaturePassed449 &&
        event != ZornScreenSignatureFailed449 && event != ZornScreenThreadReleased449) return;
    for (auto &slot : zornLaunchSlots448) {
        if (watched448(slot, unique))
            __atomic_fetch_or(&slot.bits, event, __ATOMIC_RELEASE);
    }
}

extern "C" unsigned zorn26_screen_display_stage449()
{
    return __atomic_load_n(&zornScreenDisplayStage449, __ATOMIC_ACQUIRE);
}

extern "C" bool zorn26_screen_probe_is_opener448(uint64_t unique)
{
    return watched448(zornLaunchSlots448[0], unique);
}

extern "C" void zorn26_screen_probe_stderr448(uint64_t unique, unsigned result)
{
    if (!result || result > ZORN_SCREEN_RESULT_LIMIT454 || !zorn26_screen_probe_is_opener448(unique)) return;
    unsigned empty = 0;
    __atomic_compare_exchange_n(&zornLaunchResult448, &empty, result, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}

extern "C" void zorn26_screen_probe_set_error468(uint64_t unique, const ZornScreenError468 *error)
{
    if (!error || !zorn26_screen_probe_is_opener448(unique)) return;
    unsigned empty = 0;
    if (__atomic_compare_exchange_n(&zornErrorState468, &empty, 1, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        zornError468 = *error;
        __atomic_store_n(&zornErrorState468, 2, __ATOMIC_RELEASE);
    }
}

extern "C" bool zorn26_screen_probe_error_snapshot468(ZornScreenError468 *error)
{
    if (__atomic_load_n(&zornErrorState468, __ATOMIC_ACQUIRE) != 2) return false;
    *error = zornError468;
    return true;
}

extern "C" void zorn26_screen_probe_snapshot448(unsigned *opener, unsigned *application, unsigned *result)
{
    *result = __atomic_load_n(&zornLaunchResult448, __ATOMIC_ACQUIRE);
    *opener = __atomic_load_n(&zornLaunchSlots448[0].bits, __ATOMIC_ACQUIRE);
    *application = __atomic_load_n(&zornLaunchSlots448[1].bits, __ATOMIC_ACQUIRE);
}
