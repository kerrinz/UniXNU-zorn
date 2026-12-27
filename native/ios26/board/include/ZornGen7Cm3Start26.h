/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include <stdint.h>
#include <stddef.h>
namespace ZornGen7Cm3Native26 {
enum class Assessment {Unavailable,IrqContextUnavailable,InitializationTimedOut,InitializationObserved};
struct Result {
    Assessment assessment=Assessment::Unavailable;
    bool aoSampled=false,releaseAttempted=false,initValueAvailable=false;
    uint64_t aoTicks=0;uint32_t lastInitValue=0;
};
// Private retained GMU view only;caller must acquire a genuine whole-operation
// grant before this native primitive. No map/address/authority is fabricated.
Result StartFresh(volatile uint8_t *actualGmuView,size_t actualBytes);
}
