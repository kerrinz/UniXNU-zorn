// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// A held contact renews this hint every governor tick. After lift, return
// control to the normal frame, fence and load votes after 30 refreshes.
namespace ZornTouchBoost26 {
constexpr uint64_t HoldUs = 250000;
constexpr uint64_t HoldNs = HoldUs * 1000;
inline bool recent(uint64_t ageNs) { return ageNs < HoldNs; }
}
