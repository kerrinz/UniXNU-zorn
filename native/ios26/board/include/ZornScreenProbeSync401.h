// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

namespace ZornScreenProbeSync401 {
constexpr uint32_t Version = 401;
constexpr uint64_t LeadUs = 10000000;
constexpr uint64_t LateUs = 500000;
constexpr uint64_t MaxFutureUs = 12000000;
constexpr uint64_t BootLimitUs = 300000000;
constexpr char Sysctl[] = "kern.zorn_screenprobe_window";

struct Plan {
    uint32_t version = Version;
    uint32_t size = 32;
    uint64_t plannedUs = 0;
    uint8_t bootTag[16]{};
};
static_assert(sizeof(Plan) == 32);

inline bool valid(const Plan &plan, uint64_t now)
{
    if (plan.version != Version || plan.size != sizeof(Plan) ||
        !plan.plannedUs || plan.plannedUs >= BootLimitUs || now >= BootLimitUs)
        return false;
    uint8_t nonzero = 0;
    for (const auto byte : plan.bootTag) nonzero |= byte;
    if (!nonzero) return false;
    return now < plan.plannedUs ? plan.plannedUs - now <= MaxFutureUs : now - plan.plannedUs <= LateUs;
}

inline bool boardMayStart(uint64_t now, uint64_t planned, uint64_t deadline, uint64_t reserve)
{
    return planned && now >= planned && now - planned <= LateUs &&
        now < deadline && deadline - now >= reserve;
}
}
