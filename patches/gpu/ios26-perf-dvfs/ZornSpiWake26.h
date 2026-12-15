// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

// Single FT3683 worker. Retry only an already registered, masked SPI after
// successful polled transfers. Never register a second handler.
struct ZornSpiWake26 {
    bool armed = false;
    unsigned misses = 0, probes = 0, cooldown = 0;
    bool probing = false;

    bool completion(bool delivered)
    {
        if (delivered) {
            misses = 0;
            probing = false;
        } else if (probing || ++misses >= 16) {
            armed = probing = false;
            cooldown = probes < 2 ? 256 : 0;
            return false;
        }
        return armed;
    }

    bool polledFrame()
    {
        if (armed || !cooldown || --cooldown) return false;
        ++probes;
        misses = 0;
        armed = probing = true;
        return true;
    }
};
