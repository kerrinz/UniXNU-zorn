// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <pexpert/pexpert.h>

// Boot arguments are immutable. Cache the result for the CDC polling loop.
static inline bool zorn_usb_native(void)
{
    static unsigned mode;
    unsigned value = __atomic_load_n(&mode, __ATOMIC_ACQUIRE);
    if (!value) {
        value = 1;
        PE_parse_boot_argn("zorn_usb", &value, sizeof(value));
        value = value == 2 ? 2 : 1;
        __atomic_store_n(&mode, value, __ATOMIC_RELEASE);
    }
    return value == 2;
}
