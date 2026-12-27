// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

namespace ZornHidParentLead310 {
// K80's retained logical HID range is 0..32767, corresponding to 0..1 in 16.16.
constexpr int32_t normalized(uint16_t value)
{
    return static_cast<int32_t>((uint64_t(value) << 16) / 32767U);
}
}
