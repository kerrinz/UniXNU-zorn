// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

#include <stdint.h>

namespace ScreenProbe {
constexpr unsigned Side = 960;
constexpr unsigned OriginX = 72;
constexpr unsigned CellWidth = 24;
constexpr unsigned CellCount = 34;
constexpr unsigned BandHeight = 70;
constexpr unsigned BandTop[] = {80, 445, 810};
constexpr unsigned WarmupCode = 0;
constexpr unsigned MaxFrame = 4094;
constexpr unsigned EndCode = 4095;

// CRC-4, polynomial x^4 + x + 1, MSB first, zero initial state.
constexpr uint16_t codeword(unsigned frame)
{
    unsigned remainder = frame << 4;
    for (int bit = 15; bit >= 4; --bit) {
        if (remainder & (1u << bit)) remainder ^= 0x13u << (bit - 4);
    }
    return uint16_t((frame << 4) | remainder);
}
}
