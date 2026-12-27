// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
// Plain snapshot of actually returned scalar clock results;the full native
// operation records stay in the retained clock owner,not a startup stack.
struct ZornGen7NativeGmuClockResult26 {
    uint32_t assessment=0,rdpm_assessment=0,bulk_assessment=0,prepare_assessment=0,enable_assessment=0;
    bool source_return_available=false,state_published=false,frequency_available=false,gmu_return_available=false,hub_return_available=false;
    int32_t source_return=0,gmu_return=0,hub_return=0,prepare_entries=0,enable_entries=0;
    uint32_t frequency_hz=0;
};
