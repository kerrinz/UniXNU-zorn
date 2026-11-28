/* SPDX-License-Identifier: GPL-2.0-only */
/* Pineapple register presets and Iris33 (single-pipe) NoC initialization.
 * Source: msm_vidc_pineapple.c, msm_vidc_iris33.c, msm_vidc_variant.c @ 38d50357db27. */
#pragma once
#include "ZornIrisResources.h"

namespace ZornIris {
struct RegisterPreset { uint32_t offset, value, mask; };
constexpr RegisterPreset presets[] = {
    {0xb0088, 0, 0x11},
    {0x13030, 0x33332222, UINT32_MAX}, {0x13034, 0x44444444, UINT32_MAX},
    {0x13038, 0x1022, UINT32_MAX}, {0x13040, 0, UINT32_MAX}, {0x13048, 0xffff, UINT32_MAX},
    {0x13430, 0x33332222, UINT32_MAX}, {0x13434, 0x44444444, UINT32_MAX},
    {0x13438, 0x1022, UINT32_MAX}, {0x13440, 0, UINT32_MAX}, {0x13448, 0xffff, UINT32_MAX},
    {0xa013c, 0x99, UINT32_MAX}
};

struct RegisterWrite { uint32_t offset, value; };
constexpr RegisterWrite nocSetup[] = {
    {0x1a018, 1}, // Clear the NoC error logger
    {0x1a008, 3}, // Enable logging and stall
    {0x17040, 1}  // Enable sideband fault input
};
template<class T, unsigned N> constexpr bool fitsVidc(const T (&table)[N])
{
    for (const auto &entry : table)
        if ((entry.offset & 3) || entry.offset > ZORN_IRIS_REG_BYTES - 4) return false;
    return true;
}
static_assert(fitsVidc(presets) && fitsVidc(nocSetup), "Iris33 configuration outside VIDC registers");

template<class Bus> void configureBeforeIrq(Bus &bus)
{
    for (const auto &p : presets) {
        const uint32_t old = bus.read(p.offset);
        bus.write(p.offset, (old & ~p.mask) | (p.value & p.mask));
    }
    for (const auto &p : nocSetup) bus.write(p.offset, p.value);
}
}
