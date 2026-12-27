// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
// Last actually returned native construction/source phase. Zero means not
// reached;these are software progress values,never device result codes.
struct ZornGen7NativeSmmuPowerProgress26 {
    uint32_t caller_phase=0,source_phase=0;
    uint32_t bulk_assessment=0,prepare_assessment=0,enable_assessment=0;
    int32_t prepare_entries=0,enable_entries=0;
};
