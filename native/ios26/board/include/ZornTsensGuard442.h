// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

#include "ZornTsens441.h"

namespace ZornTsensGuard442 {
constexpr unsigned SensorTimeoutMS = 1000;

enum class Stop { None, Hot, SensorsUnavailable };

inline bool fresh(uint64_t until, uint64_t now)
{
    return until && now < until;
}

struct Policy {
    uint64_t coolUntil = 0;

    Stop observe(const ZornTsens441::Sample &sample, uint64_t now, uint64_t nextDeadline,
                 bool gpuScheduled)
    {
        if (sample.hot()) {
            coolUntil = 0;
            return Stop::Hot;
        }
        if (gpuScheduled && !fresh(coolUntil, now)) {
            coolUntil = 0;
            return Stop::SensorsUnavailable;
        }
        if (sample.cpu.count == 19 && sample.gpu.count == 8) {
            coolUntil = nextDeadline;
        } else if (!fresh(coolUntil, now)) {
            coolUntil = 0;
        }
        return Stop::None;
    }
};
}
