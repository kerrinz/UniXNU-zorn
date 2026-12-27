/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7AhbControl.h"
#include <libkern/OSAtomic.h>
#include <libkern/OSByteOrder.h>
namespace ZornGen7AhbControl {
Result Program(volatile void *mapped_cx_misc, size_t mapped_bytes,
    uint32_t admitted_timeout_field)
{
    Result result{Assessment::InputUnavailable, 0};
    // adreno_get_ahb_timeout_val admits zero/5-bit values; no clock conversion.
    if (admitted_timeout_field > 31u)
        return result;
    if (!admitted_timeout_field) {
        result.assessment = Assessment::SourceDisabled;
        return result;
    }
    constexpr size_t first_byte = 0x10u * sizeof(uint32_t);
    constexpr size_t end_byte = (0x14u + 1u) * sizeof(uint32_t);
    const uintptr_t base = reinterpret_cast<uintptr_t>(mapped_cx_misc);
    if (!base || (base & 3u) || mapped_bytes < end_byte ||
        base > UINTPTR_MAX - (end_byte - 1))
        return result;
    // ADRENO_AHB_CNTL_DEFAULT | FIELD_PREP(GENMASK(4,0),actual field).
    constexpr uint32_t source_control_bits = (1u<<12) | (1u<<11) | (1u<<9) | (1u<<8);
    const uint32_t value = source_control_bits | admitted_timeout_field;
    for (size_t i=0; i<5; ++i) {
        // Actual adreno_cx_misc_regwrite orders previous writes before each.
        OSSynchronizeIO();
        OSWriteLittleInt32(mapped_cx_misc,
            first_byte + i*sizeof(uint32_t), value);
    }
    result.writes_returned = 5;
    result.assessment = Assessment::WritesReturned;
    return result;
}
}
