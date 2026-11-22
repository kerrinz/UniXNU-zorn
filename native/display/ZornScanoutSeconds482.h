// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

#include <stdint.h>

namespace ZornScanoutSeconds482 {

constexpr uint32_t SecondUs = 1000000;
constexpr unsigned Seconds = 37; // 36-second window and a final in-flight transfer.

struct Bin {
    uint8_t completed;
    uint8_t changed;
};

struct Trace {
    static_assert(sizeof(Bin) == 2);
    Bin bins[Seconds]{};
    bool invalid = false;

    void note(uint32_t startUs, uint64_t doneUs, bool changed)
    {
        if (doneUs < startUs || doneUs - startUs >= uint64_t(Seconds) * SecondUs) {
            invalid = true;
            return;
        }
        auto &bin = bins[(doneUs - startUs) / SecondUs];
        if (bin.completed == UINT8_MAX) {
            invalid = true;
            return;
        }
        ++bin.completed;
        bin.changed += changed;
    }
};

} // namespace ZornScanoutSeconds482
