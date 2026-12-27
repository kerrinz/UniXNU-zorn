// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "ZornUfsCore26.h"

namespace ZornUfsCore26 {
// Synchronous borrowed callback. The actual retained trace owner must keep
// its code/context alive. No default sink or old framebuffer/log side effect.
using Trace = void (*)(OSObject &actualTraceOwner, const char *stage);
struct PreparationObservation {
    bool rawReturned = false;
    IOReturn lastRaw = kIOReturnNotReady; // meaningful only when rawReturned
    void record(IOReturn actualResult) {
        lastRaw = actualResult;
        rawReturned = true;
    }
};
bool hostBringUp(const char **actualReason, OSObject &actualTraceOwner,
                 Trace actualTrace, PreparationObservation &observation);
}
