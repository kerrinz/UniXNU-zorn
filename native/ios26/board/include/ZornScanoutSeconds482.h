// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

#include <stdint.h>

namespace ZornScanoutSeconds482 {

constexpr uint32_t SecondUs = 1000000;
constexpr unsigned Seconds = 121; // Diagnostic window, bounded ordinary tail and a final in-flight transfer.

struct Bin {
    uint8_t completed;
    uint8_t changed;
};

struct Trace {
    static_assert(sizeof(Bin) == 2);
    Bin bins[Seconds]{};
    bool invalid = false;

    // A value of false means the first full second has not elapsed.
    bool previousSecond(uint32_t startUs, uint64_t nowUs, Bin &out) const
    {
        if (invalid || nowUs < startUs) return false;
        const uint64_t second = (nowUs - startUs) / SecondUs;
        if (!second || second > Seconds) return false;
        out = bins[second - 1];
        return true;
    }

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
