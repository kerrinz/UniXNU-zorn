// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// Share power with the GPU only during warm, busy presentation. Apply
// caihong's SM8650 efficiency-cluster ceiling against the real EPSS LUT.
struct ZornCpuRender26 {
    bool warm = false;

    void update(bool valid, bool presenting, int deciC, unsigned gpuPermille)
    {
        warm = valid && presenting && deciC >= (warm ? 760 : 800) &&
            gpuPermille >= (warm ? 250u : 400u);
    }

    unsigned constrain(unsigned domain, const uint32_t *khz, unsigned vote) const
    {
        if (warm && !domain)
            while (vote && khz[vote] > 1804800u) --vote;
        return vote;
    }
};

// First-launch CPU bursts precede the first gesture. TSENS publishes only
// every 250 ms, so start sharing the budget before the normal thermal trip.
// Exit permanently on interaction or 90 s after the governor starts.
struct ZornCpuStartup26 {
    bool finished = false, warm = false;

    void update(bool valid, int deciC, bool touched, bool expired)
    {
        finished = finished || touched || expired;
        warm = !finished && valid && deciC >= (warm ? 700 : 740);
    }

    unsigned constrain(unsigned domain, const uint32_t *khz, unsigned vote) const
    {
        // Select from the verified K80 LUT. Never lift a lower thermal vote.
        const unsigned limit = domain ? 2035200u : 1804800u;
        if (warm)
            while (vote && khz[vote] > limit) --vote;
        return vote;
    }
};
