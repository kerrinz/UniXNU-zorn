// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
// Actually returned cold-state observations and timer source progress only.
// No counter value/address,lease,measured frequency or DMA-stop assertion.
struct ZornGen7NativeCxTimerResult26 {
    bool reset_read_returned=false,gx_read_returned=false,operation_returned=false;
    uint32_t reset=0,gx=0,assessment=0,samples=0;
    bool seed_available=false;
};
