// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// Bench only. Shorten the existing 240 ms display downshift delay for
// 903 -> 834 MHz. The regular governor must already be accumulating low
// load time. Do not turn a frequency increase or a thermal cap into a hold.
struct ZornPeakHold26 {
    static constexpr uint32_t WindowUs = 64000;
    uint32_t lastEpoch = 0, observedUs = 0;

    bool early(uint32_t epoch, uint32_t elapsed, bool measured, bool bound, uint32_t queued,
               uint32_t current, uint32_t maximum, uint32_t cap, uint32_t requested,
               uint32_t lowUs)
    {
        const bool same = epoch == lastEpoch;
        lastEpoch = epoch;
        // Omit the first sample, whose interval may straddle touch-down.
        // Require one uninterrupted window of fresh, valid observations.
        if (!same || !(epoch & 1u) || !measured || !elapsed || elapsed > 32000u ||
            !bound || queued > 1 || current <= 1 || current != maximum || cap != maximum ||
            requested != current || !lowUs || lowUs >= 240000u) {
            observedUs = 0;
            return false;
        }
        if (observedUs < WindowUs) observedUs += elapsed;
        if (observedUs > lowUs) observedUs = lowUs;
        return observedUs >= WindowUs;
    }

    enum Result { Accepted, Busy, Failed, Count };
    Result finish(int rc)
    {
        // A busy HFI permits a fresh decision on the next sample. Other
        // outcomes must earn a new window, even if the clock stayed high.
        if (rc == 1) return Busy;
        observedUs = 0;
        return rc == 0 ? Accepted : Failed;
    }
};
