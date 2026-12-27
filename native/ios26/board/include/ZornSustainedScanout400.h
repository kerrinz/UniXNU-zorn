// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

#include <stdint.h>

namespace ZornSustainedScanout400 {
constexpr uint32_t DurationUs = 96000000;
// Bounded ordinary presentation after the diagnostic window. The owner
// supplies its actual deadline less the existing restore/report reserve.
constexpr uint32_t MaxTailUs = 24000000;
constexpr uint64_t tailTicks(uint64_t diagnosticEnd, uint64_t latest, uint64_t limit)
{
    if (latest <= diagnosticEnd) return 0;
    const uint64_t remaining = latest - diagnosticEnd;
    return remaining < limit ? remaining : limit;
}
constexpr uint32_t MaxAttempts = 3072;
constexpr uint32_t OpticalLastFrame = (1u << 11) - 1;
constexpr uint32_t OpticalWindowUs = 60000000;
static_assert(OpticalWindowUs < DurationUs && OpticalLastFrame < MaxAttempts);

constexpr bool unmarked(uint32_t completed, uint64_t nowUs, uint64_t cutoverUs)
{
    return completed >= OpticalLastFrame || nowUs >= cutoverUs;
}
constexpr uint32_t WatchReserveUs = 7000000;
constexpr uint32_t OwnerExtensionMs = DurationUs / 1000;
struct ManualLinkTiming {
    uint32_t count = 0, latchUs = 0, ctlUs = 0, dsiUs = 0, afterDsiUs = 0;
    bool invalid = false;

    // The three status samples share the same program timestamp. They
    // overlap, and may arrive in a different order. The final tail starts
    // at the observed DSI-done bit and ends at the ownership handoff.
    void note(uint64_t programmed, uint64_t completed,
              uint32_t latchPlusOne, uint32_t ctlPlusOne, uint32_t dsiPlusOne)
    {
        if (invalid) return;
        constexpr uint32_t boundUs = 50000;
        static_assert(uint64_t(MaxAttempts) * boundUs <= UINT32_MAX);
        if (!programmed || completed <= programmed || completed - programmed > boundUs ||
            !latchPlusOne || !ctlPlusOne || !dsiPlusOne || count >= MaxAttempts) {
            invalid = true;
            return;
        }
        const auto latch = latchPlusOne - 1, ctl = ctlPlusOne - 1, dsi = dsiPlusOne - 1;
        const uint32_t duration = uint32_t(completed - programmed);
        if (latch > duration || ctl > duration || dsi > duration) {
            invalid = true;
            return;
        }
        ++count;
        latchUs += latch;
        ctlUs += ctl;
        dsiUs += dsi;
        afterDsiUs += duration - dsi;
    }
};

struct Summary {
    uint32_t startUs = 0, stopUs = 0, firstDoneUs = 0, lastDoneUs = 0;
    uint32_t attempts = 0, completed = 0, refused = 0, lastTransfer = 0;
    uint32_t result = 0, retain = 0;
    ManualLinkTiming link{};

    bool canAttempt(uint64_t now, uint64_t deadline) const
    {
        return attempts < MaxAttempts && now < deadline;
    }

    void noteCompletion(uint32_t done)
    {
        if (!completed) firstDoneUs = done;
        lastDoneUs = done;
        ++completed;
    }
};
}
