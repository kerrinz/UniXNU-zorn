// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

#include "ZornScaledStageTrace408.h"

namespace ZornLongPresentGap483 {

constexpr uint32_t MinimumGapUs = 1000000;
constexpr unsigned Capacity = 2;

struct Gap {
    uint32_t previousDoneUs = 0, drawUs = 0, nextDoneUs = 0;
    uint32_t partUs[ZornScaledStageTrace408::GapParts]{};

    uint32_t duration() const { return nextDoneUs - previousDoneUs; }
};

static_assert(sizeof(Gap) == 7 * sizeof(uint32_t));

struct Trace {
    Gap longest[Capacity]{};

    void note(const ZornScaledStageTrace408::GapPending &pending, uint64_t draw, uint64_t done)
    {
        const uint64_t previous = pending.previousDoneUs;
        if (!previous || previous > draw || draw >= done || done >= 300000000 ||
            done - previous < MinimumGapUs) return;
        uint64_t accounted = 0;
        for (const auto part : pending.partUs) accounted += part;
        if (accounted > draw - previous) return;
        Gap current{uint32_t(previous), uint32_t(draw), uint32_t(done), {}};
        for (unsigned i = 0; i < ZornScaledStageTrace408::GapParts; ++i)
            current.partUs[i] = uint32_t(pending.partUs[i]);

        // Descending duration, with earlier events winning exact ties.
        for (auto &record : longest) {
            if (current.duration() <= record.duration()) continue;
            const auto displaced = record;
            record = current;
            current = displaced;
        }
    }
};

} // namespace ZornLongPresentGap483
